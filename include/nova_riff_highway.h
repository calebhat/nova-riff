#pragma once

#include "nova_riff_audit.h"
#include "nova_riff_chart.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nova_riff {

struct ColorRGBA {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr ColorRGBA() = default;
    constexpr ColorRGBA(uint8_t rr, uint8_t gg, uint8_t bb, uint8_t aa = 255)
        : r(rr), g(gg), b(bb), a(aa) {}

    ColorRGBA withAlpha(uint8_t aa) const { return ColorRGBA{r, g, b, aa}; }

    ColorRGBA brighten(float factor) const {
        auto cl = [](float x) -> uint8_t {
            return static_cast<uint8_t>(std::clamp(x, 0.0f, 255.0f));
        };
        return ColorRGBA{cl(r * factor), cl(g * factor), cl(b * factor), a};
    }

    static ColorRGBA lerp(ColorRGBA c0, ColorRGBA c1, float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        auto mix = [t](uint8_t u0, uint8_t u1) -> uint8_t {
            return static_cast<uint8_t>(std::round(u0 + (u1 - u0) * t));
        };
        return ColorRGBA{mix(c0.r, c1.r), mix(c0.g, c1.g), mix(c0.b, c1.b), mix(c0.a, c1.a)};
    }
};

struct OmarchyTheme {
    ColorRGBA bg_deep{9, 13, 22, 255};          // #090d16
    ColorRGBA bg_panel{15, 23, 42, 235};        // #0f172a
    ColorRGBA bg_panel_elev{24, 35, 58, 240};   // #18233a
    ColorRGBA border_subtle{51, 65, 85, 190};   // #334155
    ColorRGBA fg_primary{248, 250, 252, 255};   // #f8fafc
    ColorRGBA fg_muted{148, 163, 184, 255};     // #94a3b8
    ColorRGBA accent{82, 158, 234, 255};        // #529eea
    ColorRGBA warm{224, 145, 99, 255};          // #e09163
    ColorRGBA ok{16, 185, 129, 255};            // #10b981
    ColorRGBA warn{245, 158, 11, 255};          // #f59e0b
    ColorRGBA danger{239, 68, 68, 255};         // #ef4444
    ColorRGBA cyan{6, 182, 212, 255};           // #06b6d4

    // Canonical Rocksmith 6-string / 4-string colors:
    // 0: E (Red), 1: A (Yellow), 2: D (Blue), 3: G (Orange), 4: B (Green), 5: e (Purple)
    std::array<ColorRGBA, 6> string_colors = {{
        ColorRGBA{242, 68, 78, 255},   // E - Crimson Red
        ColorRGBA{248, 204, 38, 255},  // A - Golden Yellow
        ColorRGBA{56, 156, 252, 255},  // D - Electric Blue
        ColorRGBA{251, 138, 36, 255},  // G - Vivid Orange
        ColorRGBA{38, 212, 108, 255},  // B - Emerald Green
        ColorRGBA{182, 92, 252, 255},  // e - Neon Purple
    }};

    int64_t loaded_mtime = 0;

    static OmarchyTheme loadDefaultOrUser(const std::string& override_toml_path = {});
    static bool parseColorsToml(std::string_view toml_text, OmarchyTheme& io_theme);
};

struct HitSpark {
    int string_idx = 0;
    int fret = 0;
    int grade = 3;       // 3=PERFECT, 2=GREAT, 1=OK, 0=MISS
    int timing = 0;      // 0=IN_POCKET, 1=EARLY, 2=LATE
    int offset_ms = 0;
    double spawned_sec = 0.0;
};

struct CompPassSummary {
    int pass_index = 0; // 0-based
    bool recorded = false;
    bool starred = false;
    bool trashed = false;
    bool audit_ready = false;
    float technique_score = 0.0f;
    float di_score = 0.0f;
    std::string best_amp_rig;
    std::string tech_tag;
    std::vector<RiffBarAudit> bar_audits;
};

struct HighwayHudState {
    double current_beat = 0.0;
    double live_bpm = 0.0; // > 1.0 dynamically overrides chart.bpm when SHM/DAW sync is active
    double loop_start_beat = 0.0;
    double loop_end_beat = 16.0;
    bool is_playing = false;
    bool is_looping = true;
    bool shm_tap_active = false;
    bool pipewire_active = false;
    bool bitwig_connected = false;
    std::string audio_source_label = "WAITING FOR DI";

    // Practice & Riff Repeater controls
    bool riff_repeater_on = true;
    bool practice_mode = false;
    double base_bpm = 120.0;        // Original full-speed (100%) song BPM
    int practice_speed_pct = 75;    // Remembered slower speed when toggling Practice Mode ON
    int active_speed_pct = 100;     // Live effective speed % (synced bidirectionally with Bitwig BPM)
    bool wait_for_note = false;
    bool recomp_replace_mode = true;
    bool invert_strings = false; // false = Low-E top (Rocksmith), true = Low-E bottom (Tab)
    bool tuner_focus = false;
    bool show_help_overlay = false;

    // Multi-pass comp state (clean zero-input startup defaults; showcase previews set explicitly)
    int current_pass = 1;
    double comp_score_pct = 0.0;
    std::string status_toast;
    double status_toast_until_sec = 0.0;

    // Live pitch/tuner/bend telemetry
    bool pitch_detected = false;
    int detected_midi = 0;
    std::string detected_note_name = "--";
    double detected_cents = 0.0;
    double active_bend_cents = 0.0;
    int target_bend_cents = 0;
    double input_peak_dbfs = -120.0;
    double mean_pocket_ms = 0.0;
    double in_pocket_pct = 0.0;
    double fps_estimate = 0.0;

    double wall_time_sec = 0.0;
    std::vector<HitSpark> hit_sparks;

    // Smooth zero-jump fretboard camera (continuous floating-point fret window)
    double cam_fret_start = 1.0;
    double cam_num_frets = 15.0;
    bool cam_initialized = false;

    // Live UMC404HD DI Rig Coach Telemetry (lock-free from NovaRiffShm or PipeWire fallback)
    double di_peak_hold_dbfs = -120.0;
    double di_hum_db = -120.0;
    uint32_t di_clipped_count = 0;
    bool di_dull_flag = false;
    bool di_hum_flag = false;

    // Latest Take Summary & Effective Bar Audits (local LoopComper + external set_riff_audits)
    bool has_take_summary = false;
    float latest_tech_score = 0.0f;
    float latest_di_score = 0.0f;
    std::string latest_amp_rig;
    std::string latest_tech_tag;
    std::vector<RiffBarAudit> bar_audits;

    // Pinned Punch-In Redo coaching cue (from 1-click Punch-In Redo)
    int pinned_redo_bar = -1;
    double pinned_redo_start_beat = 0.0;
    double pinned_redo_end_beat = 0.0;
    std::string pinned_redo_cue;

    // Multi-pass Loop Comper interactive overlay state
    bool show_comper_overlay = false;
    int selected_comp_pass = 0;
    int selected_comp_bar = 0;
    int comper_filter_mode = 0; // 0=All, 1=Starred, 2=Clean(KEEP), 3=Needs Redo
    int comper_sort_mode = 0;   // 0=Pass Order, 1=Highest Tech, 2=Highest DI
    std::vector<CompPassSummary> comp_passes;
    std::array<uint8_t, 32> comp_winning_pass{};

    // Styled Amp Rig profile selection (empty = Auto Fit from auditor)
    std::string selected_amp_rig_override;

    // Styled Select Dropdown & 60fps UI-Thread-Only Micro-Animation State
    enum class SelectId : int {
        None = 0,
        Instrument,
        Tuning,
        StringView,
        DropMode,
        AmpRig,
        PracticeSpeed,
        Difficulty,
        ComperFilter,
        ComperSort,
        TunerTuning,
    };

    SelectId open_select = SelectId::None;
    int hovered_select_option = -1;

    // Pointer hover & press state in canonical 1440x900 coordinates (UI thread only)
    float mouse_x = -1000.0f;
    float mouse_y = -1000.0f;
    bool mouse_down = false;

    struct UiAnimState {
        bool initialized = false;
        // Sliding top segmented mode pill (0=Highway, 1=Comper, 2=Tuner, 3=Keys)
        float mode_pill_x = 778.0f;
        float mode_pill_w = 94.0f;
        // Smooth toggle switch positions (0..1)
        float practice_switch_t = 0.0f;
        float wait_switch_t = 0.0f;
        float loop_switch_t = 1.0f;
        // Modal & dropdown smooth reveal (0..1)
        float dropdown_open_t = 0.0f;
        SelectId animating_select = SelectId::None;
        float comper_modal_t = 0.0f;
        float tuner_modal_t = 0.0f;
        float help_modal_t = 0.0f;
        // Smooth DI meter & tuner needle visual interpolation
        float smooth_di_bar_norm = 0.0f;
        float smooth_tuner_cents = 0.0f;
        float smooth_bend_cents = 0.0f;
        // General interactive hover & press glow intensity (0..1)
        float hover_glow_t = 0.0f;
        int hovered_widget_id = 0;
        int pressed_widget_id = 0;
    };
    UiAnimState ui_anim{};
};

// Offscreen RGB/RGBA Software Framebuffer + OpenGL 3.3 Core Hardware Presenter
class HighwayRenderer {
public:
    HighwayRenderer() = default;
    ~HighwayRenderer();

    // Renders a full crisp 3D Perspective Rocksmith Highway + HUD frame into an RGBA8 buffer
    // (width * height * 4 bytes). Zero GPU/X11/Wayland dependency!
    void renderToRgbaBuffer(int width,
                            int height,
                            const RiffChart& chart,
                            const HighwayHudState& state,
                            const OmarchyTheme& theme,
                            std::vector<uint8_t>& out_rgba);

    // Renders and writes a 1440x900 (or custom WxH) PNG directly via libpng
    bool renderPreviewPng(const std::string& out_png_path,
                          int width,
                          int height,
                          const RiffChart& chart,
                          const HighwayHudState& state,
                          const OmarchyTheme& theme,
                          std::string* err = nullptr);

    // OpenGL 3.3 Core fast-path for live 120-240 fps SDL3 Wayland window
    bool initOpenGL(std::string* err = nullptr);
    void shutdownOpenGL();
    void renderOpenGLFrame(int viewport_w,
                           int viewport_h,
                           const RiffChart& chart,
                           const HighwayHudState& state,
                           const OmarchyTheme& theme);

    static constexpr int kDesignWidth = 1440;
    static constexpr int kDesignHeight = 900;

    struct LetterboxRect {
        int x = 0;
        int y = 0;
        int w = kDesignWidth;
        int h = kDesignHeight;
        float scale = 1.0f;
    };

    static LetterboxRect computeLetterboxRect(int viewport_w, int viewport_h) noexcept;
    static bool mapWindowToCanonical(float wx,
                                     float wy,
                                     int win_w,
                                     int win_h,
                                     float& out_cx,
                                     float& out_cy) noexcept;

    static std::string midiToNoteName(int midi_note, bool prefer_flats = false);
    static std::string formatPipeWireSourceLabel(std::string_view raw_label);

    // Rock-solid hysteresis fretboard camera: stays locked at [1..15] for normal riffs
    // and glides smoothly only when high-fret solos exceed the visible window.
    static void updateSmoothFretCamera(const RiffChart& chart,
                                       HighwayHudState& state,
                                       double dt_sec,
                                       bool snap = false);

    // Smooth 60fps UI/OpenGL-thread-only micro-animations (ZERO audio-thread overhead)
    static void updateUiAnimations(const RiffChart& chart,
                                   HighwayHudState& state,
                                   double dt_sec,
                                   bool snap = false) noexcept;
    static bool hasActiveUiAnimations(const HighwayHudState& state) noexcept;

    // Canonical 1440x900 UI button hitbox descriptor (shared by renderer & mouse handler)
    struct UiRect {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
        constexpr bool contains(float px, float py) const noexcept {
            return px >= x && px <= (x + w) && py >= y && py <= (y + h);
        }
    };

    struct HeaderHitboxes {
        static constexpr UiRect kInstrumentSelect{146.0f, 20.0f, 164.0f, 36.0f};
        static constexpr UiRect kModeTrack{774.0f, 19.0f, 388.0f, 38.0f};
        static constexpr UiRect kModeHighway{778.0f, 23.0f, 94.0f, 30.0f};
        static constexpr UiRect kModeComper{874.0f, 23.0f, 94.0f, 30.0f};
        static constexpr UiRect kModeTuner{970.0f, 23.0f, 94.0f, 30.0f};
        static constexpr UiRect kModeKeys{1066.0f, 23.0f, 92.0f, 30.0f};
        static constexpr UiRect kPlayPauseBtn{1174.0f, 20.0f, 98.0f, 36.0f};
        static constexpr UiRect kLoopBtn{1280.0f, 20.0f, 80.0f, 36.0f};
        static constexpr UiRect kCloseBtn{1370.0f, 20.0f, 40.0f, 36.0f};
        static constexpr UiRect kDropCompBtn{1146.0f, 82.0f, 260.0f, 48.0f};
    };

    struct SelectHitboxes {
        static constexpr UiRect kInstrument{146.0f, 20.0f, 164.0f, 36.0f};
        static constexpr UiRect kTuning{34.0f, 688.0f, 220.0f, 30.0f};
        static constexpr UiRect kStringView{34.0f, 740.0f, 220.0f, 30.0f};
        static constexpr UiRect kDropMode{34.0f, 792.0f, 220.0f, 30.0f};
        static constexpr UiRect kAmpRig{1184.0f, 274.0f, 224.0f, 28.0f};
        static constexpr UiRect kPracticeSpeed{1184.0f, 722.0f, 224.0f, 32.0f};
        static constexpr UiRect kDifficulty{1184.0f, 762.0f, 224.0f, 32.0f};
        static constexpr UiRect kComperFilter{644.0f, 164.0f, 186.0f, 32.0f};
        static constexpr UiRect kComperSort{840.0f, 164.0f, 184.0f, 32.0f};
        static constexpr UiRect kTunerTuning{744.0f, 164.0f, 280.0f, 32.0f};
    };

    struct PracticeHitboxes {
        static constexpr UiRect kToggleBtn{1354.0f, 690.0f, 54.0f, 24.0f};
        static constexpr UiRect kSpeedSelect = SelectHitboxes::kPracticeSpeed;
        static constexpr UiRect kDiffSelect = SelectHitboxes::kDifficulty;
        static constexpr UiRect kWaitBtn{1184.0f, 804.0f, 224.0f, 28.0f};
        static constexpr UiRect kHelpPill = HeaderHitboxes::kModeKeys;
        static constexpr UiRect kTunerExpandBtn{194.0f, 164.0f, 62.0f, 22.0f};
    };

    struct CoachHitboxes {
        static constexpr UiRect kDiRigPill{1172.0f, 156.0f, 248.0f, 156.0f};
        static constexpr UiRect kDiResetBtn{1360.0f, 162.0f, 50.0f, 20.0f};
        static constexpr UiRect kDiMeterBar{1184.0f, 190.0f, 224.0f, 24.0f};
        static constexpr UiRect kComperToggleBtn{1184.0f, 588.0f, 224.0f, 32.0f};
        static constexpr UiRect kQuickPunchInBtn{1184.0f, 628.0f, 224.0f, 32.0f};
        static constexpr UiRect kComperCloseBtn{1036.0f, 164.0f, 104.0f, 32.0f};
        static constexpr UiRect kComperPunchInBtn{892.0f, 754.0f, 248.0f, 44.0f};
        static constexpr UiRect kModalCloseBtn{1036.0f, 164.0f, 104.0f, 32.0f};
    };

    struct SelectOption {
        std::string label;
        std::string value;
        int int_val = 0;
        bool selected = false;
    };

    struct TuningPreset {
        std::string id;
        std::string label;
        std::string short_label;
        std::vector<int> midi_notes; // low-to-high (size 6 for guitar, 4 for bass)
    };

    static std::vector<TuningPreset> tuningPresetsForInstrument(bool is_bass);
    static std::string tuningShortLabel(const RiffChart& chart);
    static bool applyTuningPreset(RiffChart& chart, std::string_view preset_id);
    static std::string activeAmpRigSlug(const HighwayHudState& state, bool is_bass);
    static UiRect selectTriggerRect(HighwayHudState::SelectId id) noexcept;
    static std::vector<SelectOption> selectOptions(HighwayHudState::SelectId id,
                                                   const RiffChart& chart,
                                                   const HighwayHudState& state);
    static UiRect selectMenuRect(HighwayHudState::SelectId id,
                                 size_t option_count,
                                 bool* out_opens_upward = nullptr) noexcept;
    static UiRect selectOptionRect(HighwayHudState::SelectId id,
                                   size_t option_count,
                                   size_t option_idx) noexcept;

    static UiRect zoneBBarTileRect(int tile_idx, int num_loop_bars) noexcept;
    static UiRect comperStarBtnRect(int row_idx) noexcept;
    static UiRect comperTrashBtnRect(int row_idx) noexcept;
    static UiRect comperCellRect(int row_idx, int bar_idx, int num_bars) noexcept;
    static std::string friendlyAmpRigName(std::string_view rig_slug);

    // Studio-grade smoothed tuner & pitch averaging filter (keeps DSP sub-12ms while
    // making the live tuner readout, needle, and bend meter calm and readable).
    struct TunerSmoother {
        static constexpr size_t kMedWindow = 7;
        std::array<double, kMedWindow> ring{};
        size_t ring_count = 0;
        size_t ring_idx = 0;

        bool has_lock = false;
        double smooth_midi = 40.0;
        int displayed_midi = 40;
        int pending_midi = -1;
        double pending_sec = 0.0;
        double last_pitched_sec = -10.0;
        double smooth_bend_cents = 0.0;
        double smooth_peak_dbfs = -120.0;

        void reset() noexcept {
            ring_count = 0;
            ring_idx = 0;
            has_lock = false;
            pending_midi = -1;
            pending_sec = 0.0;
            last_pitched_sec = -10.0;
            smooth_bend_cents = 0.0;
        }

        // Feed raw instantaneous DSP detection + frame dt -> writes averaged values to HUD
        void update(bool pitched,
                    int raw_midi,
                    double raw_cents,
                    double raw_bend_cents,
                    double raw_peak_dbfs,
                    double dt_sec,
                    double now_sec,
                    HighwayHudState& hud) {
            const double dt = std::clamp(dt_sec, 0.001, 0.1);

            // Smooth peak meter: instant attack, 200ms smooth release
            if (raw_peak_dbfs > smooth_peak_dbfs) {
                smooth_peak_dbfs = raw_peak_dbfs;
            } else {
                const double a_pk = 1.0 - std::exp(-dt / 0.20);
                smooth_peak_dbfs += (raw_peak_dbfs - smooth_peak_dbfs) * a_pk;
            }
            hud.input_peak_dbfs = smooth_peak_dbfs;

            if (pitched && raw_midi > 0) {
                const double cont_midi = static_cast<double>(raw_midi) + std::clamp(raw_cents, -50.0, 50.0) / 100.0;
                ring[ring_idx] = cont_midi;
                ring_idx = (ring_idx + 1) % kMedWindow;
                if (ring_count < kMedWindow) ++ring_count;

                // 7-sample trimmed mean (drop min & max outliers, average middle samples):
                // kills single-frame octave/harmonic spikes AND genuinely averages jitter!
                double sorted[kMedWindow];
                const size_t cnt = std::min(ring_count, kMedWindow);
                for (size_t i = 0; i < cnt; ++i) sorted[i] = ring[i];
                for (size_t i = 1; i < cnt; ++i) {
                    double key = sorted[i];
                    size_t j = i;
                    while (j > 0 && sorted[j - 1] > key) {
                        sorted[j] = sorted[j - 1];
                        --j;
                    }
                    sorted[j] = key;
                }
                double avg_midi = sorted[cnt / 2];
                if (cnt >= 5) {
                    double sum = 0.0;
                    for (size_t i = 1; i + 1 < cnt; ++i) sum += sorted[i];
                    avg_midi = sum / static_cast<double>(cnt - 2);
                } else if (cnt >= 3) {
                    avg_midi = sorted[cnt / 2];
                }

                const double jump = std::fabs(avg_midi - smooth_midi);
                if (!has_lock) {
                    smooth_midi = avg_midi;
                    displayed_midi = static_cast<int>(std::llround(avg_midi));
                    has_lock = true;
                    pending_midi = -1;
                    pending_sec = 0.0;
                } else if (jump >= 1.5) {
                    // Deliberate new fret/string jump: settle cleanly with ~75ms smoothing
                    const double a_jump = 1.0 - std::exp(-dt / 0.075);
                    smooth_midi += (avg_midi - smooth_midi) * a_jump;
                } else {
                    // Fine tuning stability: ~220ms EMA averages vibrato/jitter into a rock-steady needle
                    const double a_fine = 1.0 - std::exp(-dt / 0.22);
                    smooth_midi += (avg_midi - smooth_midi) * a_fine;
                }

                // Note-name hysteresis + dwell prevents rapid flickering at +/-50c boundaries
                const int cand_midi = static_cast<int>(std::llround(smooth_midi));
                const double dist_from_disp = std::fabs(smooth_midi - static_cast<double>(displayed_midi));
                if (cand_midi != displayed_midi) {
                    const double required_dwell = (std::abs(cand_midi - displayed_midi) >= 2) ? 0.065 : 0.12;
                    if (dist_from_disp >= 0.58 || std::abs(cand_midi - displayed_midi) >= 2) {
                        if (pending_midi == cand_midi) {
                            pending_sec += dt;
                        } else {
                            pending_midi = cand_midi;
                            pending_sec = dt;
                        }
                        if (pending_sec >= required_dwell) {
                            displayed_midi = cand_midi;
                            pending_midi = -1;
                            pending_sec = 0.0;
                        }
                    }
                } else {
                    pending_midi = -1;
                    pending_sec = 0.0;
                }

                last_pitched_sec = now_sec;
                const double a_bend = 1.0 - std::exp(-dt / 0.085);
                smooth_bend_cents += (std::max(0.0, raw_bend_cents) - smooth_bend_cents) * a_bend;

                hud.pitch_detected = true;
                hud.detected_midi = displayed_midi;
                hud.detected_note_name = HighwayRenderer::midiToNoteName(displayed_midi);
                hud.detected_cents = std::clamp((smooth_midi - static_cast<double>(displayed_midi)) * 100.0, -50.0, 50.0);
                hud.active_bend_cents = smooth_bend_cents;
            } else {
                // Smoothly decay bend and hold note briefly before releasing to NO INPUT
                const double a_rel = 1.0 - std::exp(-dt / 0.14);
                smooth_bend_cents *= (1.0 - a_rel);
                hud.active_bend_cents = (smooth_bend_cents < 1.0) ? 0.0 : smooth_bend_cents;
                if (has_lock && (now_sec - last_pitched_sec) > 0.65) {
                    has_lock = false;
                    ring_count = 0;
                    ring_idx = 0;
                    pending_midi = -1;
                    pending_sec = 0.0;
                    hud.pitch_detected = false;
                    hud.detected_cents = 0.0;
                }
            }
        }
    };

private:
    bool gl_initialized_ = false;
    unsigned int gl_program_ = 0;
    unsigned int gl_vao_ = 0;
    unsigned int gl_vbo_ = 0;
    unsigned int gl_tex_ = 0;
    int gl_tex_w_ = 0;
    int gl_tex_h_ = 0;
    int gl_u_tex_size_ = -1;
    int gl_u_use_sharp_ = -1;
    std::vector<uint8_t> frame_rgba_;

    // Cached 1440x900 static studio backdrop (saves ~1.9M per-pixel ops every frame!)
    std::vector<uint8_t> bg_cache_rgba_;
    int64_t bg_cache_theme_mtime_ = -1;
    uint32_t bg_cache_theme_sig_ = 0;
};

// ============================================================================
// Bitwig Native Agent (:61172) + Agent Bridge UDP (:50701) + NOVASynthFX IPC
// ============================================================================
class BitwigRpcClient {
public:
    explicit BitwigRpcClient(std::string host = "127.0.0.1", int port = 61172);

    void setEndpoint(std::string host, int port);
    void setUdpEndpoint(std::string host, int port, std::string token_override = {});

    // Read-only transport query
    struct TransportStatus {
        bool ok = false;
        std::string project_name;
        bool playing = false;
        double tempo = 120.0;
        double position = 0.0;
        bool loop_enabled = false;
        double loop_start = 0.0;
        double loop_length = 16.0;
    };

    TransportStatus getTransport(int timeout_ms = 250) const;

    // Benchmark-guarded write methods (refuse live non-_NOVA_SWARM_VERIFY mutations when NOVA_BENCHMARK_RUN=1)
    bool setPlaying(bool playing, std::string* err = nullptr) const;
    // Queries live Bitwig transport and toggles Play/Pause:
    //   1. Primary: Bitwig native agent NDJSON TCP (127.0.0.1:61172, transport.get -> transport.set)
    //   2. Fallback: Agent Bridge UDP (127.0.0.1:50701, status -> transport playback play/stop)
    // Returns true iff Bitwig was toggled (writing new playing state to out_new_playing).
    bool togglePlaying(bool* out_new_playing = nullptr, int timeout_ms = 250, std::string* err = nullptr) const;
    bool setLoopAndPosition(double start_beat, double length_beats, bool move_playhead = true, std::string* err = nullptr) const;
    bool setTempo(double bpm, std::string* err = nullptr) const;

    // VST3 .bwproject AF_UNIX persistence:
    // Sends {"cmd": "set_riff_chart", "chart": <RiffChart JSON>} to NOVASynthFX ipc_sock_path
    static bool pushChartToVstSocket(const std::string& ipc_sock_path,
                                     const RiffChart& chart,
                                     std::string* err = nullptr);

    static bool pullChartFromVstSocket(const std::string& ipc_sock_path,
                                       RiffChart& out_chart,
                                       uint64_t* out_seq = nullptr,
                                       std::string* err = nullptr);

    // Triggers bin/nova-riff drop-comp or riff-repeater
    static bool triggerCliDropComp(const std::string& wav_path,
                                   const std::string& track_name,
                                   double start_beat,
                                   double end_beat,
                                   bool replace_loop,
                                   std::string* out_json = nullptr,
                                   std::string* err = nullptr);

private:
    std::string host_;
    int port_ = 61172;
    std::string udp_host_ = "127.0.0.1";
    int udp_port_ = 50701;
    std::string udp_token_override_;

    bool sendRpc(const std::string& method,
                 const JsonValue& params,
                 JsonValue& out_reply,
                 int timeout_ms,
                 std::string* err) const;
    bool tryUdpTogglePlaying(bool* out_new_playing, int timeout_ms, std::string* err) const;
    bool checkMutationAllowed(std::string* err) const;
};

// Pure host-transport synchronization state machine (shared by live UI loop & unit tests):
// Guarantees that whenever Bitwig stops (host_playing: true -> false) OR the SHM tap goes
// stale/suspended while playing (shm_fresh: true -> false), local playback stops IMMEDIATELY.
struct HostTransportSyncState {
    bool prev_shm_fresh = false;
    bool prev_host_playing = false;
};

struct HostTransportSyncResult {
    bool stop_triggered = false;
    bool host_connected = false;
    bool is_playing = false;
};

HostTransportSyncResult syncHostTransportToHud(HostTransportSyncState& state,
                                               bool shm_fresh,
                                               bool snap_playing,
                                               bool current_hud_playing) noexcept;

// Pure Spacebar / Play-Pause transport pass-through helper:
// Attempts Bitwig Play/Pause toggle (TCP :61172 primary, UDP :50701 fallback) first;
// when standalone/offline (bridge unreachable), cleanly toggles local playback state.
struct SpacebarToggleOutcome {
    bool toggled_bitwig = false;
    bool new_playing = false;
};

SpacebarToggleOutcome handleSpacebarPlayPause(const BitwigRpcClient& rpc,
                                              bool current_playing,
                                              int timeout_ms = 250,
                                              std::string* err = nullptr);

// ============================================================================
// PipeWire Standalone Mono Audio Capture (UMC404HD AUX2 Guitar / AUX1 Bass)
// ============================================================================
class PipeWireCapture {
public:
    PipeWireCapture();
    ~PipeWireCapture();

    bool start(const std::string& instrument, uint32_t sample_rate = 48000, std::string* err = nullptr);
    void stop();

    bool isActive() const;
    std::string targetPortName() const;
    size_t drainSamples(float* dst, size_t max_frames);
    float lastPeakLinear() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace nova_riff
