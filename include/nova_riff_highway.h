#pragma once

#include "nova_riff_chart.h"

#include <array>
#include <cstdint>
#include <string>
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

struct HighwayHudState {
    double current_beat = 32.0;
    double live_bpm = 0.0; // > 1.0 dynamically overrides chart.bpm when SHM/DAW sync is active
    double loop_start_beat = 32.0;
    double loop_end_beat = 48.0;
    bool is_playing = true;
    bool is_looping = true;
    bool shm_tap_active = true;
    bool pipewire_active = false;
    bool bitwig_connected = true;
    std::string audio_source_label = "SHM TAP: Live Guitar";

    // Practice & Riff Repeater controls
    bool riff_repeater_on = true;
    bool wait_for_note = false;
    bool recomp_replace_mode = true;
    bool invert_strings = false; // false = Low-E top (Rocksmith), true = Low-E bottom (Tab)
    bool tuner_focus = false;
    bool show_help_overlay = false;

    // Multi-pass comp state
    int current_pass = 3;
    double comp_score_pct = 95.7;
    std::string status_toast;
    double status_toast_until_sec = 0.0;

    // Live pitch/tuner/bend telemetry
    bool pitch_detected = true;
    int detected_midi = 41; // F2 (guitar) or F1/F2
    std::string detected_note_name = "F2";
    double detected_cents = 2.0;
    double active_bend_cents = 0.0;
    int target_bend_cents = 0;
    double input_peak_dbfs = -11.4;
    double mean_pocket_ms = -2.1;
    double in_pocket_pct = 94.0;
    double fps_estimate = 144.0;

    double wall_time_sec = 1.0;
    std::vector<HitSpark> hit_sparks;

    // Smooth zero-jump fretboard camera (continuous floating-point fret window)
    double cam_fret_start = 1.0;
    double cam_num_frets = 15.0;
    bool cam_initialized = false;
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

    static std::string midiToNoteName(int midi_note);

    // Rock-solid hysteresis fretboard camera: stays locked at [1..15] for normal riffs
    // and glides smoothly only when high-fret solos exceed the visible window.
    static void updateSmoothFretCamera(const RiffChart& chart,
                                       HighwayHudState& state,
                                       double dt_sec,
                                       bool snap = false);

private:
    bool gl_initialized_ = false;
    unsigned int gl_program_ = 0;
    unsigned int gl_vao_ = 0;
    unsigned int gl_vbo_ = 0;
    unsigned int gl_tex_ = 0;
    int gl_tex_w_ = 0;
    int gl_tex_h_ = 0;
    std::vector<uint8_t> frame_rgba_;
};

// ============================================================================
// Bitwig Native Agent (:61172) + NOVASynthFX AF_UNIX IPC Save-Back Client
// ============================================================================
class BitwigRpcClient {
public:
    explicit BitwigRpcClient(std::string host = "127.0.0.1", int port = 61172);

    void setEndpoint(std::string host, int port);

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

    bool sendRpc(const std::string& method,
                 const JsonValue& params,
                 JsonValue& out_reply,
                 int timeout_ms,
                 std::string* err) const;
    bool checkMutationAllowed(std::string* err) const;
};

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
