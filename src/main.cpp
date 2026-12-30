#include "nova_riff_audit.h"
#include "nova_riff_chart.h"
#include "nova_riff_comper.h"
#include "nova_riff_dsp.h"
#include "nova_riff_gp.h"
#include "nova_riff_highway.h"
#include "nova_riff_shm.h"
#include "nova_riff_stretcher.h"

#include <SDL3/SDL.h>

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace nova_riff;

std::atomic<bool> g_sig_stop{false};

void handleStopSignal(int) noexcept {
    g_sig_stop.store(true, std::memory_order_relaxed);
}

constexpr const char* kPidFilePath = "/tmp/nova-riff-app.pid";

bool isCloseButtonCanonical(float cx, float cy) noexcept {
    return (cx >= 1366.0f && cx <= 1416.0f && cy >= 16.0f && cy <= 60.0f);
}

void sendResetDiPeakToClapSocket(const std::string& sock_path) noexcept {
    if (sock_path.empty() || sock_path.size() >= sizeof(sockaddr_un::sun_path)) return;
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct timeval tv{};
    tv.tv_usec = 200000;
    (void)::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
        static constexpr char kCmd[] = "{\"cmd\":\"reset_di_peak\"}\n";
        (void)::send(fd, kCmd, sizeof(kCmd) - 1, MSG_NOSIGNAL);
    }
    ::close(fd);
}

SDL_HitTestResult SDLCALL novaRiffHitTest(SDL_Window* win, const SDL_Point* pt, void* /*data*/) {
    if (!win || !pt) return SDL_HITTEST_NORMAL;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(win, &ww, &wh);
    if (ww <= 0 || wh <= 0) return SDL_HITTEST_NORMAL;

    const int edge = 8;
    const int corner = 16;
    const bool left = (pt->x < edge);
    const bool right = (pt->x >= ww - edge);
    const bool top = (pt->y < edge);
    const bool bottom = (pt->y >= wh - edge);

    if ((pt->x < corner && pt->y < corner) || (left && top)) return SDL_HITTEST_RESIZE_TOPLEFT;
    if ((pt->x >= ww - corner && pt->y < corner) || (right && top)) return SDL_HITTEST_RESIZE_TOPRIGHT;
    if ((pt->x < corner && pt->y >= wh - corner) || (left && bottom)) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    if ((pt->x >= ww - corner && pt->y >= wh - corner) || (right && bottom)) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    if (left) return SDL_HITTEST_RESIZE_LEFT;
    if (right) return SDL_HITTEST_RESIZE_RIGHT;
    if (top) return SDL_HITTEST_RESIZE_TOP;
    if (bottom) return SDL_HITTEST_RESIZE_BOTTOM;

    // Aspect-preserving canonical 1440x900 inverse mapping for draggable top header bar
    float cx = 0.0f, cy = 0.0f;
    if (!HighwayRenderer::mapWindowToCanonical(static_cast<float>(pt->x), static_cast<float>(pt->y),
                                               ww, wh, cx, cy)) {
        return SDL_HITTEST_NORMAL;
    }
    if (cy <= 66.0f &&
        !isCloseButtonCanonical(cx, cy) &&
        !HighwayRenderer::HeaderHitboxes::kInstrumentSelect.contains(cx, cy) &&
        !HighwayRenderer::HeaderHitboxes::kModeTrack.contains(cx, cy) &&
        !HighwayRenderer::HeaderHitboxes::kPlayPauseBtn.contains(cx, cy) &&
        !HighwayRenderer::HeaderHitboxes::kLoopBtn.contains(cx, cy)) {
        return SDL_HITTEST_DRAGGABLE;
    }
    return SDL_HITTEST_NORMAL;
}

struct CliOptions {
    std::string chart_path;
    std::string gp_path;
    std::string instrument_override; // "" | "guitar" | "bass"
    int difficulty_override = 0;     // 0 = keep chart default, 1..5 = override
    std::string render_preview_png;
    std::string preview_bass_png;
    bool headless_sim = false;
    std::string out_wav_path = "/tmp/nova-riff-comp.wav";
    double override_bpm = 0.0;
    bool show_help = false;
};

void printUsage(const char* prog) {
    std::printf(
        "Usage: %s [options]\n"
        "\n"
        "NOVA Riff — 120+ fps 3D Guitar & Bass Highway, Riff Repeater & Auto-Comper\n"
        "\n"
        "Options:\n"
        "  --chart <path.json>       Load nova.riff.chart.v1 JSON chart\n"
        "  --gp <file.gp*>           Import Guitar Pro (.gp3/.gp4/.gp5/.gpx/.gp) file\n"
        "  --instrument guitar|bass  Select or override target instrument\n"
        "  --difficulty <1..5>       Set initial Rocksmith Dynamic Difficulty level\n"
        "  --render-preview <png>    Render offscreen 1440x900 PNG preview and exit 0\n"
        "  --preview-bass <png>      Render offscreen 1440x900 4-string bass PNG preview\n"
        "  --headless-sim            Run 3-pass 4-bar DI recording + auto-comp simulation\n"
        "  --out-wav <path.wav>      Output 24-bit 48 kHz WAV path for --headless-sim\n"
        "  --bpm <tempo>             Optional tempo override for --headless-sim\n"
        "  -h, --help                Show this help text\n",
        prog);
}

bool parseArgs(int argc, char** argv, CliOptions& out, std::string* err) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto needNext = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                if (err) *err = std::string("missing value after ") + flag;
                return nullptr;
            }
            return argv[++i];
        };

        if (a == "-h" || a == "--help") {
            out.show_help = true;
            return true;
        } else if (a == "--chart") {
            const char* v = needNext("--chart");
            if (!v) return false;
            out.chart_path = v;
        } else if (a == "--gp") {
            const char* v = needNext("--gp");
            if (!v) return false;
            out.gp_path = v;
        } else if (a == "--instrument") {
            const char* v = needNext("--instrument");
            if (!v) return false;
            out.instrument_override = v;
            if (out.instrument_override != "guitar" && out.instrument_override != "bass") {
                if (err) *err = "--instrument must be 'guitar' or 'bass'";
                return false;
            }
        } else if (a == "--difficulty") {
            const char* v = needNext("--difficulty");
            if (!v) return false;
            out.difficulty_override = std::clamp(std::atoi(v), 1, 5);
        } else if (a == "--render-preview") {
            const char* v = needNext("--render-preview");
            if (!v) return false;
            out.render_preview_png = v;
        } else if (a == "--preview-bass") {
            const char* v = needNext("--preview-bass");
            if (!v) return false;
            out.preview_bass_png = v;
        } else if (a == "--headless-sim") {
            out.headless_sim = true;
        } else if (a == "--out-wav") {
            const char* v = needNext("--out-wav");
            if (!v) return false;
            out.out_wav_path = v;
        } else if (a == "--bpm") {
            const char* v = needNext("--bpm");
            if (!v) return false;
            out.override_bpm = std::atof(v);
        } else {
            if (err) *err = "unknown argument: " + a;
            return false;
        }
    }
    return true;
}

// Opens NOVA_RIFF_SHM_PATH (supports both POSIX "/nova-riff-sync" and filesystem paths like
// "/tmp/nova-bitwig-ws9/shm/nova-riff-sync" for isolated sandbox verification)
const NovaRiffShm* openConfiguredRiffShmReadOnly() noexcept {
    const char* env_p = std::getenv("NOVA_RIFF_SHM_PATH");
    if (!env_p || !env_p[0]) {
        return openRiffShmReadOnly();
    }
    if (env_p[0] == '/' && std::strchr(env_p + 1, '/') == nullptr) {
        return openRiffShmReadOnly(env_p);
    }
    const int fd = open(env_p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    struct stat st {};
    if (fstat(fd, &st) != 0 || static_cast<size_t>(st.st_size) < sizeof(NovaRiffShm)) {
        close(fd);
        return nullptr;
    }
    void* mapped = mmap(nullptr, sizeof(NovaRiffShm), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (mapped == MAP_FAILED || !mapped) return nullptr;
    const auto* shm = static_cast<const NovaRiffShm*>(mapped);
    if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
        shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
        munmap(mapped, sizeof(NovaRiffShm));
        return nullptr;
    }
    return shm;
}

// Synthesize realistic plucked dry DI guitar/bass note or chord into buffer
void addPluckedNote(std::vector<float>& buf,
                    int64_t onset_frame,
                    int64_t dur_frames,
                    double freq_hz,
                    float amp,
                    double sr = 48000.0) {
    if (freq_hz < 20.0 || dur_frames <= 0) return;
    int64_t total = static_cast<int64_t>(buf.size());
    int64_t start = std::max<int64_t>(0, onset_frame);
    int64_t end = std::min<int64_t>(total, onset_frame + dur_frames);
    if (start >= end) return;

    const double two_pi = 6.283185307179586;
    for (int64_t i = start; i < end; ++i) {
        double t = static_cast<double>(i - onset_frame) / sr;
        double attack = std::min(1.0, t / 0.0022);
        double env = attack * std::exp(-t * 2.6);
        // Pick transient + rich DI harmonic series (1f, 2f, 3f, 4f)
        double transient = (t < 0.004) ? (0.30 * std::sin(two_pi * 1650.0 * t) * std::exp(-t * 700.0)) : 0.0;
        double sig = 0.56 * std::sin(two_pi * freq_hz * t) +
                     0.30 * std::sin(two_pi * 2.0 * freq_hz * t + 0.3) +
                     0.16 * std::sin(two_pi * 3.0 * freq_hz * t + 0.7) +
                     0.08 * std::sin(two_pi * 4.0 * freq_hz * t + 1.1) +
                     transient;
        buf[static_cast<size_t>(i)] += static_cast<float>(amp * env * sig);
    }
}

int runHeadlessSim(const RiffChart& base_chart, const CliOptions& opts) {
    constexpr double kSampleRate = 48000.0;

    // Resolve effective BPM: CLI --bpm > active /dev/shm/nova-riff-sync > chart.bpm
    double eff_bpm = base_chart.bpm;
    if (opts.override_bpm > 1.0) {
        eff_bpm = opts.override_bpm;
    } else if (const NovaRiffShm* shm = openConfiguredRiffShmReadOnly()) {
        eff_bpm = resolveEffectiveBpm(shm, base_chart.bpm);
        closeRiffShm(shm);
    }

    int bpb = std::max(1, base_chart.beats_per_bar);
    double loop_start = base_chart.start_beat;
    double loop_beats = static_cast<double>(bpb * 4); // 4-bar comp verification window
    double loop_end = loop_start + loop_beats;

    LoopComper comper;
    comper.init(kSampleRate);
    LoopCompConfig cfg;
    cfg.sample_rate = kSampleRate;
    cfg.bpm = eff_bpm;
    cfg.ppq_loop_start = loop_start;
    cfg.ppq_loop_end = loop_end;
    cfg.beats_per_bar = static_cast<uint32_t>(bpb);
    cfg.is_bass = (base_chart.instrument == "bass" || base_chart.strings == 4);
    comper.configureLoop(cfg);
    comper.setLiveBpm(eff_bpm);

    const int64_t exact_frames = comper.exactLoopFrames();
    const double frames_per_beat = (60.0 / eff_bpm) * kSampleRate;
    const bool is_bass = (base_chart.instrument == "bass" || base_chart.strings == 4);

    RiffDspEngine dsp;
    dsp.init(kSampleRate, is_bass ? InstrumentMode::Bass : InstrumentMode::Guitar, 512);

    // 3 passes x 4 bars:
    // Pass 0 nails Bar 0 & Bar 2, flubs Bar 1 (wrong fret + late), sloppy Bar 3
    // Pass 1 nails Bar 1, sloppy Bar 3
    // Pass 2 nails Bar 3
    std::vector<std::vector<BrainBridge::BarPassMetrics>> brain_passes(3, std::vector<BrainBridge::BarPassMetrics>(4));

    for (int pass = 0; pass < 3; ++pass) {
        std::vector<float> pass_audio(static_cast<size_t>(exact_frames), 0.0f);

        for (int bar = 0; bar < 4; ++bar) {
            // Pass 0 nails Bars 0 & 2; Pass 1 nails Bar 1; Pass 2 nails Bar 3 -> winners [0, 1, 0, 2]
            const bool best_take_for_bar = ((bar == 0 && pass == 0) ||
                                            (bar == 1 && pass == 1) ||
                                            (bar == 2 && pass == 0) ||
                                            (bar == 3 && pass == 2));
            const bool flub_bar = (pass == 0 && bar == 1) || (pass == 1 && bar == 2) || (pass == 2 && bar == 0);
            const bool sloppy_bar = !best_take_for_bar && !flub_bar;
            double timing_err_ms = flub_bar ? 46.0 : (sloppy_bar ? 24.0 : 2.0);
            int semitone_err = flub_bar ? 2 : 0;

            double bar_beat0 = loop_start + static_cast<double>(bar * bpb);
            double bar_beat1 = bar_beat0 + static_cast<double>(bpb);

            int events_in_bar = 0;
            for (const auto& ev : base_chart.events) {
                if (ev.beat < bar_beat0 - 1e-6 || ev.beat >= bar_beat1 - 1e-6) continue;
                ++events_in_bar;
                int64_t onset_f = static_cast<int64_t>(std::llround((ev.beat - loop_start) * frames_per_beat +
                                                                    (timing_err_ms * 1e-3 * kSampleRate)));
                int64_t dur_f = std::max<int64_t>(2400, static_cast<int64_t>(std::llround(ev.dur * frames_per_beat)));
                size_t n_pitches = std::max<size_t>(1, ev.pitches.size());
                float per_note_amp = 0.42f / std::sqrt(static_cast<float>(n_pitches));

                for (int midi_p : ev.pitches) {
                    int actual_midi = midi_p + semitone_err;
                    if (is_bass && actual_midi >= 38) actual_midi -= 12; // Sounding E1=28..G2=43
                    double hz = 440.0 * std::pow(2.0, (actual_midi - 69) / 12.0);
                    addPluckedNote(pass_audio, onset_f, dur_f, hz, per_note_amp, kSampleRate);
                }
            }

            // Ensure non-empty musical bar audio even if custom chart had sparse bars
            if (events_in_bar == 0) {
                for (int q = 0; q < bpb; ++q) {
                    int64_t onset_f = static_cast<int64_t>(std::llround((bar * bpb + q) * frames_per_beat +
                                                                        (timing_err_ms * 1e-3 * kSampleRate)));
                    int root_midi = (is_bass ? 29 : 41) + semitone_err;
                    double hz = 440.0 * std::pow(2.0, (root_midi - 69) / 12.0);
                    addPluckedNote(pass_audio, onset_f, static_cast<int64_t>(frames_per_beat * 0.9), hz, 0.38f, kSampleRate);
                }
            }

            float acc = flub_bar ? 0.38f : (sloppy_bar ? 0.76f : 0.992f);
            float pkt = flub_bar ? 0.45f : (sloppy_bar ? 0.68f : 0.975f);
            acc = std::clamp(acc, 0.0f, 1.0f);
            pkt = std::clamp(pkt, 0.0f, 1.0f);

            comper.setBarPerformanceScore(static_cast<size_t>(pass), static_cast<size_t>(bar), acc, pkt);
            brain_passes[static_cast<size_t>(pass)][static_cast<size_t>(bar)] = BrainBridge::BarPassMetrics{
                base_chart.beatToBarNumber(bar_beat0),
                acc * 100.0,
                pkt * 100.0,
                timing_err_ms,
                28.0,
                false
            };
        }

        // Run blocks through sub-12ms DSP engine + pre-allocated LoopComper RAM capture
        dsp.reset();
        constexpr size_t kBlk = 256;
        for (size_t off = 0; off < pass_audio.size(); off += kBlk) {
            size_t cnt = std::min(kBlk, pass_audio.size() - off);
            double blk_ppq = loop_start + static_cast<double>(off) / frames_per_beat;
            DspBlockResult dres{};
            dsp.processBlock(pass_audio.data() + off, cnt, static_cast<int64_t>(off), blk_ppq, eff_bpm, dres);
        }
        comper.writePassSamples(static_cast<size_t>(pass), 0, pass_audio.data(), pass_audio.size());
    }

    auto brain_sel = BrainBridge::instance().selectComp(brain_passes);
    std::array<uint8_t, kMaxCompBars> explicit_winners{};
    for (size_t b = 0; b < 4 && b < brain_sel.winners.size(); ++b) {
        explicit_winners[b] = static_cast<uint8_t>(std::clamp(brain_sel.winners[b], 0, 2));
    }

    CompStitchResult stitch{};
    if (!comper.stitchAndWriteWav24(opts.out_wav_path, explicit_winners.data(), stitch) || !stitch.ok) {
        std::fprintf(stderr, "ERROR: LoopComper::stitchAndWriteWav24 failed for %s\n", opts.out_wav_path.c_str());
        return 1;
    }

    JsonValue out = JsonValue::makeObject();
    out.set("ok", JsonValue::makeBool(true));
    out.set("passes", JsonValue::makeInt(3));
    out.set("bars", JsonValue::makeInt(4));
    out.set("bpm", JsonValue::makeNumber(eff_bpm));
    out.set("sample_rate", JsonValue::makeInt(48000));
    out.set("exact_frames", JsonValue::makeInt(stitch.exact_frames));
    out.set("comp_score_pct", JsonValue::makeNumber(brain_sel.comp_score_pct));
    out.set("max_splice_discontinuity", JsonValue::makeNumber(stitch.max_splice_discontinuity));
    out.set("out_wav", JsonValue::makeString(opts.out_wav_path));

    JsonValue win_arr = JsonValue::makeArray();
    for (int b = 0; b < 4; ++b) {
        win_arr.push(JsonValue::makeInt(explicit_winners[static_cast<size_t>(b)]));
    }
    out.set("winners", std::move(win_arr));

    std::printf("%s\n", out.dump(false).c_str());
    return 0;
}

HighwayHudState makeShowcasePreviewState(const RiffChart& chart) {
    HighwayHudState st;
    st.current_beat = chart.start_beat;
    st.live_bpm = chart.bpm;
    st.base_bpm = chart.bpm;
    st.active_speed_pct = chart.speed_pct;
    st.practice_mode = (chart.speed_pct <= 96);
    st.practice_speed_pct = (chart.speed_pct <= 96) ? chart.speed_pct : 75;
    st.loop_start_beat = chart.start_beat;
    st.loop_end_beat = std::min(chart.end_beat, chart.start_beat + static_cast<double>(chart.beats_per_bar * 4));
    if (st.loop_end_beat <= st.loop_start_beat) {
        st.loop_end_beat = st.loop_start_beat + static_cast<double>(chart.beats_per_bar * 4);
    }
    st.is_playing = true;
    st.is_looping = true;
    st.shm_tap_active = true;
    st.bitwig_connected = true;
    st.audio_source_label = (chart.instrument == "bass") ? "SHM TAP: Live Bass" : "SHM TAP: Live Guitar";
    st.current_pass = 3;
    st.comp_score_pct = (chart.instrument == "bass") ? 97.1 : 95.7;
    st.pitch_detected = true;
    st.detected_midi = (chart.instrument == "bass") ? 29 : 41;
    st.detected_note_name = (chart.instrument == "bass") ? "F1" : "F2";
    st.detected_cents = (chart.instrument == "bass") ? 1.4 : 2.3;
    st.active_bend_cents = (chart.instrument == "bass") ? 0.0 : 194.0;
    st.target_bend_cents = (chart.instrument == "bass") ? 0 : 200;
    st.input_peak_dbfs = -10.8;
    st.di_peak_hold_dbfs = -10.2;
    st.di_hum_db = -74.0;
    st.di_clipped_count = 0;
    st.di_dull_flag = false;
    st.di_hum_flag = false;
    st.has_take_summary = true;
    st.latest_tech_score = (chart.instrument == "bass") ? 91.0f : 89.0f;
    st.latest_di_score = 96.0f;
    st.latest_amp_rig = (chart.instrument == "bass") ? "bass_pop_punk_pick" : "guitar_cheerleader_punk";
    st.latest_tech_tag = "CLEAN_POCKET";
    st.mean_pocket_ms = -2.1;
    st.in_pocket_pct = 94.0;
    st.fps_estimate = 165.0;
    st.wall_time_sec = 2.0;
    st.hit_sparks.push_back(HitSpark{
        0,
        1,
        3, // PERFECT
        0, // IN_POCKET
        -3,
        1.82
    });
    HighwayRenderer::updateSmoothFretCamera(chart, st, 0.0, true);
    return st;
}

} // namespace

int main(int argc, char** argv) {
    CliOptions opts;
    std::string arg_err;
    if (!parseArgs(argc, argv, opts, &arg_err)) {
        std::fprintf(stderr, "Error: %s\n", arg_err.c_str());
        printUsage(argv[0]);
        return 2;
    }
    if (opts.show_help) {
        printUsage(argv[0]);
        return 0;
    }

    // Load initial chart from --chart, --gp, SHM zero-arg hydration, or musical showcase default
    RiffChart chart;
    bool explicit_chart_loaded = false;

    if (!opts.chart_path.empty()) {
        std::string err;
        if (!RiffChart::loadFromFile(opts.chart_path, chart, &err)) {
            std::fprintf(stderr, "Failed loading chart: %s\n", err.c_str());
            return 1;
        }
        explicit_chart_loaded = true;
    } else if (!opts.gp_path.empty()) {
        GpImportOptions gp_opts;
        gp_opts.preferred_instrument = opts.instrument_override;
        gp_opts.difficulty = (opts.difficulty_override > 0) ? opts.difficulty_override : 5;
        std::string err;
        if (!GuitarProImporter::importFile(opts.gp_path, chart, gp_opts, &err)) {
            std::fprintf(stderr, "Failed importing Guitar Pro file: %s\n", err.c_str());
            return 1;
        }
        explicit_chart_loaded = true;
    }

    // Zero-arg .bwproject VST3/CLAP chart + audit auto-hydration on startup
    uint64_t last_seen_chart_seq = 0;
    uint64_t last_seen_audit_gen = 0;
    std::vector<RiffBarAudit> boot_external_audits;
    std::string last_pushed_chart_json;
    std::string active_ipc_sock;
    std::string active_track_name = (opts.instrument_override == "bass") ? "Live Bass" : "Live Guitar";

    if (!explicit_chart_loaded && opts.render_preview_png.empty() && opts.preview_bass_png.empty()) {
        if (const NovaRiffShm* boot_shm = openConfiguredRiffShmReadOnly()) {
            std::string shm_json;
            uint64_t cseq = 0;
            if (readChartJson(boot_shm, shm_json, &cseq, &active_ipc_sock, &active_track_name)) {
                RiffChart hydrated;
                if (RiffChart::parseFromJson(shm_json, hydrated, nullptr)) {
                    chart = std::move(hydrated);
                    last_seen_chart_seq = cseq;
                    explicit_chart_loaded = true;
                }
            }
            std::string boot_aud_json;
            uint64_t agen = 0;
            if (readAuditJson(boot_shm, boot_aud_json, &agen)) {
                last_seen_audit_gen = agen;
                parse_riff_audits_json(boot_aud_json, boot_external_audits);
            }
            closeRiffShm(boot_shm);
        }
    }

    if (!explicit_chart_loaded) {
        chart = (opts.instrument_override == "bass") ? makeShowcaseBassChart() : makeShowcaseGuitarChart();
    }

    if (!opts.instrument_override.empty() && chart.instrument != opts.instrument_override) {
        chart.instrument = opts.instrument_override;
        chart.strings = (opts.instrument_override == "bass") ? 4 : 6;
        chart.normalizeInstrumentDefaults();
    }
    if (opts.difficulty_override >= 1 && opts.difficulty_override <= 5) {
        BrainBridge::applyDynamicDifficulty(chart, opts.difficulty_override);
    }

    // Offscreen PNG Preview Modes (zero GPU/Wayland/X11 display required)
    if (!opts.render_preview_png.empty() || !opts.preview_bass_png.empty()) {
        OmarchyTheme theme = OmarchyTheme::loadDefaultOrUser();
        HighwayRenderer renderer;
        std::string err;

        if (!opts.render_preview_png.empty()) {
            HighwayHudState st = makeShowcasePreviewState(chart);
            if (!renderer.renderPreviewPng(opts.render_preview_png, 1440, 900, chart, st, theme, &err)) {
                std::fprintf(stderr, "Preview render failed: %s\n", err.c_str());
                return 1;
            }
        }
        if (!opts.preview_bass_png.empty()) {
            RiffChart bass_chart = (explicit_chart_loaded && chart.instrument == "bass")
                                       ? chart
                                       : makeShowcaseBassChart();
            HighwayHudState bst = makeShowcasePreviewState(bass_chart);
            if (!renderer.renderPreviewPng(opts.preview_bass_png, 1440, 900, bass_chart, bst, theme, &err)) {
                std::fprintf(stderr, "Bass preview render failed: %s\n", err.c_str());
                return 1;
            }
        }
        return 0;
    }

    // Headless 3-Pass 4-Bar DI Comp Simulation Mode
    if (opts.headless_sim) {
        return runHeadlessSim(chart, opts);
    }

    // ========================================================================
    // Live 120-240 fps SDL3 + OpenGL 3.3 Core Interactive Note Highway
    // ========================================================================
    SDL_SetHint(SDL_HINT_APP_NAME, "NOVA Riff");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_Window* win = SDL_CreateWindow(
        "NOVA Riff — 3D Guitar & Bass Highway",
        1280, 760,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(win, 800, 500);
    SDL_SetWindowHitTest(win, novaRiffHitTest, nullptr);

    std::signal(SIGTERM, handleStopSignal);
    std::signal(SIGINT, handleStopSignal);
    {
        std::ofstream pf(kPidFilePath, std::ios::trunc);
        if (pf.is_open()) pf << static_cast<long>(::getpid()) << "\n";
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_GL_MakeCurrent(win, gl_ctx);
    SDL_GL_SetSwapInterval(1); // High-refresh Wayland VSync (120-240 Hz)

    HighwayRenderer renderer;
    std::string gl_err;
    if (!renderer.initOpenGL(&gl_err)) {
        std::fprintf(stderr, "OpenGL 3.3 init failed: %s\n", gl_err.c_str());
        SDL_GL_DestroyContext(gl_ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    OmarchyTheme theme = OmarchyTheme::loadDefaultOrUser();
    BitwigRpcClient bitwig_rpc;
    PipeWireCapture pw_capture;
    bool pw_attempted = false;

    const NovaRiffShm* shm = openConfiguredRiffShmReadOnly();
    uint64_t shm_di_cursor = UINT64_MAX;

    RiffDspEngine dsp;
    dsp.init(48000.0, chart.instrument == "bass" ? InstrumentMode::Bass : InstrumentMode::Guitar, 4096);

    LoopComper comper;
    comper.init(48000.0);
    std::array<bool, kMaxCompPasses> announced_pass_audit{};
    LiveDiState local_di_state{};
    reset_live_di_state(local_di_state, 48000.0);

    auto reconfigureComper = [&](double loop_s, double loop_e, double bpm) {
        LoopCompConfig lcfg;
        lcfg.sample_rate = 48000.0;
        lcfg.bpm = std::max(20.0, bpm);
        lcfg.ppq_loop_start = loop_s;
        lcfg.ppq_loop_end = std::max(loop_s + static_cast<double>(chart.beats_per_bar), loop_e);
        lcfg.beats_per_bar = static_cast<uint32_t>(std::max(1, chart.beats_per_bar));
        lcfg.is_bass = (chart.instrument == "bass" || chart.strings == 4);
        comper.configureLoop(lcfg);
        announced_pass_audit.fill(false);
    };

    StemStretcher stretcher;
    stretcher.init(2, 48000.0, 4096);
    stretcher.setSpeed(static_cast<float>(chart.speed_pct) / 100.0f);

    HighwayHudState hud;
    hud.current_beat = chart.start_beat;
    hud.base_bpm = (chart.bpm > 1.0) ? chart.bpm : 120.0;
    hud.live_bpm = hud.base_bpm;
    hud.active_speed_pct = std::clamp(chart.speed_pct, 25, 125);
    hud.practice_mode = (hud.active_speed_pct <= 96);
    hud.practice_speed_pct = hud.practice_mode ? hud.active_speed_pct : 75;
    hud.loop_start_beat = chart.start_beat;
    hud.loop_end_beat = std::min(chart.end_beat, chart.start_beat + static_cast<double>(chart.beats_per_bar * 4));
    if (hud.loop_end_beat <= hud.loop_start_beat) {
        hud.loop_end_beat = hud.loop_start_beat + static_cast<double>(chart.beats_per_bar * 4);
    }
    hud.is_playing = false;
    hud.is_looping = true;
    hud.shm_tap_active = false;
    hud.current_pass = 1;
    HighwayRenderer::updateSmoothFretCamera(chart, hud, 0.0, true);
    reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);

    auto showToast = [&](std::string msg, double dur_sec = 2.4) {
        hud.status_toast = std::move(msg);
        hud.status_toast_until_sec = hud.wall_time_sec + dur_sec;
    };

    auto refreshComperHudState = [&]() {
        hud.bar_audits = comper.get_effective_bar_audits();
        std::array<float, kMaxCompBars> bar_scores{};
        hud.comp_winning_pass = comper.selectWinningPasses(&bar_scores);
        const uint32_t nb = std::max<uint32_t>(1u, comper.numBars());
        double score_sum = 0.0;
        for (uint32_t b = 0; b < nb && b < kMaxCompBars; ++b) {
            score_sum += static_cast<double>(bar_scores[b]);
        }
        if (comper.recordedPassCount() > 0u) {
            hud.comp_score_pct = score_sum / static_cast<double>(nb);
        }

        hud.comp_passes.clear();
        const uint32_t np = std::min<uint32_t>(comper.recordedPassCount(), static_cast<uint32_t>(kMaxCompPasses));
        for (uint32_t p = 0; p < np; ++p) {
            CompPassSummary ps{};
            ps.pass_index = static_cast<int>(p);
            ps.recorded = true;
            ps.starred = comper.is_take_starred(static_cast<int>(p));
            ps.trashed = comper.is_take_trashed(static_cast<int>(p));
            ps.audit_ready = comper.has_take_audit(static_cast<int>(p));
            if (ps.audit_ready) {
                RiffTakeAudit ta = comper.get_take_audit(static_cast<int>(p));
                ps.technique_score = ta.tech.technique_score;
                ps.di_score = ta.di.di_score;
                ps.best_amp_rig = ta.tech.best_amp_rig;
                ps.tech_tag = ta.tech.tech_tag;
                ps.bar_audits = std::move(ta.bar_audits);
            }
            hud.comp_passes.push_back(std::move(ps));
        }

        // Update summary badge from external audits if no local pass audit exists yet
        if (!hud.has_take_summary && !hud.bar_audits.empty()) {
            double ts = 0.0, ds = 0.0;
            for (const auto& ba : hud.bar_audits) {
                ts += static_cast<double>(ba.technique_score);
                ds += static_cast<double>(ba.di_score);
            }
            hud.has_take_summary = true;
            hud.latest_tech_score = static_cast<float>(ts / static_cast<double>(hud.bar_audits.size()));
            hud.latest_di_score = static_cast<float>(ds / static_cast<double>(hud.bar_audits.size()));
            hud.latest_amp_rig = hud.bar_audits.front().amp_rig_hint;
        }
    };

    if (!boot_external_audits.empty()) {
        comper.apply_external_audits(boot_external_audits);
        refreshComperHudState();
    }

    auto triggerPunchInRedo = [&](const RiffBarAudit& target) {
        const double bpb_d = static_cast<double>(std::max(1, chart.beats_per_bar));
        const double bar_s = (target.end_beat > target.start_beat + 0.1)
                                 ? target.start_beat
                                 : (hud.loop_start_beat + static_cast<double>(std::max(0, target.bar_index)) * bpb_d);
        const double bar_e = (target.end_beat > bar_s + 0.1) ? target.end_beat : (bar_s + bpb_d);
        const double preroll_s = std::max(0.0, bar_s - bpb_d);
        const double loop_len = std::max(bpb_d, bar_e - preroll_s);

        hud.riff_repeater_on = true;
        hud.is_looping = true;
        hud.show_comper_overlay = false;
        hud.loop_start_beat = preroll_s;
        hud.loop_end_beat = bar_e;
        hud.current_beat = preroll_s;
        hud.pinned_redo_bar = target.bar_index;
        hud.pinned_redo_start_beat = bar_s;
        hud.pinned_redo_end_beat = bar_e;
        hud.pinned_redo_cue = target.short_cue.empty() ? "Clean attack & muting" : target.short_cue;
        reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);
        for (auto& cev : chart.events) cev.judged = false;
        refreshComperHudState();

        std::thread([&bitwig_rpc, preroll_s, loop_len]() {
            bitwig_rpc.setLoopAndPosition(preroll_s, loop_len, true, nullptr);
        }).detach();

        int b_disp = chart.beatToBarNumber(bar_s);
        showToast("PUNCH-IN REDO B" + std::to_string(b_disp) + ": " + hud.pinned_redo_cue, 4.0);
    };

    // Async background VST3/CLAP chart persistence helper (never stalls 120+ fps UI)
    auto scheduleChartSaveBack = [&]() {
        if (active_ipc_sock.empty()) return;
        RiffChart snap_copy = chart;
        std::string sock_copy = active_ipc_sock;
        last_pushed_chart_json = snap_copy.toJsonString(false);
        std::thread([sock_copy, snap_copy]() {
            BitwigRpcClient::pushChartToVstSocket(sock_copy, snap_copy, nullptr);
        }).detach();
    };

    double ignore_external_bpm_until_sec = 0.0;
    bool base_bpm_adopted_from_shm = false;
    bool wait_paused_bitwig = false;
    bool ui_dirty = true;
    HostTransportSyncState host_sync_state{};
    struct SpacebarSharedState {
        std::atomic<bool> in_flight{false};
        std::atomic<int> result_state{0}; // 0=none, 1=local_pause, 2=local_play, 3=daw_pause, 4=daw_play
    };
    auto spacebar_state = std::make_shared<SpacebarSharedState>();
    double last_spacebar_sec = -10.0;

    auto stopAllLocalPlayback = [&]() {
        hud.is_playing = false;
        wait_paused_bitwig = false;
        stretcher.setWaitForNoteFreeze(false);
        stretcher.reset();
        ui_dirty = true;
    };

    auto triggerPlayPauseToggle = [&]() {
        if ((hud.wall_time_sec - last_spacebar_sec) < 0.12) return;
        bool expected = false;
        if (!spacebar_state->in_flight.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }
        last_spacebar_sec = hud.wall_time_sec;
        const bool cur_play = hud.is_playing;
        const BitwigRpcClient rpc_copy = bitwig_rpc;
        auto sb = spacebar_state;
        std::thread([rpc_copy, cur_play, sb]() {
            struct Guard {
                std::shared_ptr<SpacebarSharedState> st;
                ~Guard() { st->in_flight.store(false, std::memory_order_release); }
            } g{sb};
            SpacebarToggleOutcome out = handleSpacebarPlayPause(rpc_copy, cur_play, 220, nullptr);
            int code = out.toggled_bitwig ? (out.new_playing ? 4 : 3) : (out.new_playing ? 2 : 1);
            sb->result_state.store(code, std::memory_order_release);
        }).detach();
    };

    auto applySpeedPercent = [&](int new_pct, bool notify_toast) {
        new_pct = std::clamp(new_pct, 25, 125);
        hud.active_speed_pct = new_pct;
        chart.speed_pct = new_pct;
        hud.practice_mode = (new_pct <= 96);
        if (hud.practice_mode) {
            hud.practice_speed_pct = new_pct;
        }
        const double ref_bpm = (hud.base_bpm > 1.0) ? hud.base_bpm : chart.bpm;
        const double scaled_bpm = std::clamp(ref_bpm * (static_cast<double>(new_pct) / 100.0), 20.0, 300.0);
        hud.live_bpm = scaled_bpm;
        stretcher.setSpeed(static_cast<float>(new_pct) / 100.0f);
        comper.setLiveBpm(scaled_bpm);
        ignore_external_bpm_until_sec = hud.wall_time_sec + 0.70;
        std::thread([&bitwig_rpc, scaled_bpm]() {
            bitwig_rpc.setTempo(scaled_bpm, nullptr);
        }).detach();
        scheduleChartSaveBack();
        if (notify_toast) {
            char tbuf[96];
            if (hud.practice_mode) {
                std::snprintf(tbuf, sizeof(tbuf), "PRACTICE MODE: %d%% (%.1f BPM)", new_pct, scaled_bpm);
            } else {
                std::snprintf(tbuf, sizeof(tbuf), "FULL SPEED: %d%% (%.1f BPM)", new_pct, scaled_bpm);
            }
            showToast(tbuf);
        }
    };

    HighwayRenderer::TunerSmoother tuner_smoother;
    int last_primed_event_id = -999999;
    bool last_primed_was_chord = false;

    std::array<float, 4096> audio_scratch{};
    auto t_boot = std::chrono::steady_clock::now();
    auto t_prev = t_boot;
    double last_shm_probe_sec = -10.0;
    double last_theme_probe_sec = 0.0;
    double prev_beat = hud.current_beat;
    int pocket_count = 0;
    int in_pocket_hits = 0;
    double pocket_offset_sum_ms = 0.0;

    double last_render_wall_sec = -10.0;
    HighwayRenderer::updateUiAnimations(chart, hud, 0.0, true);

    auto setActiveViewMode = [&](int mode) {
        hud.open_select = HighwayHudState::SelectId::None;
        hud.hovered_select_option = -1;
        hud.show_comper_overlay = (mode == 1);
        hud.tuner_focus = (mode == 2);
        hud.show_help_overlay = (mode == 3);
        if (hud.show_comper_overlay) refreshComperHudState();
        ui_dirty = true;
    };

    auto triggerDropComp = [&]() {
        CompStitchResult sres{};
        std::string wav_out = "/tmp/nova-riff-comp.wav";
        if (comper.stitchAndWriteWav24(wav_out, nullptr, sres) && sres.ok) {
            std::string trk = active_track_name;
            double ls = hud.loop_start_beat;
            double le = hud.loop_end_beat;
            bool repl = hud.recomp_replace_mode;
            showToast("DROPPING STITCHED COMP TO BITWIG...");
            std::thread([wav_out, trk, ls, le, repl]() {
                BitwigRpcClient::triggerCliDropComp(wav_out, trk, ls, le, repl, nullptr, nullptr);
            }).detach();
        } else {
            showToast("NO RECORDED LOOP PASSES YET TO COMP");
        }
        ui_dirty = true;
    };

    auto applySelectOption = [&](HighwayHudState::SelectId sel_id, const HighwayRenderer::SelectOption& opt) {
        switch (sel_id) {
            case HighwayHudState::SelectId::Instrument: {
                const bool want_bass = (opt.value == "bass");
                const bool is_bass_now = (chart.instrument == "bass" || chart.strings == 4);
                if (want_bass != is_bass_now) {
                    if (!explicit_chart_loaded) {
                        chart = want_bass ? makeShowcaseBassChart() : makeShowcaseGuitarChart();
                    } else {
                        chart.instrument = want_bass ? "bass" : "guitar";
                        chart.strings = want_bass ? 4 : 6;
                        chart.tuning.clear();
                        chart.normalizeInstrumentDefaults();
                    }
                    dsp.setInstrumentMode(want_bass ? InstrumentMode::Bass : InstrumentMode::Guitar);
                    hud.selected_amp_rig_override.clear();
                    reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);
                    HighwayRenderer::updateSmoothFretCamera(chart, hud, 0.0, true);
                    scheduleChartSaveBack();
                    showToast(want_bass ? "INSTRUMENT: 4-STRING BASS" : "INSTRUMENT: 6-STRING GUITAR");
                }
                break;
            }
            case HighwayHudState::SelectId::Tuning:
            case HighwayHudState::SelectId::TunerTuning: {
                if (HighwayRenderer::applyTuningPreset(chart, opt.value)) {
                    scheduleChartSaveBack();
                    showToast("TUNING: " + opt.label);
                }
                break;
            }
            case HighwayHudState::SelectId::StringView: {
                hud.invert_strings = (opt.int_val != 0);
                showToast(hud.invert_strings ? "STRING ORDER: TABLATURE (LOW-E BOTTOM)"
                                             : "STRING ORDER: ROCKSMITH (LOW-E TOP)");
                break;
            }
            case HighwayHudState::SelectId::DropMode: {
                hud.recomp_replace_mode = (opt.int_val != 0);
                showToast(hud.recomp_replace_mode ? "COMP DROP MODE: REPLACE LOOP CLIP"
                                                  : "COMP DROP MODE: LAYER NEW CLIP");
                break;
            }
            case HighwayHudState::SelectId::AmpRig: {
                hud.selected_amp_rig_override = opt.value;
                showToast(opt.value.empty() ? "AMP RIG FIT: AUTO (AUDITOR)"
                                            : ("AMP RIG TARGET: " + opt.label));
                break;
            }
            case HighwayHudState::SelectId::PracticeSpeed: {
                applySpeedPercent(opt.int_val, true);
                break;
            }
            case HighwayHudState::SelectId::Difficulty: {
                int lvl = std::clamp(opt.int_val, 1, 5);
                BrainBridge::applyDynamicDifficulty(chart, lvl);
                scheduleChartSaveBack();
                showToast("DYNAMIC DIFFICULTY: " + std::to_string(lvl) + "/5");
                break;
            }
            case HighwayHudState::SelectId::ComperFilter: {
                hud.comper_filter_mode = std::clamp(opt.int_val, 0, 3);
                showToast("COMPER VIEW: " + opt.label);
                break;
            }
            case HighwayHudState::SelectId::ComperSort: {
                hud.comper_sort_mode = std::clamp(opt.int_val, 0, 2);
                showToast("COMPER SORT: " + opt.label);
                break;
            }
            case HighwayHudState::SelectId::None:
            default:
                break;
        }
        hud.open_select = HighwayHudState::SelectId::None;
        hud.hovered_select_option = -1;
        ui_dirty = true;
    };

    bool running = true;
    while (running && !g_sig_stop.load(std::memory_order_relaxed)) {
        auto t_now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(t_now - t_prev).count();
        t_prev = t_now;
        dt = std::clamp(dt, 0.0001, 0.1);
        hud.wall_time_sec = std::chrono::duration<double>(t_now - t_boot).count();
        const double inst_fps = 1.0 / dt;
        hud.fps_estimate = (hud.fps_estimate <= 0.5) ? inst_fps : (0.92 * hud.fps_estimate + 0.08 * inst_fps);

        // Hot-reload Omarchy desktop theme every ~1.5s if mtime changed
        if (hud.wall_time_sec - last_theme_probe_sec > 1.5) {
            last_theme_probe_sec = hud.wall_time_sec;
            OmarchyTheme probed = OmarchyTheme::loadDefaultOrUser();
            if (probed.loaded_mtime != theme.loaded_mtime) {
                theme = probed;
                ui_dirty = true;
            }
        }

        // Re-probe /dev/shm/nova-riff-sync if not mapped yet
        if (!shm && (hud.wall_time_sec - last_shm_probe_sec > 0.30)) {
            last_shm_probe_sec = hud.wall_time_sec;
            shm = openConfiguredRiffShmReadOnly();
            shm_di_cursor = UINT64_MAX;
        }

        // Watch NovaRiffShm::chart_seq for live Bitwig project-tab switch / auto-hydration
        if (shm) {
            uint64_t cur_cseq = shm->chart_seq.load(std::memory_order_acquire);
            if (cur_cseq > 0 && (cur_cseq & 1u) == 0u && cur_cseq != last_seen_chart_seq) {
                std::string new_json;
                uint64_t verified_seq = 0;
                std::string new_sock, new_track;
                if (readChartJson(shm, new_json, &verified_seq, &new_sock, &new_track)) {
                    last_seen_chart_seq = verified_seq;
                    if (!new_sock.empty()) active_ipc_sock = new_sock;
                    if (!new_track.empty()) active_track_name = new_track;

                    if (new_json != last_pushed_chart_json) {
                        RiffChart hydrated;
                        if (RiffChart::parseFromJson(new_json, hydrated, nullptr)) {
                            chart = std::move(hydrated);
                            hud.base_bpm = (chart.bpm > 1.0) ? chart.bpm : hud.base_bpm;
                            base_bpm_adopted_from_shm = false;
                            last_primed_event_id = -999999;
                            dsp.clearExpectedChord();
                            dsp.setInstrumentMode(chart.instrument == "bass" ? InstrumentMode::Bass
                                                                             : InstrumentMode::Guitar);
                            stretcher.setSpeed(static_cast<float>(chart.speed_pct) / 100.0f);
                            reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);
                            HighwayRenderer::updateSmoothFretCamera(chart, hud, 0.0, true);
                            showToast("Hydrated chart from Bitwig: " + chart.title);
                            ui_dirty = true;
                        }
                    }
                }
            }

            // Watch NovaRiffShm::audit_generation for live bin/nova-audit-riff --push-overlay updates!
            uint64_t cur_agen = shm->audit_generation.load(std::memory_order_acquire);
            if (cur_agen != last_seen_audit_gen) {
                std::string new_aud_json;
                uint64_t verified_gen = 0;
                if (readAuditJson(shm, new_aud_json, &verified_gen)) {
                    last_seen_audit_gen = verified_gen;
                    std::vector<RiffBarAudit> parsed_audits;
                    if (parse_riff_audits_json(new_aud_json, parsed_audits)) {
                        comper.apply_external_audits(parsed_audits);
                        hud.has_take_summary = false;
                        refreshComperHudState();
                        showToast("NOVA AUDIT: Loaded " + std::to_string(parsed_audits.size()) +
                                  " bar technique cues", 3.5);
                        ui_dirty = true;
                    }
                } else if ((shm->flags.load(std::memory_order_acquire) & kFlagHasAudits) == 0u) {
                    last_seen_audit_gen = cur_agen;
                    comper.clear_external_audits();
                    refreshComperHudState();
                    ui_dirty = true;
                }
            }
        }

        // Poll SDL3 events & keyboard shortcuts
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                running = false;
            } else if (ev.type == SDL_EVENT_WINDOW_RESIZED || ev.type == SDL_EVENT_WINDOW_EXPOSED) {
                ui_dirty = true;
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                int ww = 1280, wh = 760;
                SDL_GetWindowSize(win, &ww, &wh);
                if (ww > 0 && wh > 0) {
                    float cx = -1000.0f, cy = -1000.0f;
                    const bool in_canvas = HighwayRenderer::mapWindowToCanonical(ev.motion.x, ev.motion.y, ww, wh, cx, cy);
                    hud.mouse_x = cx;
                    hud.mouse_y = cy;
                    if (hud.open_select != HighwayHudState::SelectId::None) {
                        if (!in_canvas) {
                            hud.hovered_select_option = -1;
                        } else {
                            const auto opts = HighwayRenderer::selectOptions(hud.open_select, chart, hud);
                            int hov_idx = -1;
                            for (size_t i = 0; i < opts.size(); ++i) {
                                if (HighwayRenderer::selectOptionRect(hud.open_select, opts.size(), i)
                                        .contains(hud.mouse_x, hud.mouse_y)) {
                                    hov_idx = static_cast<int>(i);
                                    break;
                                }
                            }
                            hud.hovered_select_option = hov_idx;
                        }
                    }
                    ui_dirty = true;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                hud.mouse_down = false;
                ui_dirty = true;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                hud.mouse_down = true;
                ui_dirty = true;
                int ww = 1280, wh = 760;
                SDL_GetWindowSize(win, &ww, &wh);
                if (ww > 0 && wh > 0) {
                    float cx = -1000.0f, cy = -1000.0f;
                    if (!HighwayRenderer::mapWindowToCanonical(ev.button.x, ev.button.y, ww, wh, cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::None;
                        hud.hovered_select_option = -1;
                        continue;
                    }
                    hud.mouse_x = cx;
                    hud.mouse_y = cy;

                    // 1. If a Select dropdown popover is open, intercept option click or outside dismiss FIRST!
                    if (hud.open_select != HighwayHudState::SelectId::None) {
                        const auto cur_sel = hud.open_select;
                        const auto opts = HighwayRenderer::selectOptions(cur_sel, chart, hud);
                        const auto menu_r = HighwayRenderer::selectMenuRect(cur_sel, opts.size(), nullptr);
                        if (menu_r.contains(cx, cy)) {
                            for (size_t i = 0; i < opts.size(); ++i) {
                                if (HighwayRenderer::selectOptionRect(cur_sel, opts.size(), i).contains(cx, cy)) {
                                    applySelectOption(cur_sel, opts[i]);
                                    break;
                                }
                            }
                        } else {
                            hud.open_select = HighwayHudState::SelectId::None;
                            hud.hovered_select_option = -1;
                        }
                        continue;
                    }

                    // 2. Top Header Controls (always accessible)
                    if (isCloseButtonCanonical(cx, cy)) {
                        running = false;
                    } else if (HighwayRenderer::SelectHitboxes::kInstrument.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::Instrument;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::HeaderHitboxes::kModeHighway.contains(cx, cy)) {
                        setActiveViewMode(0);
                    } else if (HighwayRenderer::HeaderHitboxes::kModeComper.contains(cx, cy)) {
                        setActiveViewMode(1);
                    } else if (HighwayRenderer::HeaderHitboxes::kModeTuner.contains(cx, cy)) {
                        setActiveViewMode(2);
                    } else if (HighwayRenderer::HeaderHitboxes::kModeKeys.contains(cx, cy)) {
                        setActiveViewMode(3);
                    } else if (HighwayRenderer::HeaderHitboxes::kPlayPauseBtn.contains(cx, cy)) {
                        triggerPlayPauseToggle();
                    } else if (HighwayRenderer::HeaderHitboxes::kLoopBtn.contains(cx, cy)) {
                        hud.is_looping = !hud.is_looping;
                        showToast(hud.is_looping ? "LOOP REPEAT: ON" : "LOOP REPEAT: OFF");
                    } else if (HighwayRenderer::HeaderHitboxes::kDropCompBtn.contains(cx, cy)) {
                        triggerDropComp();
                    }
                    // 3. Active Modal Overlays (Shortcuts / Precision Tuner / Loop Comper)
                    else if (hud.show_help_overlay) {
                        if (HighwayRenderer::CoachHitboxes::kModalCloseBtn.contains(cx, cy)) {
                            hud.show_help_overlay = false;
                        }
                    } else if (hud.tuner_focus && !hud.show_comper_overlay) {
                        if (HighwayRenderer::CoachHitboxes::kModalCloseBtn.contains(cx, cy)) {
                            hud.tuner_focus = false;
                        } else if (HighwayRenderer::SelectHitboxes::kTunerTuning.contains(cx, cy)) {
                            hud.open_select = HighwayHudState::SelectId::TunerTuning;
                            hud.hovered_select_option = -1;
                        }
                    } else if (hud.show_comper_overlay) {
                        const int l_start = chart.beatToBarNumber(hud.loop_start_beat);
                        const int l_end = std::max(l_start, chart.beatToBarNumber(std::max(hud.loop_start_beat, hud.loop_end_beat - 0.01)));
                        const int grid_bars = std::clamp(l_end - l_start + 1, 1, 8);
                        if (HighwayRenderer::CoachHitboxes::kComperCloseBtn.contains(cx, cy)) {
                            hud.show_comper_overlay = false;
                        } else if (HighwayRenderer::SelectHitboxes::kComperFilter.contains(cx, cy)) {
                            hud.open_select = HighwayHudState::SelectId::ComperFilter;
                            hud.hovered_select_option = -1;
                        } else if (HighwayRenderer::SelectHitboxes::kComperSort.contains(cx, cy)) {
                            hud.open_select = HighwayHudState::SelectId::ComperSort;
                            hud.hovered_select_option = -1;
                        } else if (HighwayRenderer::CoachHitboxes::kComperPunchInBtn.contains(cx, cy)) {
                            const RiffBarAudit* sel = nullptr;
                            for (const auto& ps : hud.comp_passes) {
                                if (ps.pass_index == hud.selected_comp_pass) {
                                    for (const auto& ba : ps.bar_audits) {
                                        if (ba.bar_index == hud.selected_comp_bar) {
                                            sel = &ba;
                                            break;
                                        }
                                    }
                                    break;
                                }
                            }
                            if (!sel) {
                                for (const auto& ba : hud.bar_audits) {
                                    if (ba.bar_index == hud.selected_comp_bar) {
                                        sel = &ba;
                                        break;
                                    }
                                }
                            }
                            if (!sel && !hud.bar_audits.empty()) sel = &hud.bar_audits.front();
                            if (sel) triggerPunchInRedo(*sel);
                        } else {
                            // Match the same filtered/sorted row order as the renderer
                            std::vector<const CompPassSummary*> vis_passes;
                            for (const auto& ps : hud.comp_passes) {
                                bool keep = true;
                                if (hud.comper_filter_mode == 1) keep = ps.starred;
                                else if (hud.comper_filter_mode == 2) keep = !ps.trashed && ps.technique_score >= 82.0f;
                                else if (hud.comper_filter_mode == 3) {
                                    keep = false;
                                    for (const auto& ba : ps.bar_audits) {
                                        if (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN") { keep = true; break; }
                                    }
                                }
                                if (keep) vis_passes.push_back(&ps);
                            }
                            if (hud.comper_sort_mode == 1) {
                                std::stable_sort(vis_passes.begin(), vis_passes.end(),
                                                 [](const CompPassSummary* a, const CompPassSummary* b) {
                                                     return a->technique_score > b->technique_score;
                                                 });
                            } else if (hud.comper_sort_mode == 2) {
                                std::stable_sort(vis_passes.begin(), vis_passes.end(),
                                                 [](const CompPassSummary* a, const CompPassSummary* b) {
                                                     return a->di_score > b->di_score;
                                                 });
                            }
                            const int n_rows = std::min<int>(6, static_cast<int>(vis_passes.size()));
                            bool handled_row = false;
                            for (int r = 0; r < n_rows && !handled_row; ++r) {
                                const int pass_idx = vis_passes[static_cast<size_t>(r)]->pass_index;
                                if (HighwayRenderer::comperStarBtnRect(r).contains(cx, cy)) {
                                    bool next_v = !comper.is_take_starred(pass_idx);
                                    comper.set_take_starred(pass_idx, next_v);
                                    refreshComperHudState();
                                    showToast("PASS #" + std::to_string(pass_idx + 1) +
                                              (next_v ? " STARRED (+8% AUTO-COMP)" : " UNSTARRED"));
                                    handled_row = true;
                                } else if (HighwayRenderer::comperTrashBtnRect(r).contains(cx, cy)) {
                                    bool next_v = !comper.is_take_trashed(pass_idx);
                                    comper.set_take_trashed(pass_idx, next_v);
                                    refreshComperHudState();
                                    showToast("PASS #" + std::to_string(pass_idx + 1) +
                                              (next_v ? " TRASHED (EXCLUDED)" : " RESTORED"));
                                    handled_row = true;
                                } else {
                                    for (int b = 0; b < grid_bars; ++b) {
                                        if (HighwayRenderer::comperCellRect(r, b, grid_bars).contains(cx, cy)) {
                                            hud.selected_comp_pass = pass_idx;
                                            hud.selected_comp_bar = b;
                                            handled_row = true;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    // 4. Left & Right Studio Panel Controls & Styled Select Dropdowns
                    else if (HighwayRenderer::PracticeHitboxes::kTunerExpandBtn.contains(cx, cy)) {
                        setActiveViewMode(2);
                    } else if (HighwayRenderer::SelectHitboxes::kTuning.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::Tuning;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::SelectHitboxes::kStringView.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::StringView;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::SelectHitboxes::kDropMode.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::DropMode;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::SelectHitboxes::kAmpRig.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::AmpRig;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::SelectHitboxes::kPracticeSpeed.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::PracticeSpeed;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::SelectHitboxes::kDifficulty.contains(cx, cy)) {
                        hud.open_select = HighwayHudState::SelectId::Difficulty;
                        hud.hovered_select_option = -1;
                    } else if (HighwayRenderer::PracticeHitboxes::kToggleBtn.contains(cx, cy)) {
                        if (hud.practice_mode) {
                            applySpeedPercent(100, true);
                        } else {
                            applySpeedPercent(std::clamp(hud.practice_speed_pct, 25, 95), true);
                        }
                    } else if (HighwayRenderer::PracticeHitboxes::kWaitBtn.contains(cx, cy)) {
                        hud.wait_for_note = !hud.wait_for_note;
                        if (!hud.wait_for_note) {
                            stretcher.setWaitForNoteFreeze(false);
                            if (wait_paused_bitwig) {
                                wait_paused_bitwig = false;
                                std::thread([&bitwig_rpc]() { bitwig_rpc.setPlaying(true, nullptr); }).detach();
                            }
                        }
                        showToast(hud.wait_for_note ? "WAIT-FOR-NOTE: ON" : "WAIT-FOR-NOTE: OFF");
                    } else if (HighwayRenderer::CoachHitboxes::kDiResetBtn.contains(cx, cy) ||
                               HighwayRenderer::CoachHitboxes::kDiMeterBar.contains(cx, cy)) {
                        reset_live_di_peak(local_di_state);
                        hud.di_peak_hold_dbfs = -120.0;
                        hud.di_clipped_count = 0;
                        if (!active_ipc_sock.empty()) {
                            std::string sock_copy = active_ipc_sock;
                            std::thread([sock_copy]() { sendResetDiPeakToClapSocket(sock_copy); }).detach();
                        }
                        showToast("DI PEAK HOLD & CLIP COUNTER RESET");
                    } else if (HighwayRenderer::CoachHitboxes::kComperToggleBtn.contains(cx, cy)) {
                        setActiveViewMode(hud.show_comper_overlay ? 0 : 1);
                    } else if (HighwayRenderer::CoachHitboxes::kQuickPunchInBtn.contains(cx, cy)) {
                        const RiffBarAudit* worst = nullptr;
                        for (const auto& ba : hud.bar_audits) {
                            if (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN") {
                                if (!worst ||
                                    (ba.verdict == "REDO_PUNCH_IN" && worst->verdict != "REDO_PUNCH_IN") ||
                                    (ba.verdict == worst->verdict && ba.technique_score < worst->technique_score)) {
                                    worst = &ba;
                                }
                            }
                        }
                        if (worst) {
                            triggerPunchInRedo(*worst);
                        } else {
                            setActiveViewMode(1);
                        }
                    } else {
                        // Clickable Zone B Bar Tiles -> 1-click Punch-In Redo on flagged REDO/TIGHTEN bars!
                        const int bpb_c = std::max(1, chart.beats_per_bar);
                        const int l_start = chart.beatToBarNumber(hud.loop_start_beat);
                        const int l_end = std::max(l_start, chart.beatToBarNumber(std::max(hud.loop_start_beat, hud.loop_end_beat - 0.01)));
                        const int n_tiles = std::clamp(l_end - l_start + 1, 1, 8);
                        for (int ti = 0; ti < n_tiles; ++ti) {
                            if (HighwayRenderer::zoneBBarTileRect(ti, n_tiles).contains(cx, cy)) {
                                double b_beat0 = hud.loop_start_beat + static_cast<double>(ti * bpb_c);
                                const RiffBarAudit* hit_ba = nullptr;
                                for (const auto& ba : hud.bar_audits) {
                                    if (ba.bar_index == ti ||
                                        (ba.end_beat > ba.start_beat + 0.1 &&
                                         b_beat0 >= ba.start_beat - 0.15 && b_beat0 < ba.end_beat - 0.15)) {
                                        hit_ba = &ba;
                                        break;
                                    }
                                }
                                if (hit_ba && (hit_ba->verdict == "REDO_PUNCH_IN" || hit_ba->verdict == "TIGHTEN")) {
                                    triggerPunchInRedo(*hit_ba);
                                } else {
                                    hud.selected_comp_bar = ti;
                                    setActiveViewMode(1);
                                }
                                break;
                            }
                        }
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                ui_dirty = true;
                SDL_Keycode key = ev.key.key;
                SDL_Keymod mod = ev.key.mod;

                if (key == SDLK_Q) {
                    running = false;
                } else if (key == SDLK_ESCAPE) {
                    if (hud.open_select != HighwayHudState::SelectId::None) {
                        hud.open_select = HighwayHudState::SelectId::None;
                        hud.hovered_select_option = -1;
                    } else if (hud.show_help_overlay) hud.show_help_overlay = false;
                    else if (hud.tuner_focus) hud.tuner_focus = false;
                    else if (hud.show_comper_overlay) hud.show_comper_overlay = false;
                    else running = false;
                } else if (key == SDLK_G) {
                    setActiveViewMode(hud.show_comper_overlay ? 0 : 1);
                } else if (key == SDLK_QUESTION || key == SDLK_F1 ||
                           (key == SDLK_SLASH && (mod & SDL_KMOD_SHIFT))) {
                    setActiveViewMode(hud.show_help_overlay ? 0 : 3);
                } else if (key == SDLK_SPACE) {
                    if ((mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0) {
                        triggerPlayPauseToggle();
                    }
                } else if (key == SDLK_P) {
                    if (hud.practice_mode) {
                        applySpeedPercent(100, true);
                    } else {
                        applySpeedPercent(std::clamp(hud.practice_speed_pct, 25, 95), true);
                    }
                } else if (key == SDLK_R) {
                    hud.riff_repeater_on = !hud.riff_repeater_on;
                    showToast(hud.riff_repeater_on ? "RIFF REPEATER: ON" : "RIFF REPEATER: OFF");
                } else if (key == SDLK_W) {
                    hud.wait_for_note = !hud.wait_for_note;
                    if (!hud.wait_for_note) {
                        stretcher.setWaitForNoteFreeze(false);
                        if (wait_paused_bitwig) {
                            wait_paused_bitwig = false;
                            std::thread([&bitwig_rpc]() { bitwig_rpc.setPlaying(true, nullptr); }).detach();
                        }
                    }
                    showToast(hud.wait_for_note ? "WAIT-FOR-NOTE: ON" : "WAIT-FOR-NOTE: OFF");
                } else if (key == SDLK_LEFTBRACKET || key == SDLK_RIGHTBRACKET) {
                    int delta = (key == SDLK_RIGHTBRACKET) ? 5 : -5;
                    applySpeedPercent(hud.active_speed_pct + delta, true);
                } else if (key == SDLK_MINUS || key == SDLK_EQUALS) {
                    double shift = static_cast<double>(chart.beats_per_bar * 4) * ((key == SDLK_EQUALS) ? 1.0 : -1.0);
                    double loop_len = std::max(static_cast<double>(chart.beats_per_bar),
                                               hud.loop_end_beat - hud.loop_start_beat);
                    double new_start = std::max(0.0, hud.loop_start_beat + shift);
                    hud.loop_start_beat = new_start;
                    hud.loop_end_beat = new_start + loop_len;
                    hud.current_beat = new_start;
                    reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);
                    std::thread([&bitwig_rpc, new_start, loop_len]() {
                        bitwig_rpc.setLoopAndPosition(new_start, loop_len, true, nullptr);
                    }).detach();
                    showToast("LOOP SHIFTED TO BAR " + std::to_string(chart.beatToBarNumber(new_start)));
                } else if (key >= SDLK_1 && key <= SDLK_5) {
                    int lvl = static_cast<int>(key - SDLK_1) + 1;
                    BrainBridge::applyDynamicDifficulty(chart, lvl);
                    scheduleChartSaveBack();
                    showToast("DYNAMIC DIFFICULTY: " + std::to_string(lvl) + "/5");
                } else if (key == SDLK_I) {
                    hud.invert_strings = !hud.invert_strings;
                    showToast(hud.invert_strings ? "STRING ORDER: TAB (LOW-E BOTTOM)"
                                                 : "STRING ORDER: ROCKSMITH (LOW-E TOP)");
                } else if (key == SDLK_T) {
                    setActiveViewMode(hud.tuner_focus ? 0 : 2);
                    showToast(hud.tuner_focus ? "PRECISION TUNER: ON" : "PRECISION TUNER: OFF");
                } else if (key == SDLK_M) {
                    hud.recomp_replace_mode = !hud.recomp_replace_mode;
                    showToast(hud.recomp_replace_mode ? "DROP-COMP: REPLACE OLD CLIP"
                                                      : "DROP-COMP: LAYER NEW CLIP");
                } else if (key == SDLK_C) {
                    triggerDropComp();
                }
            }
        }

        // Apply completed non-blocking Spacebar / Play-Pause toggle outcome on UI thread
        if (int sp_code = spacebar_state->result_state.exchange(0, std::memory_order_acq_rel); sp_code != 0) {
            const bool toggled_daw = (sp_code == 3 || sp_code == 4);
            const bool new_play = (sp_code == 2 || sp_code == 4);
            if (!new_play) {
                stopAllLocalPlayback();
            } else {
                hud.is_playing = true;
                ui_dirty = true;
            }
            if (toggled_daw) {
                hud.bitwig_connected = true;
                showToast(new_play ? "BITWIG: PLAYING" : "BITWIG: PAUSED");
            } else {
                showToast(new_play ? "PLAYBACK: PLAYING" : "PLAYBACK: PAUSED");
            }
        }

        // 1. Transport Sync & Bidirectional Dynamic DAW BPM / Practice Mode Sync (#1346)
        TransportSnapshot snap{};
        bool shm_fresh = shm && readTransportSnapshot(shm, snap) && snap.valid && !snap.stale;
        const HostTransportSyncResult hsync = syncHostTransportToHud(
            host_sync_state, shm_fresh, snap.isPlaying(), hud.is_playing);
        if (hsync.stop_triggered) {
            stopAllLocalPlayback();
        }
        double raw_peak_dbfs = -120.0;
        if (shm_fresh) {
            hud.shm_tap_active = snap.isTapActive();
            hud.bitwig_connected = true;
            double live_daw_bpm = resolveEffectiveBpm(snap, chart.bpm);
            hud.live_bpm = live_daw_bpm;
            comper.setLiveBpm(hud.live_bpm);

            // On first live Bitwig connection, if chart had generic default 120 BPM, adopt DAW BPM as 100% base
            if (!base_bpm_adopted_from_shm && live_daw_bpm > 1.0) {
                base_bpm_adopted_from_shm = true;
                if (std::fabs(chart.bpm - 120.0) < 0.1 && std::fabs(live_daw_bpm - 120.0) > 1.0 && !hud.practice_mode) {
                    hud.base_bpm = live_daw_bpm;
                }
            }

            // Bidirectional Practice Sync: if the user slows down Bitwig's BPM directly, NOVA Riff
            // automatically tracks the slower speed % and illuminates Practice Mode!
            if (hud.wall_time_sec >= ignore_external_bpm_until_sec && hud.base_bpm > 1.0) {
                int live_pct = std::clamp(static_cast<int>(std::llround((live_daw_bpm / hud.base_bpm) * 100.0)), 25, 150);
                if (live_pct != hud.active_speed_pct) {
                    hud.active_speed_pct = live_pct;
                    chart.speed_pct = std::clamp(live_pct, 25, 125);
                    stretcher.setSpeed(static_cast<float>(live_pct) / 100.0f);
                    if (live_pct <= 96) {
                        hud.practice_mode = true;
                        hud.practice_speed_pct = std::clamp(live_pct, 25, 95);
                    } else if (live_pct >= 98 && live_pct <= 102) {
                        hud.practice_mode = false;
                    }
                }
            }

            hud.is_playing = hsync.is_playing;
            hud.is_looping = snap.isLooping();
            hud.current_beat = snap.interpolated_ppq;
            if (snap.ppq_loop_end > snap.ppq_loop_start + 0.5) {
                if (std::fabs(snap.ppq_loop_start - hud.loop_start_beat) > 1e-3 ||
                    std::fabs(snap.ppq_loop_end - hud.loop_end_beat) > 1e-3) {
                    hud.loop_start_beat = snap.ppq_loop_start;
                    hud.loop_end_beat = snap.ppq_loop_end;
                    reconfigureComper(hud.loop_start_beat, hud.loop_end_beat, hud.live_bpm);
                    for (auto& e : chart.events) e.judged = false;
                }
            }
            if (!active_track_name.empty()) {
                hud.audio_source_label = "SHM TAP: " + active_track_name;
            } else {
                hud.audio_source_label = "SHM TAP: Bitwig Live";
            }
            float pk = std::max(1e-5f, snap.input_peak);
            raw_peak_dbfs = 20.0 * std::log10(static_cast<double>(pk));
            hud.di_peak_hold_dbfs = static_cast<double>(snap.di_peak_hold_dbfs);
            hud.di_hum_db = static_cast<double>(snap.di_hum_db);
            hud.di_clipped_count = snap.di_clipped_count;
            hud.di_dull_flag = snap.isDiDull();
            hud.di_hum_flag = snap.isDiHum();
        } else {
            hud.shm_tap_active = false;
            hud.is_playing = hsync.is_playing;
            if (!pw_attempted) {
                pw_attempted = true;
                pw_capture.start(chart.instrument, 48000, nullptr);
            }
            hud.pipewire_active = pw_capture.isActive();
            hud.audio_source_label = hud.pipewire_active
                                         ? ("PIPEWIRE: " + pw_capture.targetPortName())
                                         : "STANDALONE CLOCK";
            double standalone_bpm = hud.base_bpm * (static_cast<double>(hud.active_speed_pct) / 100.0);
            hud.live_bpm = standalone_bpm;
            comper.setLiveBpm(standalone_bpm);

            if (hud.is_playing && !stretcher.isWaitForNoteFrozen()) {
                hud.current_beat += dt * (standalone_bpm / 60.0);
                if (hud.is_looping && hud.loop_end_beat > hud.loop_start_beat &&
                    hud.current_beat >= hud.loop_end_beat) {
                    hud.current_beat = hud.loop_start_beat +
                                       std::fmod(hud.current_beat - hud.loop_start_beat,
                                                 hud.loop_end_beat - hud.loop_start_beat);
                }
            }
        }

        // Detect loop wrap-around -> score completed pass & persist bar_mastery to VST3/CLAP
        if (hud.is_looping && prev_beat > hud.current_beat + 1.0) {
            bool mastery_changed = false;
            int b_start = chart.beatToBarNumber(hud.loop_start_beat);
            int b_end = chart.beatToBarNumber(std::max(hud.loop_start_beat, hud.loop_end_beat - 0.01));
            for (int b = b_start; b <= b_end; ++b) {
                double b0 = static_cast<double>((b - 1) * chart.beats_per_bar);
                double b1 = b0 + static_cast<double>(chart.beats_per_bar);
                int total_ev = 0;
                double grade_sum = 0.0;
                for (const auto& cev : chart.events) {
                    if (cev.beat >= b0 - 1e-4 && cev.beat < b1 - 1e-4) {
                        ++total_ev;
                        if (cev.judged && cev.last_grade > 0) {
                            grade_sum += (cev.last_grade == 3 ? 100.0 : (cev.last_grade == 2 ? 86.0 : 68.0));
                        }
                    }
                }
                if (total_ev > 0 && grade_sum > 0.0) {
                    double score = grade_sum / static_cast<double>(total_ev);
                    auto& bm = chart.bar_mastery[b];
                    bm.bar_number = b;
                    if (score > bm.score_pct) {
                        bm.score_pct = score;
                        bm.locked = (bm.score_pct >= 95.0);
                        mastery_changed = true;
                    }
                }
            }
            for (auto& cev : chart.events) cev.judged = false;
            hud.current_pass = static_cast<int>(comper.activePassIndex()) + 1;
            if (mastery_changed) scheduleChartSaveBack();
        }
        prev_beat = hud.current_beat;

        // Prime expected chord / pitch hint ONLY when the active event changes (zero per-frame reset!)
        const RiffEvent* next_ev = nullptr;
        for (const auto& cev : chart.events) {
            if (!cev.judged && std::fabs(cev.beat - hud.current_beat) <= 0.35) {
                next_ev = &cev;
                break;
            }
        }
        if (next_ev) {
            if (next_ev->id != last_primed_event_id) {
                last_primed_event_id = next_ev->id;
                last_primed_was_chord = next_ev->is_chord;
                if (next_ev->is_chord) {
                    int8_t flist[kMaxChordNotes] = {-1, -1, -1, -1, -1, -1};
                    uint8_t tlist[kMaxChordNotes] = {40, 45, 50, 55, 59, 64};
                    for (int s = 0; s < chart.strings && s < static_cast<int>(kMaxChordNotes); ++s) {
                        flist[s] = static_cast<int8_t>(next_ev->frets[static_cast<size_t>(s)]);
                        tlist[s] = static_cast<uint8_t>(chart.tuning[static_cast<size_t>(s)]);
                    }
                    dsp.setExpectedChord(ChordTemplate::fromFrets(
                        next_ev->chord_name.c_str(), flist, tlist, static_cast<size_t>(chart.strings)));
                } else {
                    dsp.clearExpectedChord();
                    if (!next_ev->pitches.empty()) {
                        int exp_m = next_ev->pitches[0];
                        if (chart.instrument == "bass" && exp_m >= 38) exp_m -= 12;
                        dsp.setAnchorMidiHint(exp_m);
                    }
                }
            }

            // Wait-For-Note freeze check (works in both standalone AND Bitwig-synced Practice Mode!)
            if (hud.wait_for_note && hud.is_playing && hud.current_beat >= next_ev->beat) {
                if (!shm_fresh) {
                    stretcher.setWaitForNoteFreeze(true);
                } else if (!wait_paused_bitwig) {
                    wait_paused_bitwig = true;
                    std::thread([&bitwig_rpc]() { bitwig_rpc.setPlaying(false, nullptr); }).detach();
                }
            }
        } else if (last_primed_was_chord) {
            last_primed_event_id = -999999;
            last_primed_was_chord = false;
            dsp.clearExpectedChord();
        }

        // 2. Drain live DI samples (from SHM ring or PipeWire fallback) -> DSP & LoopComper
        size_t got_samples = 0;
        if (shm_fresh) {
            got_samples = drainDiSamples(shm, shm_di_cursor, audio_scratch.data(),
                                         static_cast<uint32_t>(audio_scratch.size()));
        } else if (hud.pipewire_active) {
            got_samples = pw_capture.drainSamples(audio_scratch.data(), audio_scratch.size());
            float pk = std::max(1e-5f, pw_capture.lastPeakLinear());
            raw_peak_dbfs = 20.0 * std::log10(static_cast<double>(pk));
        }

        bool block_pitched = false;
        int block_midi = 0;
        double block_cents = 0.0;
        double block_bend = 0.0;

        if (got_samples == 0 && (shm_fresh || hud.pipewire_active)) {
            // Intermediate VSync frame between audio callbacks: preserve latest tuner lock
            const auto& lt = dsp.latestTuner();
            if (lt.pitched && lt.midi_note > 0) {
                block_pitched = true;
                block_midi = lt.midi_note;
                block_cents = lt.cents_offset;
            }
            const auto& lp = dsp.latestPitch();
            if (lp.pitched && lp.midi_note > 0) {
                block_bend = std::max(0.0f, lp.bend_cents_from_anchor);
            }
        }

        if (got_samples > 0) {
            if (!shm_fresh) {
                LiveDiFrameMetrics ldm = analyze_live_di_frame(
                    audio_scratch.data(), got_samples, 48000, local_di_state);
                hud.di_peak_hold_dbfs = static_cast<double>(ldm.peak_hold_dbfs);
                hud.di_hum_db = static_cast<double>(ldm.hum_60hz_db);
                hud.di_clipped_count = ldm.clipped_count;
                hud.di_dull_flag = ldm.dull_di_flag;
                hud.di_hum_flag = (ldm.hum_60hz_db > -48.0f);
            }
            // Capture every single DI sample for gapless LoopComper WAV stitching
            comper.captureBlock(audio_scratch.data(), got_samples, hud.current_beat,
                                hud.live_bpm, hud.is_playing, hud.is_looping);

            // Feed ALL drained samples continuously so PrecisionTuner's 4096-sample ring stays
            // gapless (chord verifier already caps idle backlog evaluations cleanly!)
            DspBlockResult dres{};
            if (shm_fresh) {
                dsp.processBlockWithShm(shm, hud.live_bpm, audio_scratch.data(), got_samples,
                                        snap.host_sample_pos, hud.current_beat, dres);
            } else {
                dsp.processBlock(audio_scratch.data(), got_samples, 0, hud.current_beat, hud.live_bpm, dres);
            }

            // Use the dedicated 4096-sample FFT-MPM PrecisionTuner for rock-solid chromatic tuning
            // (phase-invariant, zero Low-E octave jumps, +-0.25c precision!)
            if (dres.tuner.pitched && dres.tuner.midi_note > 0) {
                block_pitched = true;
                block_midi = dres.tuner.midi_note;
                block_cents = dres.tuner.cents_offset;
            }
            if (dres.pitch.pitched && dres.pitch.midi_note > 0) {
                block_bend = std::max(0.0f, dres.pitch.bend_cents_from_anchor);
            }

            if (next_ev && (dres.num_onsets > 0 || dres.pitch.locked || dres.chord.matched)) {
                double onset_ppq = (dres.num_onsets > 0) ? dres.onsets[0].onset_ppq : hud.current_beat;
                int32_t err_ms = static_cast<int32_t>(std::llround(
                    beatOffsetToMs(onset_ppq - next_ev->beat, hud.live_bpm)));
                int32_t exp_midi = next_ev->pitches.empty() ? 40 : next_ev->pitches[0];
                int32_t det_midi = dres.pitch.midi_note;
                if (chart.instrument == "bass" && exp_midi >= 38 && det_midi < 38) {
                    exp_midi -= 12;
                }
                int32_t packed = BrainBridge::instance().gradeHitRaw(
                    exp_midi,
                    det_midi,
                    static_cast<int32_t>(std::llround(dres.pitch.cents_offset)),
                    err_ms,
                    next_ev->is_chord ? 1 : 0,
                    dres.chord.chord_score_x1000);
                int grade = packed & 0x3;
                int timing = (packed >> 2) & 0x3;
                if (grade > 0) {
                    next_ev->judged = true;
                    next_ev->last_grade = grade;
                    next_ev->last_timing = timing;
                    next_ev->last_offset_ms = err_ms;
                    stretcher.notifyNoteMatched();
                    if (wait_paused_bitwig) {
                        wait_paused_bitwig = false;
                        std::thread([&bitwig_rpc]() { bitwig_rpc.setPlaying(true, nullptr); }).detach();
                    }

                    ++pocket_count;
                    if (std::abs(err_ms) <= 18) ++in_pocket_hits;
                    pocket_offset_sum_ms += err_ms;
                    hud.mean_pocket_ms = pocket_offset_sum_ms / static_cast<double>(pocket_count);
                    hud.in_pocket_pct = 100.0 * static_cast<double>(in_pocket_hits) / static_cast<double>(pocket_count);

                    hud.hit_sparks.push_back(HitSpark{
                        next_ev->primaryString(),
                        next_ev->primaryFret(),
                        grade,
                        timing,
                        err_ms,
                        hud.wall_time_sec
                    });
                    if (hud.hit_sparks.size() > 16) {
                        hud.hit_sparks.erase(hud.hit_sparks.begin());
                    }
                }
            }
        }

        // Check for newly finalized off-RT LoopComper pass audits -> Post-Take Coach Toast!
        {
            const uint32_t np = std::min<uint32_t>(comper.recordedPassCount(), static_cast<uint32_t>(kMaxCompPasses));
            for (uint32_t p = 0; p < np; ++p) {
                if (!announced_pass_audit[p] && comper.has_take_audit(static_cast<int>(p))) {
                    announced_pass_audit[p] = true;
                    RiffTakeAudit ta = comper.get_take_audit(static_cast<int>(p));
                    hud.has_take_summary = true;
                    hud.latest_tech_score = ta.tech.technique_score;
                    hud.latest_di_score = ta.di.di_score;
                    hud.latest_amp_rig = ta.tech.best_amp_rig;
                    hud.latest_tech_tag = ta.tech.tech_tag;
                    hud.selected_comp_pass = static_cast<int>(p);
                    refreshComperHudState();

                    // Pick top coaching focus bar for concise Post-Take Coach Toast
                    const RiffBarAudit* focus_bar = nullptr;
                    for (const auto& ba : ta.bar_audits) {
                        if (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN") {
                            if (!focus_bar ||
                                (ba.verdict == "REDO_PUNCH_IN" && focus_bar->verdict != "REDO_PUNCH_IN") ||
                                ba.technique_score < focus_bar->technique_score) {
                                focus_bar = &ba;
                            }
                        }
                    }
                    std::string rig_disp = HighwayRenderer::friendlyAmpRigName(ta.tech.best_amp_rig);
                    char ctoast[220];
                    if (focus_bar) {
                        int b_disp = chart.beatToBarNumber(focus_bar->start_beat);
                        std::snprintf(ctoast, sizeof(ctoast),
                                      "Pass %u: Tech %.0f | DI %.0f | Fit: %s - B%d %s",
                                      p + 1u,
                                      static_cast<double>(ta.tech.technique_score),
                                      static_cast<double>(ta.di.di_score),
                                      rig_disp.c_str(),
                                      b_disp,
                                      focus_bar->short_cue.c_str());
                    } else {
                        std::snprintf(ctoast, sizeof(ctoast),
                                      "Pass %u: Tech %.0f | DI %.0f | Fit: %s - All bars KEEP",
                                      p + 1u,
                                      static_cast<double>(ta.tech.technique_score),
                                      static_cast<double>(ta.di.di_score),
                                      rig_disp.c_str());
                    }
                    showToast(ctoast, 4.5);
                }
            }
        }

        // Smooth & average live tuner readout + needle + bend gauge + DI peak every frame
        tuner_smoother.update(block_pitched, block_midi, block_cents, block_bend,
                              raw_peak_dbfs, dt, hud.wall_time_sec, hud);

        HighwayRenderer::updateSmoothFretCamera(chart, hud, dt, false);
        HighwayRenderer::updateUiAnimations(chart, hud, dt, false);

        // Smart idle throttling: full 60-240fps VSync during playback/live pitch/UI animation,
        // near-zero idle CPU/GPU when paused & settled!
        const bool toast_active = (!hud.status_toast.empty() && hud.wall_time_sec < hud.status_toast_until_sec);
        const bool spark_active = !hud.hit_sparks.empty() &&
                                  (hud.wall_time_sec - hud.hit_sparks.back().spawned_sec <= 0.70);
        const bool live_signal = hud.pitch_detected || (hud.input_peak_dbfs > -54.0);
        const bool anim_active = HighwayRenderer::hasActiveUiAnimations(hud);
        const bool active_frame = hud.is_playing || live_signal || spark_active || toast_active ||
                                  anim_active || ui_dirty;

        if (active_frame || (hud.wall_time_sec - last_render_wall_sec) >= 0.12) {
            int vw = 1440, vh = 900;
            SDL_GetWindowSizeInPixels(win, &vw, &vh);
            renderer.renderOpenGLFrame(vw, vh, chart, hud, theme);
            SDL_GL_SwapWindow(win);
            last_render_wall_sec = hud.wall_time_sec;
            ui_dirty = false;
        } else {
            // Completely idle: sleep briefly (waking immediately on any SDL input event)
            SDL_WaitEventTimeout(nullptr, 25);
        }
    }

    comper.wait_for_pending_audits();
    pw_capture.stop();
    if (shm) closeRiffShm(shm);
    ::unlink(kPidFilePath);
    renderer.shutdownOpenGL();
    SDL_GL_DestroyContext(gl_ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
