#include "nova_riff_audit.h"
#include "nova_riff_chart.h"
#include "nova_riff_comper.h"
#include "nova_riff_dsp.h"
#include "nova_riff_gp.h"
#include "nova_riff_highway.h"
#include "nova_riff_shm.h"
#include "nova_riff_stretcher.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <zip.h>

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace nova_riff;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        std::abort();
    }
}

// ============================================================================
// 1. Synthetic .gp (ZIP + Content/score.gpif XML) Fixture Test
// ============================================================================
void testGpZipAndGpifImport() {
    const std::string kSampleGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score>
    <Title>Neon Skyline</Title>
    <Artist>NOVA Studio</Artist>
  </Score>
  <MasterTrack>
    <Tracks>0 1</Tracks>
    <Automations>
      <Automation>
        <Type>Tempo</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value>138 2</Value>
      </Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name>Lead Electric Guitar</Name>
      <Properties>
        <Property name="Tuning">
          <Pitches>38 45 50 55 59 64</Pitches>
        </Property>
        <Property name="DiagramCollection">
          <Items>
            <Item id="0" name="D5"/>
          </Items>
        </Property>
      </Properties>
    </Track>
    <Track id="1">
      <Name>Finger Bass</Name>
      <Properties>
        <Property name="Tuning">
          <Pitches>26 33 38 43</Pitches>
        </Property>
      </Properties>
    </Track>
  </Tracks>
  <MasterBars>
    <MasterBar>
      <Key><AccidentalCount>-1</AccidentalCount><Mode>Minor</Mode></Key>
      <Time>4/4</Time>
      <Section><Text>Chorus Drop</Text></Section>
      <Bars>0 2</Bars>
    </MasterBar>
    <MasterBar>
      <Time>4/4</Time>
      <Bars>1 3</Bars>
    </MasterBar>
  </MasterBars>
  <Bars>
    <Bar id="0"><Voices>0</Voices></Bar>
    <Bar id="1"><Voices>1</Voices></Bar>
    <Bar id="2"><Voices>2</Voices></Bar>
    <Bar id="3"><Voices>3</Voices></Bar>
  </Bars>
  <Voices>
    <Voice id="0"><Beats>0 1 2</Beats></Voice>
    <Voice id="1"><Beats>3 4</Beats></Voice>
    <Voice id="2"><Beats>5</Beats></Voice>
    <Voice id="3"><Beats>5</Beats></Voice>
  </Voices>
  <Rhythms>
    <Rhythm id="0"><NoteValue>Half</NoteValue></Rhythm>
    <Rhythm id="1"><NoteValue>Quarter</NoteValue></Rhythm>
    <Rhythm id="2"><NoteValue>Whole</NoteValue></Rhythm>
  </Rhythms>
  <Beats>
    <Beat id="0"><Rhythm ref="0"/><Chord>0</Chord><Notes>0 1 2</Notes></Beat>
    <Beat id="1"><Rhythm ref="1"/><PalmMuted/><Notes>3</Notes></Beat>
    <Beat id="2"><Rhythm ref="1"/><Notes>4</Notes></Beat>
    <Beat id="3"><Rhythm ref="0"/><Notes>5</Notes></Beat>
    <Beat id="4"><Rhythm ref="0"/><Notes>6</Notes></Beat>
    <Beat id="5"><Rhythm ref="2"/><Notes>7</Notes></Beat>
  </Beats>
  <Notes>
    <Note id="0"><Properties><Property name="String"><String>0</String></Property><Property name="Fret"><Fret>0</Fret></Property></Properties></Note>
    <Note id="1"><Properties><Property name="String"><String>1</String></Property><Property name="Fret"><Fret>0</Fret></Property></Properties></Note>
    <Note id="2"><Properties><Property name="String"><String>2</String></Property><Property name="Fret"><Fret>0</Fret></Property></Properties></Note>
    <Note id="3"><Properties><Property name="String"><String>0</String></Property><Property name="Fret"><Fret>3</Fret></Property><Property name="Slide"><Flags>1</Flags></Property></Properties></Note>
    <Note id="4"><Properties><Property name="String"><String>0</String></Property><Property name="Fret"><Fret>5</Fret></Property></Properties></Note>
    <Note id="5"><HammerOn/><Properties><Property name="String"><String>3</String></Property><Property name="Fret"><Fret>5</Fret></Property></Properties></Note>
    <Note id="6"><Properties><Property name="String"><String>3</String></Property><Property name="Fret"><Fret>7</Fret></Property><Property name="Bended"><Enable/></Property><Property name="BendDestinationValue"><Float>100</Float></Property></Properties></Note>
    <Note id="7"><Properties><Property name="String"><String>0</String></Property><Property name="Fret"><Fret>0</Fret></Property></Properties></Note>
  </Notes>
</GPIF>)";

    std::string zip_path = "/tmp/nova-riff-test-" + std::to_string(getpid()) + ".gp";
    unlink(zip_path.c_str());

    int zerr = 0;
    zip_t* za = zip_open(zip_path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zerr);
    check(za != nullptr, "zip_open create .gp test archive");
    zip_source_t* zsrc = zip_source_buffer(za, kSampleGpif.data(), kSampleGpif.size(), 0);
    check(zsrc != nullptr, "zip_source_buffer score.gpif");
    check(zip_file_add(za, "Content/score.gpif", zsrc, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) >= 0,
          "zip_file_add Content/score.gpif");
    check(zip_close(za) == 0, "zip_close .gp archive");

    // Import Drop-D Guitar Track 0
    RiffChart gtr;
    std::string err;
    check(GuitarProImporter::importFile(zip_path, gtr, GpImportOptions{"guitar", -1, 5}, &err),
          ("GuitarProImporter::importFile .gp guitar: " + err).c_str());
    check(gtr.schema == "nova.riff.chart.v1", "schema == nova.riff.chart.v1");
    check(gtr.instrument == "guitar" && gtr.strings == 6, "6-string guitar detected");
    check(gtr.tuning.size() == 6 && gtr.tuning[0] == 38 && gtr.tuning[5] == 64, "Drop-D guitar tuning [38..64]");
    check(std::fabs(gtr.bpm - 138.0) < 1e-6, "BPM 138 parsed from GPIF Automation");
    check(gtr.key == "Dm", "Key Dm parsed from AccidentalCount=-1 Minor");
    check(!gtr.sections.empty() && gtr.sections[0].name == "Chorus Drop", "Section Chorus Drop parsed");
    check(gtr.events.size() == 5, "5 guitar events extracted");
    check(gtr.events[0].is_chord && gtr.events[0].chord_name == "D5", "Event 0 D5 chord");
    check(gtr.events[1].tech == "slide" && gtr.events[1].slide_to_fret == 5, "Slide 3->5 resolved");
    check(gtr.events[4].tech == "bend" && gtr.events[4].bend_cents == 200, "+200ct bend parsed");

    // Import Drop-D Bass Track 1 (normalized to Contract 3 [38, 45, 50, 55])
    RiffChart bass;
    check(GuitarProImporter::importFile(zip_path, bass, GpImportOptions{"bass", -1, 5}, &err),
          ("GuitarProImporter::importFile .gp bass: " + err).c_str());
    check(bass.instrument == "bass" && bass.strings == 4, "4-string bass track selected");
    check(bass.tuning == std::vector<int>({38, 45, 50, 55}), "Drop-D bass tuning normalized to [38,45,50,55]");
    check(bass.events.size() == 2, "2 whole-note bass events parsed");

    unlink(zip_path.c_str());
    std::printf("[PASS] 1. Guitar Pro .gp ZIP + GPIF XML importer (Guitar + Bass Drop-D)\n");
}

// ============================================================================
// 2. Synthetic Binary .gp5 (v5.10) Fixture Test
// ============================================================================
struct BinWriter {
    std::vector<uint8_t> buf;

    void u8(uint8_t v) { buf.push_back(v); }
    void i8(int8_t v) { buf.push_back(static_cast<uint8_t>(v)); }
    void u16(uint16_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    }
    void i16(int16_t v) { u16(static_cast<uint16_t>(v)); }
    void i32(int32_t v) {
        uint32_t u = static_cast<uint32_t>(v);
        buf.push_back(static_cast<uint8_t>(u & 0xFFu));
        buf.push_back(static_cast<uint8_t>((u >> 8) & 0xFFu));
        buf.push_back(static_cast<uint8_t>((u >> 16) & 0xFFu));
        buf.push_back(static_cast<uint8_t>((u >> 24) & 0xFFu));
    }
    void zeros(size_t n) { buf.insert(buf.end(), n, 0u); }

    void fixedByteStr(std::string_view s, size_t fixed_len) {
        uint8_t slen = static_cast<uint8_t>(std::min(s.size(), fixed_len));
        u8(slen);
        for (size_t i = 0; i < fixed_len; ++i) {
            u8(i < s.size() ? static_cast<uint8_t>(s[i]) : 0u);
        }
    }

    void intByteStr(std::string_view s) {
        i32(static_cast<int32_t>(s.size() + 1));
        u8(static_cast<uint8_t>(s.size()));
        for (char c : s) u8(static_cast<uint8_t>(c));
    }

    void intStr(std::string_view s) {
        i32(static_cast<int32_t>(s.size()));
        for (char c : s) u8(static_cast<uint8_t>(c));
    }
};

void testGp5BinaryImport() {
    BinWriter w;
    w.fixedByteStr("FICHIER GUITAR PRO v5.10", 30);
    w.intByteStr("Binary Riff"); // title
    w.intByteStr("");            // subtitle
    w.intByteStr("NOVA");        // artist
    w.intByteStr("");            // album
    w.intByteStr("");            // words
    w.intByteStr("");            // music
    w.intByteStr("");            // copyright
    w.intByteStr("");            // tab
    w.intByteStr("");            // instructions
    w.i32(0);                    // notices

    // Lyrics (GP4+)
    w.i32(0);
    for (int i = 0; i < 5; ++i) {
        w.i32(0);
        w.intStr("");
    }

    // GP5.10 RSE Master Effect (4 + 4 + 11)
    w.zeros(19);

    // Page setup (7*4 + 2 + 10 template strings + tempoName)
    w.zeros(30);
    for (int i = 0; i < 10; ++i) w.intByteStr("");
    w.intByteStr("Fast");

    w.i32(142); // initial tempo = 142 BPM
    w.u8(0);    // hideTempo
    w.i8(1);    // key = G (1 sharp)
    w.i32(0);   // octave

    w.zeros(64 * 12);      // 64 MIDI channels
    w.zeros(19 * 2 + 4);   // musical directions + master reverb

    w.i32(1); // 1 measure
    w.i32(1); // 1 track

    // MeasureHeader 0: numerator=4, denominator=4, marker="Intro Riff"
    w.u8(0x01 | 0x02 | 0x20);
    w.i8(4);
    w.i8(4);
    w.intByteStr("Intro Riff");
    w.zeros(4); // marker color
    w.zeros(4); // beamEighthNotes (because flags & 0x03)
    w.u8(0);    // no alt ending placeholder
    w.u8(0);    // tripletFeel

    // Track 0 (6-string standard EADGBE; GP stores high-to-low: 64, 59, 55, 50, 45, 40)
    w.u8(0); // GP5 pre-track0 byte
    w.u8(0); // track flags1
    w.fixedByteStr("Rhythm Guitar", 40);
    w.i32(6);
    const int32_t gp_tun[7] = {64, 59, 55, 50, 45, 40, 0};
    for (int i = 0; i < 7; ++i) w.i32(gp_tun[i]);
    w.i32(1);  // port
    w.i32(1);  // channel
    w.i32(2);  // effect channel
    w.i32(24); // frets
    w.i32(0);  // capo
    w.zeros(4);
    // GP5.10 track tail
    w.u16(0);
    w.u8(0);
    w.u8(0);
    w.u8(0);
    w.zeros(12 + 12 + 12);
    w.i32(0);
    w.zeros(4);
    w.intByteStr("");
    w.intByteStr("");
    w.u8(0); // GP5.10 post-tracks byte

    // Measure 0, Track 0, Voice 0: 2 beats
    w.i32(2);

    // Beat 0: Quarter power chord G5 on strings low-E (bit 1 -> gp_top_idx 5 -> nova_str 0, fret 3)
    // and A (bit 2 -> gp_top_idx 4 -> nova_str 1, fret 5)
    w.u8(0x00); // beat flags
    w.i8(0);    // quarter note (1.0 beat)
    w.u8((1u << 2) | (1u << 1));
    // Note on A string (bit 2, read first from bit 6->0): fret 5
    w.u8(0x20);
    w.u8(1); // normal
    w.i8(5); // fret 5
    w.u8(0); // GP5 nflags2
    // Note on low-E string (bit 1): fret 3
    w.u8(0x20);
    w.u8(1);
    w.i8(3);
    w.u8(0);

    // Beat 1: Palm-muted quarter chug on low-E fret 3
    w.u8(0x00);
    w.i8(0);
    w.u8(1u << 1);
    w.u8(0x20 | 0x08); // normal + note effects
    w.u8(1);
    w.i8(3);
    w.u8(0);    // GP5 nflags2
    w.u8(0x00); // fx1
    w.u8(0x02); // fx2: palm mute

    // Voice 1: 0 beats + lineBreak
    w.i32(0);
    w.u8(0);

    RiffChart chart;
    std::string err;
    check(GuitarProImporter::importMemory(w.buf.data(), w.buf.size(), chart, {}, &err),
          ("GuitarProImporter::importMemory .gp5: " + err).c_str());
    check(chart.title == "NOVA — Binary Riff", "GP5 artist + title parsed");
    check(std::fabs(chart.bpm - 142.0) < 1e-6, "GP5 142 BPM parsed");
    check(chart.key == "G", "GP5 Key G parsed");
    check(chart.tuning == std::vector<int>({40, 45, 50, 55, 59, 64}), "GP5 reversed EADGBE tuning");
    check(!chart.sections.empty() && chart.sections[0].name == "Intro Riff", "GP5 section marker parsed");
    check(chart.events.size() == 2, "GP5 2 events parsed");
    check(chart.events[0].is_chord && chart.events[0].frets[0] == 3 && chart.events[0].frets[1] == 5,
          "GP5 G5 power chord frets [3,5,-1,-1,-1,-1]");
    check(chart.events[0].chord_name == "G5", "GP5 inferred chord name G5");
    check(chart.events[1].tech == "palm_mute" && chart.events[1].frets[0] == 3,
          "GP5 palm-mute effect parsed");

    // Round-trip JSON + Dynamic Difficulty 1..5 non-destructive recompile check
    std::string json_str = chart.toJsonString(true);
    RiffChart rt;
    check(RiffChart::parseFromJson(json_str, rt, &err), "nova.riff.chart.v1 JSON round-trip");
    check(rt.events.size() == 2 && rt.events[0].chord_name == "G5", "JSON round-trip preserved events");

    BrainBridge::applyDynamicDifficulty(rt, 1);
    check(rt.difficulty == 1 && rt.events.size() == 1 && !rt.events[0].is_chord,
          "Difficulty 1 simplified to downbeat single root");
    BrainBridge::applyDynamicDifficulty(rt, 5);
    check(rt.difficulty == 5 && rt.events.size() == 2 && rt.events[0].is_chord,
          "Difficulty 5 restored full chord voicings non-destructively");

    std::printf("[PASS] 2. Guitar Pro .gp5 binary importer + JSON round-trip + Dynamic Difficulty 1..5\n");
}

// ============================================================================
// 3. Offscreen 1440x900 PNG Preview Renderer + Omarchy Theme Parser Test
// ============================================================================
void testThemeAndOffscreenPngRenderer() {
    OmarchyTheme theme;
    const char* sample_toml = R"(
accent = "#529eea"
cursor = "#e09163"
foreground = "#f8fafc"
background = "#090d16"
color0 = "#0f172a"
color1 = "#ef4444"
color2 = "#10b981"
color3 = "#f59e0b"
color6 = "#06b6d4"
)";
    check(OmarchyTheme::parseColorsToml(sample_toml, theme), "parseColorsToml succeeded");
    check(theme.accent.r == 0x52 && theme.accent.g == 0x9e && theme.accent.b == 0xea, "accent #529eea parsed");
    check(theme.warm.r == 0xe0 && theme.warm.g == 0x91 && theme.warm.b == 0x63, "cursor #e09163 parsed");

    HighwayRenderer renderer;
    RiffChart gtr = makeShowcaseGuitarChart();
    HighwayHudState st;
    st.current_beat = gtr.start_beat;
    st.live_bpm = 172.5; // Test dynamic live BPM display
    st.loop_start_beat = gtr.start_beat;
    st.loop_end_beat = gtr.end_beat;
    st.hit_sparks.push_back(HitSpark{0, 1, 3, 0, -4, 0.85});
    st.wall_time_sec = 1.0;

    std::string png_path = "/tmp/nova-riff-ui-test-" + std::to_string(getpid()) + ".png";
    unlink(png_path.c_str());

    std::string err;
    check(renderer.renderPreviewPng(png_path, 1440, 900, gtr, st, theme, &err),
          ("renderPreviewPng 1440x900: " + err).c_str());

    std::ifstream pf(png_path, std::ios::binary);
    check(pf.good(), "output PNG exists");
    uint8_t header[24] = {};
    pf.read(reinterpret_cast<char*>(header), sizeof(header));
    check(pf.gcount() == 24, "read 24-byte PNG header + IHDR");
    const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    check(std::memcmp(header, kSig, 8) == 0, "valid PNG magic signature");
    uint32_t w = (static_cast<uint32_t>(header[16]) << 24) |
                 (static_cast<uint32_t>(header[17]) << 16) |
                 (static_cast<uint32_t>(header[18]) << 8) |
                 static_cast<uint32_t>(header[19]);
    uint32_t h = (static_cast<uint32_t>(header[20]) << 24) |
                 (static_cast<uint32_t>(header[21]) << 16) |
                 (static_cast<uint32_t>(header[22]) << 8) |
                 static_cast<uint32_t>(header[23]);
    check(w == 1440 && h == 900, "PNG IHDR dimensions == 1440x900");
    pf.close();
    unlink(png_path.c_str());

    // Zero-jump fretboard camera guarantee: frets 1..15 stay 100% locked with 0.000 drift
    RiffChart jump_chart = makeShowcaseGuitarChart();
    jump_chart.events.clear();
    jump_chart.hand_boxes = {{0.0, 8.0, 1, 4}, {8.0, 16.0, 10, 4}, {16.0, 24.0, 1, 4}};
    const int test_frets[] = {1, 4, 8, 12, 13, 15, 8, 3, 1};
    for (int i = 0; i < 9; ++i) {
        RiffEvent ev;
        ev.id = i;
        ev.beat = static_cast<double>(i * 2);
        ev.dur = 1.0;
        ev.frets = {test_frets[i], -1, -1, -1, -1, -1};
        ev.fingers = {1, 0, 0, 0, 0, 0};
        jump_chart.events.push_back(ev);
    }
    HighwayHudState cam_st;
    cam_st.current_beat = 0.0;
    HighwayRenderer::updateSmoothFretCamera(jump_chart, cam_st, 0.0, true);
    check(std::fabs(cam_st.cam_fret_start - 1.0) < 1e-6 && std::fabs(cam_st.cam_num_frets - 15.0) < 1e-6,
          "Camera initializes locked to [1..15]");
    for (double b = 0.0; b <= 18.0; b += 0.25) {
        cam_st.current_beat = b;
        HighwayRenderer::updateSmoothFretCamera(jump_chart, cam_st, 1.0 / 60.0, false);
        check(std::fabs(cam_st.cam_fret_start - 1.0) < 1e-6, "Zero camera jump across frets 1..15");
    }

    // High-fret solo (fret 19) smoothly glides without instant snapping
    RiffEvent solo_ev;
    solo_ev.id = 99;
    solo_ev.beat = 40.0;
    solo_ev.dur = 2.0;
    solo_ev.frets = {-1, -1, -1, -1, -1, 19};
    solo_ev.fingers = {0, 0, 0, 0, 0, 4};
    jump_chart.events.push_back(solo_ev);
    cam_st.current_beat = 36.0;
    double before_start = cam_st.cam_fret_start;
    HighwayRenderer::updateSmoothFretCamera(jump_chart, cam_st, 1.0 / 60.0, false);
    double step_delta = cam_st.cam_fret_start - before_start;
    check(step_delta > 0.001 && step_delta <= (6.0 / 60.0) + 1e-5,
          "High-fret solo pans smoothly (clamped <= 6 frets/sec, no snap)");

    // TunerSmoother: kills single-frame octave spikes, averages jitter smoothly, releases cleanly on silence
    {
        HighwayRenderer::TunerSmoother smoother;
        HighwayHudState tst;
        double now = 0.0;
        for (int i = 0; i < 15; ++i) {
            now += 0.016;
            double jitter = (i % 2 == 0) ? 14.0 : -10.0; // rapid +-12c jitter
            smoother.update(true, 45, jitter, 0.0, -14.0, 0.016, now, tst);
        }
        check(tst.pitch_detected && tst.detected_midi == 45, "TunerSmoother locked onto A2");
        check(std::fabs(tst.detected_cents - 2.0) < 6.0, "TunerSmoother averages rapid +-12c jitter smoothly");

        // Inject a single-frame +12 semitone harmonic glitch -> must NOT flicker displayed note!
        now += 0.016;
        smoother.update(true, 57, 0.0, 0.0, -14.0, 0.016, now, tst);
        check(tst.detected_midi == 45, "TunerSmoother rejects single-frame octave spike");

        // Silence for > 0.70s -> releases cleanly to NO INPUT
        for (int i = 0; i < 50; ++i) {
            now += 0.016;
            smoother.update(false, 0, 0.0, 0.0, -60.0, 0.016, now, tst);
        }
        check(!tst.pitch_detected, "TunerSmoother releases to NO INPUT after silence");
    }

    // Real-time 1440x900 render performance check (cached backdrop + zero-sqrt scanlines/lines)
    {
        std::vector<uint8_t> rgba_bench;
        // Warm cache once
        renderer.renderToRgbaBuffer(1440, 900, gtr, st, theme, rgba_bench);
        auto tb0 = std::chrono::steady_clock::now();
        constexpr int kBenchFrames = 20;
        for (int f = 0; f < kBenchFrames; ++f) {
            st.current_beat = gtr.start_beat + f * 0.08;
            renderer.renderToRgbaBuffer(1440, 900, gtr, st, theme, rgba_bench);
        }
        double avg_ms = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tb0)
                            .count() /
                        static_cast<double>(kBenchFrames);
        std::printf("  1440x900 Software Highway Frame Time: %.2f ms/frame (%.0f FPS headroom)\n",
                    avg_ms, 1000.0 / std::max(0.01, avg_ms));
        check(avg_ms < 10.0, "1440x900 highway render stays well under 10 ms/frame");
    }

    std::printf("[PASS] 3. Omarchy theme parser + 1440x900 Rocksmith highway + zero-jump camera + smoother + perf\n");
}

// ============================================================================
// 4. Dynamic DAW BPM Override + VST3/CLAP AF_UNIX Save-Back + Mock Bitwig RPC
// ============================================================================
void testDynamicBpmAndIpcSync() {
    static_assert(sizeof(NovaRiffShm) == 1376640, "Contract 1+audit SHM size == 1376640");

    // A) Dynamic DAW BPM override rule (#1346): live NovaRiffShm::bpm overrides static chart.bpm
    std::string shm_name = "/nova-riff-ui-test-" + std::to_string(getpid());
    shm_unlink(shm_name.c_str());
    int sfd = shm_open(shm_name.c_str(), O_CREAT | O_RDWR, 0600);
    check(sfd >= 0, "shm_open isolated test segment");
    check(ftruncate(sfd, sizeof(NovaRiffShm)) == 0, "ftruncate 1311104");
    void* mem = mmap(nullptr, sizeof(NovaRiffShm), PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    close(sfd);
    check(mem != MAP_FAILED, "mmap NovaRiffShm");

    auto* shm = static_cast<NovaRiffShm*>(mem);
    std::memset(static_cast<void*>(shm), 0, sizeof(NovaRiffShm));
    shm->magic.store(kNovaRiffMagic, std::memory_order_release);
    shm->version.store(kNovaRiffVersion, std::memory_order_release);
    shm->flags.store(kFlagIsPlaying | kFlagIsLooping | kFlagTapActive | kFlagHasChart, std::memory_order_release);
    shm->sample_rate.store(48000, std::memory_order_relaxed);
    shm->ppq_position = 32.0;
    shm->ppq_loop_start = 32.0;
    shm->ppq_loop_end = 48.0;
    shm->bpm = 180.0; // Live Bitwig BPM = 180.0 while static chart has 120.0!
    shm->updated_monotonic_ns = nowMonotonicNs();
    shm->seq.store(2, std::memory_order_release);

    RiffChart static_chart = makeShowcaseGuitarChart();
    static_chart.bpm = 120.0;
    std::string cjson = static_chart.toJsonString(false);
    std::memcpy(shm->chart_json, cjson.data(), cjson.size());
    shm->chart_len.store(static_cast<uint32_t>(cjson.size()), std::memory_order_release);
    shm->chart_seq.store(4, std::memory_order_release);

    const NovaRiffShm* ro = openRiffShmReadOnly(shm_name.c_str());
    check(ro != nullptr, "openRiffShmReadOnly");
    TransportSnapshot snap{};
    check(readTransportSnapshot(ro, snap) && snap.valid && !snap.stale, "readTransportSnapshot fresh");
    double eff_bpm = resolveEffectiveBpm(snap, static_chart.bpm);
    check(std::fabs(eff_bpm - 180.0) < 1e-6, "Live SHM 180.0 BPM dynamically overrides static 120.0 chart BPM");

    // Verify beatOffsetToMs scales with live DAW BPM (0.1 beat at 180 BPM = 33.333 ms, NOT 50 ms)
    double ms_at_180 = beatOffsetToMs(0.1, eff_bpm);
    check(std::fabs(ms_at_180 - 33.333333) < 0.01, "beatOffsetToMs uses live 180 BPM");

    // Change Bitwig BPM live to 90.0 without touching chart_json -> LoopComper exact_frames updates!
    LoopComper comper;
    comper.init(48000.0);
    LoopCompConfig lcfg;
    lcfg.sample_rate = 48000.0;
    lcfg.bpm = static_chart.bpm;
    lcfg.ppq_loop_start = 32.0;
    lcfg.ppq_loop_end = 48.0;
    lcfg.beats_per_bar = 4;
    comper.configureLoop(lcfg);
    comper.syncLiveBpmFromShm(ro);
    check(comper.exactLoopFrames() == 256000, "16 beats at 180 BPM @ 48kHz == 256000 exact_frames");

    shm->seq.store(3, std::memory_order_release);
    shm->bpm = 90.0;
    shm->updated_monotonic_ns = nowMonotonicNs();
    shm->seq.store(4, std::memory_order_release);
    comper.syncLiveBpmFromShm(ro);
    check(comper.exactLoopFrames() == 512000, "16 beats at 90 BPM @ 48kHz == 512000 exact_frames");

    std::string hydrated_str;
    uint64_t hseq = 0;
    check(readChartJson(ro, hydrated_str, &hseq) && hseq == 4, "Zero-arg SHM chart_json readback");
    closeRiffShm(ro);
    munmap(mem, sizeof(NovaRiffShm));
    shm_unlink(shm_name.c_str());

    // B) Mock AF_UNIX Plugin Socket: pushChartToVstSocket & pullChartFromVstSocket round-trip
    std::string sock_path = "/tmp/nova-riff-test-vst-" + std::to_string(getpid()) + ".sock";
    unlink(sock_path.c_str());
    int ufd = socket(AF_UNIX, SOCK_STREAM, 0);
    check(ufd >= 0, "AF_UNIX mock server socket");
    sockaddr_un uaddr{};
    uaddr.sun_family = AF_UNIX;
    std::strncpy(uaddr.sun_path, sock_path.c_str(), sizeof(uaddr.sun_path) - 1);
    check(bind(ufd, reinterpret_cast<sockaddr*>(&uaddr), sizeof(uaddr)) == 0, "bind AF_UNIX");
    check(listen(ufd, 4) == 0, "listen AF_UNIX");

    std::string stored_chart_json;
    std::thread unix_srv([&]() {
        for (int req_idx = 0; req_idx < 2; ++req_idx) {
            int cfd = accept(ufd, nullptr, nullptr);
            if (cfd < 0) break;
            std::string req_line;
            char ch_buf[4096];
            while (true) {
                ssize_t n = recv(cfd, ch_buf, sizeof(ch_buf), 0);
                if (n <= 0) break;
                req_line.append(ch_buf, static_cast<size_t>(n));
                if (req_line.find('\n') != std::string::npos) break;
            }
            JsonValue jreq;
            JsonValue::parse(req_line, jreq);
            std::string cmd = jreq.find("cmd") ? jreq.find("cmd")->asString() : "";
            std::string reply;
            if (cmd == "set_riff_chart") {
                if (const auto* ch = jreq.find("chart")) stored_chart_json = ch->dump(false);
                reply = "{\"ok\":true,\"chart_seq\":8}\n";
            } else if (cmd == "get_riff_chart") {
                reply = "{\"ok\":true,\"has_chart\":true,\"chart_seq\":8,\"chart\":" + stored_chart_json + "}\n";
            }
            send(cfd, reply.data(), reply.size(), MSG_NOSIGNAL);
            close(cfd);
        }
    });

    RiffChart save_chart = makeShowcaseBassChart();
    save_chart.bar_mastery[9] = {9, 99.6, true};
    save_chart.difficulty = 4;
    save_chart.speed_pct = 85;

    std::string ierr;
    check(BitwigRpcClient::pushChartToVstSocket(sock_path, save_chart, &ierr),
          ("pushChartToVstSocket: " + ierr).c_str());
    RiffChart pulled;
    uint64_t pseq = 0;
    check(BitwigRpcClient::pullChartFromVstSocket(sock_path, pulled, &pseq, &ierr),
          ("pullChartFromVstSocket: " + ierr).c_str());
    unix_srv.join();
    close(ufd);
    unlink(sock_path.c_str());

    check(pseq == 8 && pulled.difficulty == 4 && pulled.speed_pct == 85 &&
          std::fabs(pulled.bar_mastery[9].score_pct - 99.6) < 0.01,
          "AF_UNIX VST3 mastery/difficulty/speed save-back & hydration preserved");

    // C) Mock TCP Bitwig :61172 Server + NOVA_BENCHMARK_RUN=1 safety guard check
    int tfd = socket(AF_INET, SOCK_STREAM, 0);
    check(tfd >= 0, "TCP mock server socket");
    sockaddr_in taddr{};
    taddr.sin_family = AF_INET;
    taddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    taddr.sin_port = 0;
    check(bind(tfd, reinterpret_cast<sockaddr*>(&taddr), sizeof(taddr)) == 0, "bind loopback");
    socklen_t tlen = sizeof(taddr);
    check(getsockname(tfd, reinterpret_cast<sockaddr*>(&taddr), &tlen) == 0, "getsockname");
    int mock_port = ntohs(taddr.sin_port);
    check(listen(tfd, 4) == 0, "listen TCP");

    std::atomic<bool> allow_verify_proj{false};
    std::atomic<bool> saw_play_write{false};
    std::thread tcp_srv([&]() {
        for (int i = 0; i < 3; ++i) {
            int cfd = accept(tfd, nullptr, nullptr);
            if (cfd < 0) break;
            char buf[2048];
            ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
            if (n > 0) {
                buf[n] = '\0';
                JsonValue req;
                JsonValue::parse(std::string_view(buf, static_cast<size_t>(n)), req);
                std::string id = req.find("id") ? req.find("id")->asString("1") : "1";
                std::string method = req.find("method") ? req.find("method")->asString("") : "";
                std::string proj = allow_verify_proj.load() ? "_NOVA_SWARM_VERIFY_RIFF" : "ProtectedUserSong";
                std::string rep;
                if (method == "transport.get") {
                    rep = "{\"id\":\"" + id + "\",\"result\":{\"projectName\":\"" + proj +
                          "\",\"playing\":false,\"tempo\":134.0,\"position\":32.0,\"loopEnabled\":true,"
                          "\"loop\":{\"start\":32.0,\"length\":16.0}}}\n";
                } else {
                    saw_play_write.store(true);
                    rep = "{\"id\":\"" + id + "\",\"result\":{\"outcome\":\"applied\"}}\n";
                }
                send(cfd, rep.data(), rep.size(), MSG_NOSIGNAL);
            }
            close(cfd);
        }
    });

    setenv("NOVA_BENCHMARK_RUN", "1", 1);
    BitwigRpcClient rpc("127.0.0.1", mock_port);

    // 1st attempt: non-_NOVA_SWARM_VERIFY project MUST be refused under NOVA_BENCHMARK_RUN=1!
    check(!rpc.setPlaying(true, &ierr) && !saw_play_write.load(),
          "BitwigRpcClient refused mutation on non-verify project under NOVA_BENCHMARK_RUN=1");

    // 2nd attempt: _NOVA_SWARM_VERIFY_RIFF project succeeds!
    allow_verify_proj.store(true);
    check(rpc.setPlaying(true, &ierr) && saw_play_write.load(),
          "BitwigRpcClient allowed transport.set on _NOVA_SWARM_VERIFY_RIFF");

    tcp_srv.join();
    close(tfd);

    std::printf("[PASS] 4. Dynamic DAW BPM override + AF_UNIX VST3 save-back + Benchmark RPC guard\n");
}

// ============================================================================
// 5. Stage 2 Coaching Overlays: DI Rig Coach Pill, Highway Redo Brackets,
//    Incoming Punch-In Banner, Loop Comper Overlay & SHM Audit Live Sync
// ============================================================================
void testCoachingOverlaysAndComperUi() {
    OmarchyTheme theme = OmarchyTheme::loadDefaultOrUser();
    RiffChart gtr_chart = makeShowcaseGuitarChart();
    RiffChart bass_chart = makeShowcaseBassChart();
    HighwayRenderer renderer;

    // Verify friendlyAmpRigName across all 8 guitar + bass rigs
    check(HighwayRenderer::friendlyAmpRigName("guitar_cheerleader_punk") == "Cheerleader Punk", "rig name 1");
    check(HighwayRenderer::friendlyAmpRigName("guitar_crash_rock") == "Crash Rock", "rig name 2");
    check(HighwayRenderer::friendlyAmpRigName("guitar_clean_indie_sparkle") == "Indie Sparkle", "rig name 3");
    check(HighwayRenderer::friendlyAmpRigName("guitar_ambient_shimmer") == "Ambient Shimmer", "rig name 4");
    check(HighwayRenderer::friendlyAmpRigName("bass_pop_punk_pick") == "Pop-Punk Pick", "rig name 5");
    check(HighwayRenderer::friendlyAmpRigName("bass_warm_finger_pocket") == "Warm Finger", "rig name 6");
    check(HighwayRenderer::friendlyAmpRigName("bass_gritty_ampeg_drive") == "Ampeg Drive", "rig name 7");
    check(HighwayRenderer::friendlyAmpRigName("bass_sub_blend") == "Sub Blend", "rig name 8");

    // Verify all canonical 1440x900 coaching & comper hitboxes are strictly inside bounds & non-overlapping
    auto inBounds = [](const HighwayRenderer::UiRect& r) {
        return r.x >= 0.0f && r.y >= 0.0f && r.w > 0.0f && r.h > 0.0f &&
               (r.x + r.w) <= 1440.0f && (r.y + r.h) <= 900.0f;
    };
    check(inBounds(HighwayRenderer::CoachHitboxes::kDiRigPill), "kDiRigPill bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kDiResetBtn), "kDiResetBtn bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kDiMeterBar), "kDiMeterBar bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kComperToggleBtn), "kComperToggleBtn bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kQuickPunchInBtn), "kQuickPunchInBtn bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kComperCloseBtn), "kComperCloseBtn bounds");
    check(inBounds(HighwayRenderer::CoachHitboxes::kComperPunchInBtn), "kComperPunchInBtn bounds");
    for (int i = 0; i < 4; ++i) {
        check(inBounds(HighwayRenderer::zoneBBarTileRect(i, 4)), "zoneBBarTileRect bounds");
        check(inBounds(HighwayRenderer::comperStarBtnRect(i)), "comperStarBtnRect bounds");
        check(inBounds(HighwayRenderer::comperTrashBtnRect(i)), "comperTrashBtnRect bounds");
        check(inBounds(HighwayRenderer::comperCellRect(0, i, 4)), "comperCellRect bounds");
    }

    auto diffPixelsInRect = [](const std::vector<uint8_t>& a,
                               const std::vector<uint8_t>& b,
                               const HighwayRenderer::UiRect& r) -> size_t {
        size_t diff = 0;
        int x0 = std::max(0, static_cast<int>(r.x));
        int y0 = std::max(0, static_cast<int>(r.y));
        int x1 = std::min(1440, static_cast<int>(r.x + r.w));
        int y1 = std::min(900, static_cast<int>(r.y + r.h));
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                size_t idx = (static_cast<size_t>(y) * 1440u + static_cast<size_t>(x)) * 4u;
                if (std::abs(int(a[idx]) - int(b[idx])) +
                        std::abs(int(a[idx + 1]) - int(b[idx + 1])) +
                        std::abs(int(a[idx + 2]) - int(b[idx + 2])) > 12) {
                    ++diff;
                }
            }
        }
        return diff;
    };

    // 1. Clean vs Clipped+Dull+Hum DI Rig Coach Pill visual diff
    HighwayHudState clean_st;
    clean_st.current_beat = 38.0;
    clean_st.loop_start_beat = 32.0;
    clean_st.loop_end_beat = 48.0;
    clean_st.input_peak_dbfs = -10.5;
    clean_st.di_peak_hold_dbfs = -9.8;
    clean_st.di_clipped_count = 0;
    clean_st.di_dull_flag = false;
    clean_st.di_hum_flag = false;
    clean_st.has_take_summary = true;
    clean_st.latest_tech_score = 92.0f;
    clean_st.latest_di_score = 97.0f;
    clean_st.latest_amp_rig = "guitar_cheerleader_punk";

    std::vector<uint8_t> rgba_clean;
    renderer.renderToRgbaBuffer(1440, 900, gtr_chart, clean_st, theme, rgba_clean);

    HighwayHudState alert_st = clean_st;
    alert_st.input_peak_dbfs = -0.1;
    alert_st.di_peak_hold_dbfs = -0.1;
    alert_st.di_clipped_count = 14;
    alert_st.di_dull_flag = true;
    alert_st.di_hum_flag = true;
    alert_st.bar_audits = {
        RiffBarAudit{0, 32.0, 36.0, "KEEP", 94.0f, 98.0f, "Tight palm mute", "guitar_cheerleader_punk", "OK"},
        RiffBarAudit{1, 36.0, 40.0, "TIGHTEN", 74.0f, 92.0f, "Pulling +18c sharp - lighten grip", "guitar_cheerleader_punk", "OK"},
        RiffBarAudit{2, 40.0, 44.0, "REDO_PUNCH_IN", 48.0f, 52.0f, "Mute open E string in rest", "guitar_cheerleader_punk", "CLIPPED"},
        RiffBarAudit{3, 44.0, 48.0, "KEEP", 91.0f, 96.0f, "Clean pocket", "guitar_cheerleader_punk", "OK"},
    };

    std::vector<uint8_t> rgba_alert;
    renderer.renderToRgbaBuffer(1440, 900, gtr_chart, alert_st, theme, rgba_alert);

    check(diffPixelsInRect(rgba_clean, rgba_alert, HighwayRenderer::CoachHitboxes::kDiRigPill) > 1200u,
          "DI Rig Coach Pill must visually reflect clip/dull/hum state");
    check(diffPixelsInRect(rgba_clean, rgba_alert, HighwayRenderer::UiRect{292.0f, 150.0f, 856.0f, 52.0f}) > 4000u,
          "Upper-highway incoming punch-in & technique coaching banner must render when approaching/in flagged bar");
    check(diffPixelsInRect(rgba_clean, rgba_alert, HighwayRenderer::zoneBBarTileRect(2, 4)) > 400u,
          "Zone B bar tile must render REDO verdict badge");

    // 2. Perf check WITH full coaching overlays active (must stay well under 10 ms/frame!)
    {
        constexpr int kFrames = 12;
        auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kFrames; ++f) {
            alert_st.current_beat = 38.0 + 0.25 * f;
            renderer.renderToRgbaBuffer(1440, 900, gtr_chart, alert_st, theme, rgba_alert);
        }
        double avg_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() /
                        static_cast<double>(kFrames);
        std::printf("  1440x900 Highway + Coaching Overlays Frame Time: %.2f ms/frame (%.0f FPS headroom)\n",
                    avg_ms, 1000.0 / std::max(0.01, avg_ms));
        check(avg_ms < 10.0, "Highway + coaching overlays must stay under 10 ms/frame");
    }

    // 3. Multi-Pass Loop Comper Overlay render (star/trash/winners + inspector + Punch-In Redo button)
    HighwayHudState comp_st = alert_st;
    comp_st.show_comper_overlay = true;
    comp_st.selected_comp_pass = 0;
    comp_st.selected_comp_bar = 2;
    comp_st.comp_winning_pass = {{0, 1, 1, 0}};
    comp_st.comp_passes = {
        CompPassSummary{0, true, true, false, true, 88.0f, 94.0f, "guitar_cheerleader_punk", "TIGHT_CHUG", alert_st.bar_audits},
        CompPassSummary{1, true, false, false, true, 92.0f, 96.0f, "guitar_cheerleader_punk", "CLEAN_POCKET", alert_st.bar_audits},
        CompPassSummary{2, true, false, true, true, 61.0f, 54.0f, "guitar_crash_rock", "CLIPPED_DI", alert_st.bar_audits},
    };
    std::vector<uint8_t> rgba_comp;
    renderer.renderToRgbaBuffer(1440, 900, bass_chart, comp_st, theme, rgba_comp);
    check(diffPixelsInRect(rgba_alert, rgba_comp, HighwayRenderer::UiRect{280.0f, 152.0f, 880.0f, 682.0f}) > 50000u,
          "Loop Comper interactive modal overlay must render cleanly");
    check(diffPixelsInRect(rgba_alert, rgba_comp, HighwayRenderer::CoachHitboxes::kComperPunchInBtn) > 2000u,
          "Loop Comper 1-click PUNCH-IN REDO button must render visibly");

    // 4. End-to-end SHM audit_generation -> readAuditJson -> parse -> LoopComper::apply_external_audits
    std::string shm_name = "/nova-riff-audit-ui-test-" + std::to_string(getpid());
    shm_unlink(shm_name.c_str());
    int sfd = shm_open(shm_name.c_str(), O_CREAT | O_RDWR, 0600);
    check(sfd >= 0 && ftruncate(sfd, sizeof(NovaRiffShm)) == 0, "audit SHM setup");
    void* mem = mmap(nullptr, sizeof(NovaRiffShm), PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    close(sfd);
    check(mem != MAP_FAILED, "audit SHM mmap");
    auto* shm = static_cast<NovaRiffShm*>(mem);
    std::memset(static_cast<void*>(shm), 0, sizeof(NovaRiffShm));
    shm->magic.store(kNovaRiffMagic, std::memory_order_release);
    shm->version.store(kNovaRiffVersion, std::memory_order_release);
    shm->flags.store(kFlagTapActive | kFlagHasAudits, std::memory_order_release);
    std::string ajson = serialize_riff_audits_json(alert_st.bar_audits);
    std::memcpy(shm->audit_json, ajson.data(), ajson.size());
    shm->audit_len.store(static_cast<uint32_t>(ajson.size()), std::memory_order_release);
    shm->audit_generation.store(7u, std::memory_order_release);
    shm->audit_seq.store(2u, std::memory_order_release);

    const NovaRiffShm* ro = openRiffShmReadOnly(shm_name.c_str());
    check(ro != nullptr, "openRiffShmReadOnly audit SHM");
    std::string read_json;
    uint64_t rgen = 0;
    check(readAuditJson(ro, read_json, &rgen) && rgen == 7u && read_json == ajson,
          "SHM readAuditJson live sync parity");
    std::vector<RiffBarAudit> parsed;
    check(parse_riff_audits_json(read_json, parsed) && parsed.size() == 4u &&
              parsed[2].verdict == "REDO_PUNCH_IN",
          "parse_riff_audits_json from SHM");

    LoopComper comper;
    LoopCompConfig cfg{};
    cfg.ppq_loop_start = 32.0;
    cfg.ppq_loop_end = 48.0;
    cfg.is_bass = true;
    comper.configureLoop(cfg);
    comper.apply_external_audits(parsed);
    const auto eff = comper.get_effective_bar_audits();
    check(eff.size() == 4u && eff[2].verdict == "REDO_PUNCH_IN" &&
              eff[2].short_cue == "Mute open E string in rest",
          "LoopComper external audit live merge");

    closeRiffShm(ro);
    munmap(mem, sizeof(NovaRiffShm));
    shm_unlink(shm_name.c_str());

    std::printf("[PASS] 5. Stage 2 Coaching Overlays (DI Rig Pill, Highway Redo Banner, Comper Modal & SHM Audit Sync)\n");
}

// ============================================================================
// 6. Styled Select Dropdowns, Tuning Presets, Precision Tuner Focus & 60fps UI Anims
// ============================================================================
void testSelectDropdownsTunerAndUiAnimations() {
    OmarchyTheme theme = OmarchyTheme::loadDefaultOrUser();
    RiffChart gtr = makeShowcaseGuitarChart();
    RiffChart bass = makeShowcaseBassChart();
    HighwayRenderer renderer;

    auto inBounds = [](const HighwayRenderer::UiRect& r) {
        return r.x >= 0.0f && r.y >= 0.0f && r.w > 0.0f && r.h > 0.0f &&
               (r.x + r.w) <= 1440.0f && (r.y + r.h) <= 900.0f;
    };

    HighwayHudState st;
    st.current_beat = gtr.start_beat;
    st.loop_start_beat = gtr.start_beat;
    st.loop_end_beat = gtr.start_beat + 16.0;
    st.pitch_detected = true;
    st.detected_midi = 40;
    st.detected_note_name = "E2";
    st.detected_cents = 1.5;

    // 1. Verify ALL 10 styled Select dropdowns have non-empty options and in-bounds triggers & popovers
    const std::array<HighwayHudState::SelectId, 10> kAllSelects = {{
        HighwayHudState::SelectId::Instrument,
        HighwayHudState::SelectId::Tuning,
        HighwayHudState::SelectId::StringView,
        HighwayHudState::SelectId::DropMode,
        HighwayHudState::SelectId::AmpRig,
        HighwayHudState::SelectId::PracticeSpeed,
        HighwayHudState::SelectId::Difficulty,
        HighwayHudState::SelectId::ComperFilter,
        HighwayHudState::SelectId::ComperSort,
        HighwayHudState::SelectId::TunerTuning,
    }};
    for (auto sid : kAllSelects) {
        check(inBounds(HighwayRenderer::selectTriggerRect(sid)), "select trigger in 1440x900 bounds");
        auto opts = HighwayRenderer::selectOptions(sid, gtr, st);
        check(opts.size() >= 2u, "select has at least 2 options");
        auto menu = HighwayRenderer::selectMenuRect(sid, opts.size(), nullptr);
        check(inBounds(menu), "select popover menu strictly inside 1440x900 bounds");
        for (size_t i = 0; i < opts.size(); ++i) {
            check(inBounds(HighwayRenderer::selectOptionRect(sid, opts.size(), i)),
                  "select option row strictly inside 1440x900 bounds");
        }
    }

    // 2. Verify Tuning Presets apply cleanly for Guitar & Bass
    check(HighwayRenderer::applyTuningPreset(gtr, "drop_d") && gtr.tuning[0] == 38,
          "Guitar Drop-D tuning preset applied");
    check(HighwayRenderer::tuningShortLabel(gtr) == "Drop D (DADGBE)", "Guitar Drop-D label");
    check(HighwayRenderer::applyTuningPreset(bass, "drop_d") && bass.tuning[0] == 38,
          "Bass Drop-D tuning preset applied");
    check(HighwayRenderer::tuningShortLabel(bass) == "Drop D (DADG)", "Bass Drop-D label");

    // 3. Verify 60fps UI animation convergence & idle-settled detection (zero idle CPU churn)
    HighwayRenderer::updateUiAnimations(gtr, st, 0.0, true);
    check(!HighwayRenderer::hasActiveUiAnimations(st), "Snapped UI animations start settled");

    // Switch to Comper + open PracticeSpeed Select + enable Practice Mode -> animations must activate
    st.show_comper_overlay = true;
    st.practice_mode = true;
    st.open_select = HighwayHudState::SelectId::PracticeSpeed;
    HighwayRenderer::updateUiAnimations(gtr, st, 1.0 / 60.0, false);
    check(HighwayRenderer::hasActiveUiAnimations(st), "Animations active mid-transition");
    check(st.ui_anim.mode_pill_x > HighwayRenderer::HeaderHitboxes::kModeHighway.x &&
              st.ui_anim.mode_pill_x < HighwayRenderer::HeaderHitboxes::kModeComper.x,
          "Sliding mode pill smoothly interpolates between Highway and Comper");
    check(st.ui_anim.dropdown_open_t > 0.05f && st.ui_anim.dropdown_open_t < 0.99f,
          "Dropdown reveal smoothly interpolates");

    // Step 1.5s at 60fps -> all animations settle cleanly so idle throttling can engage!
    for (int f = 0; f < 90; ++f) {
        HighwayRenderer::updateUiAnimations(gtr, st, 1.0 / 60.0, false);
    }
    check(!HighwayRenderer::hasActiveUiAnimations(st), "All UI animations settle cleanly after ~1.5s");

    // 4. Verify Precision Chromatic Tuner Focus View & Open Select Popover visibly render
    std::vector<uint8_t> rgba_base, rgba_tuner, rgba_pop;
    HighwayHudState base_st;
    base_st.current_beat = gtr.start_beat;
    base_st.loop_start_beat = gtr.start_beat;
    base_st.loop_end_beat = gtr.start_beat + 16.0;
    HighwayRenderer::updateUiAnimations(gtr, base_st, 0.0, true);
    renderer.renderToRgbaBuffer(1440, 900, gtr, base_st, theme, rgba_base);

    HighwayHudState tun_st = base_st;
    tun_st.tuner_focus = true;
    tun_st.pitch_detected = true;
    tun_st.detected_midi = 40;
    tun_st.detected_note_name = "E2";
    HighwayRenderer::updateUiAnimations(gtr, tun_st, 0.0, true);
    renderer.renderToRgbaBuffer(1440, 900, gtr, tun_st, theme, rgba_tuner);

    HighwayHudState pop_st = base_st;
    pop_st.open_select = HighwayHudState::SelectId::PracticeSpeed;
    HighwayRenderer::updateUiAnimations(gtr, pop_st, 0.0, true);
    renderer.renderToRgbaBuffer(1440, 900, gtr, pop_st, theme, rgba_pop);

    auto countDiff = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> size_t {
        size_t d = 0;
        for (size_t i = 0; i + 3 < a.size(); i += 4) {
            if (std::abs(int(a[i]) - int(b[i])) + std::abs(int(a[i + 1]) - int(b[i + 1])) +
                    std::abs(int(a[i + 2]) - int(b[i + 2])) > 12) {
                ++d;
            }
        }
        return d;
    };
    check(countDiff(rgba_base, rgba_tuner) > 100000u, "Precision Chromatic Tuner focus overlay renders visibly");
    check(countDiff(rgba_base, rgba_pop) > 15000u, "Open Select dropdown popover renders visibly");

    std::printf("[PASS] 6. Styled Select dropdowns (10/10), Tuning presets, Precision Tuner & 60fps UI animations\n");
}

// ============================================================================
// 7. Universal Spacebar Pass-Through (TCP :61172, UDP :50701, Standalone)
//    & Host Transport-Stop Sync (host_playing true->false & SHM stale drop)
// ============================================================================
void testSpacebarPassThroughAndHostStopSync() {
    // Ensure normal non-benchmark mode (earlier test #4 enables NOVA_BENCHMARK_RUN=1)
    unsetenv("NOVA_BENCHMARK_RUN");

    // 1. Allocate an unused local port and verify refused TCP returns false (not -1->true!)
    int unused_fd = socket(AF_INET, SOCK_STREAM, 0);
    check(unused_fd >= 0, "unused probe socket");
    struct sockaddr_in unused_addr {};
    unused_addr.sin_family = AF_INET;
    unused_addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &unused_addr.sin_addr);
    check(bind(unused_fd, reinterpret_cast<struct sockaddr*>(&unused_addr), sizeof(unused_addr)) == 0,
          "bind unused probe port");
    socklen_t ulen = sizeof(unused_addr);
    check(getsockname(unused_fd, reinterpret_cast<struct sockaddr*>(&unused_addr), &ulen) == 0,
          "getsockname unused probe port");
    const int closed_port = ntohs(unused_addr.sin_port);
    close(unused_fd);

    BitwigRpcClient offline_rpc("127.0.0.1", closed_port);
    offline_rpc.setUdpEndpoint("127.0.0.1", 0, "");
    check(!offline_rpc.getTransport(150).ok, "refused TCP getTransport must return ok=false");
    check(!offline_rpc.setPlaying(true, nullptr), "refused TCP setPlaying must return false");

    // Standalone offline fallback: toggles local playback cleanly when neither bridge is reachable
    SpacebarToggleOutcome off1 = handleSpacebarPlayPause(offline_rpc, false, 150, nullptr);
    check(!off1.toggled_bitwig && off1.new_playing, "offline spacebar toggles local false -> true");
    SpacebarToggleOutcome off2 = handleSpacebarPlayPause(offline_rpc, true, 150, nullptr);
    check(!off2.toggled_bitwig && !off2.new_playing, "offline spacebar toggles local true -> false");

    // 2. Mock Bitwig native agent TCP server (transport.get -> transport.set)
    int tcp_srv = socket(AF_INET, SOCK_STREAM, 0);
    check(tcp_srv >= 0, "mock TCP server socket");
    int opt = 1;
    setsockopt(tcp_srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in tcp_addr {};
    tcp_addr.sin_family = AF_INET;
    tcp_addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &tcp_addr.sin_addr);
    check(bind(tcp_srv, reinterpret_cast<struct sockaddr*>(&tcp_addr), sizeof(tcp_addr)) == 0,
          "mock TCP bind");
    check(listen(tcp_srv, 8) == 0, "mock TCP listen");
    socklen_t tlen = sizeof(tcp_addr);
    check(getsockname(tcp_srv, reinterpret_cast<struct sockaddr*>(&tcp_addr), &tlen) == 0,
          "mock TCP getsockname");
    const int mock_tcp_port = ntohs(tcp_addr.sin_port);

    std::atomic<bool> mock_playing{false};
    std::atomic<int> mock_set_calls{0};
    std::atomic<bool> tcp_stop{false};
    std::thread tcp_thread([&]() {
        while (!tcp_stop.load(std::memory_order_acquire)) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(tcp_srv, &rfds);
            struct timeval tv {0, 50000};
            int sel = select(tcp_srv + 1, &rfds, nullptr, nullptr, &tv);
            if (sel <= 0) continue;
            int cfd = accept(tcp_srv, nullptr, nullptr);
            if (cfd < 0) continue;
            char buf[4096];
            ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
            if (n > 0) {
                buf[n] = '\0';
                std::string req(buf, static_cast<size_t>(n));
                if (req.find("transport.get") != std::string::npos) {
                    std::string rep = std::string("{\"id\":\"1\",\"result\":{\"projectName\":\"_NOVA_SWARM_VERIFY_TEST\",\"playing\":") +
                                      (mock_playing.load() ? "true" : "false") + ",\"tempo\":128.0}}\n";
                    ssize_t w = send(cfd, rep.data(), rep.size(), 0);
                    (void)w;
                } else if (req.find("transport.set") != std::string::npos) {
                    bool want = (req.find("\"playing\":true") != std::string::npos ||
                                 req.find("\"playing\": true") != std::string::npos);
                    mock_playing.store(want);
                    mock_set_calls.fetch_add(1);
                    std::string rep = "{\"id\":\"2\",\"result\":{\"ok\":true}}\n";
                    ssize_t w = send(cfd, rep.data(), rep.size(), 0);
                    (void)w;
                }
            }
            close(cfd);
        }
    });

    BitwigRpcClient tcp_rpc("127.0.0.1", mock_tcp_port);
    tcp_rpc.setUdpEndpoint("127.0.0.1", 0, "");
    SpacebarToggleOutcome t1 = handleSpacebarPlayPause(tcp_rpc, false, 300, nullptr);
    check(t1.toggled_bitwig && t1.new_playing && mock_playing.load(),
          "TCP spacebar toggles mock Bitwig false -> true");
    SpacebarToggleOutcome t2 = handleSpacebarPlayPause(tcp_rpc, true, 300, nullptr);
    check(t2.toggled_bitwig && !t2.new_playing && !mock_playing.load(),
          "TCP spacebar toggles mock Bitwig true -> false");
    check(mock_set_calls.load() == 2, "TCP mock received 2 transport.set calls");

    tcp_stop.store(true, std::memory_order_release);
    tcp_thread.join();
    close(tcp_srv);

    // 3. Fallback mock Agent Bridge UDP server (when TCP port is closed)
    int udp_srv = socket(AF_INET, SOCK_DGRAM, 0);
    check(udp_srv >= 0, "mock UDP server socket");
    struct sockaddr_in udp_addr {};
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &udp_addr.sin_addr);
    check(bind(udp_srv, reinterpret_cast<struct sockaddr*>(&udp_addr), sizeof(udp_addr)) == 0,
          "mock UDP bind");
    socklen_t udplen = sizeof(udp_addr);
    check(getsockname(udp_srv, reinterpret_cast<struct sockaddr*>(&udp_addr), &udplen) == 0,
          "mock UDP getsockname");
    const int mock_udp_port = ntohs(udp_addr.sin_port);

    std::atomic<bool> udp_playing{true};
    std::atomic<int> udp_transport_calls{0};
    std::atomic<bool> udp_stop{false};
    std::thread udp_thread([&]() {
        while (!udp_stop.load(std::memory_order_acquire)) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(udp_srv, &rfds);
            struct timeval tv {0, 50000};
            int sel = select(udp_srv + 1, &rfds, nullptr, nullptr, &tv);
            if (sel <= 0) continue;
            char buf[8192];
            struct sockaddr_in peer {};
            socklen_t plen = sizeof(peer);
            ssize_t n = recvfrom(udp_srv, buf, sizeof(buf) - 1, 0,
                                 reinterpret_cast<struct sockaddr*>(&peer), &plen);
            if (n <= 0) continue;
            buf[n] = '\0';
            JsonValue req;
            if (!JsonValue::parse(std::string_view(buf, static_cast<size_t>(n)), req, nullptr)) continue;
            const auto* id_v = req.find("id");
            const auto* meth_v = req.find("method");
            const auto* rport_v = req.find("replyPort");
            if (!id_v || !meth_v || !rport_v) continue;
            std::string meth = meth_v->asString("");

            JsonValue rep = JsonValue::makeObject();
            rep.set("protocol", JsonValue::makeString("agent-bridge-for-bitwig/1"));
            rep.set("id", JsonValue::makeString(id_v->asString("")));
            rep.set("ok", JsonValue::makeBool(true));

            if (meth == "status") {
                JsonValue tr = JsonValue::makeObject();
                tr.set("playing", JsonValue::makeBool(udp_playing.load()));
                JsonValue pl = JsonValue::makeObject();
                pl.set("transport", std::move(tr));
                rep.set("payload", std::move(pl));
            } else if (meth == "transport") {
                const auto* pr = req.find("params");
                const auto* pb = pr ? pr->find("playback") : nullptr;
                std::string pbs = pb ? pb->asString("") : "";
                if (pbs == "stop") udp_playing.store(false);
                else if (pbs == "play") udp_playing.store(true);
                udp_transport_calls.fetch_add(1);
                rep.set("payload", JsonValue::makeObject());
            }

            std::string wire = rep.dump(false);
            struct sockaddr_in dst {};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(static_cast<uint16_t>(rport_v->asInt(0)));
            inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
            ssize_t w = sendto(udp_srv, wire.data(), wire.size(), 0,
                               reinterpret_cast<const struct sockaddr*>(&dst), sizeof(dst));
            (void)w;
        }
    });

    BitwigRpcClient udp_fallback_rpc("127.0.0.1", closed_port);
    udp_fallback_rpc.setUdpEndpoint("127.0.0.1", mock_udp_port, "test-token-123");
    SpacebarToggleOutcome u1 = handleSpacebarPlayPause(udp_fallback_rpc, true, 300, nullptr);
    check(u1.toggled_bitwig && !u1.new_playing && !udp_playing.load(),
          "UDP fallback toggles mock Bitwig true -> false");
    SpacebarToggleOutcome u2 = handleSpacebarPlayPause(udp_fallback_rpc, false, 300, nullptr);
    check(u2.toggled_bitwig && u2.new_playing && udp_playing.load(),
          "UDP fallback toggles mock Bitwig false -> true");
    check(udp_transport_calls.load() == 2, "UDP mock received 2 transport calls");

    udp_stop.store(true, std::memory_order_release);
    udp_thread.join();
    close(udp_srv);

    // 4. Host Transport-Stop Sync state machine & StemStretcher stop reset
    HostTransportSyncState hs{};
    // Pure standalone stays playing when user toggles play
    auto s_offline = syncHostTransportToHud(hs, false, false, true);
    check(!s_offline.stop_triggered && s_offline.is_playing && !s_offline.host_connected,
          "offline standalone preserves local play");

    // Connect to live SHM while Bitwig is playing
    auto s_play = syncHostTransportToHud(hs, true, true, false);
    check(!s_play.stop_triggered && s_play.is_playing && s_play.host_connected,
          "live SHM mirrors host_playing=true");

    // Bitwig stops: host_playing true -> false MUST trigger immediate stop
    auto s_stop = syncHostTransportToHud(hs, true, false, true);
    check(s_stop.stop_triggered && !s_stop.is_playing && s_stop.host_connected,
          "host_playing true -> false triggers immediate stop");

    // Subsequent stopped frames do not re-trigger stop
    auto s_still_stopped = syncHostTransportToHud(hs, true, false, false);
    check(!s_still_stopped.stop_triggered && !s_still_stopped.is_playing,
          "steady stopped state does not re-trigger");

    // Bitwig resumes then SHM goes stale (engine stopped/plugin suspended): MUST stop immediately!
    auto s_resume = syncHostTransportToHud(hs, true, true, false);
    check(s_resume.is_playing && !s_resume.stop_triggered, "host resume mirrors playing");
    auto s_stale = syncHostTransportToHud(hs, false, false, true);
    check(s_stale.stop_triggered && !s_stale.is_playing && !s_stale.host_connected,
          "SHM fresh->stale while playing halts playback instead of drifting on standalone clock");

    // Verify StemStretcher unfreezes and resets cleanly on stop
    StemStretcher stretcher;
    stretcher.init(2, 48000.0, 1024);
    stretcher.setWaitForNoteFreeze(true);
    check(stretcher.isWaitForNoteFrozen(), "stretcher frozen before stop");
    stretcher.setWaitForNoteFreeze(false);
    stretcher.reset();
    check(!stretcher.isWaitForNoteFrozen(), "stretcher cleanly unfrozen on stop");

    std::printf("[PASS] 7. Universal Spacebar Pass-Through (TCP/UDP/Standalone) & Host Transport-Stop Sync\n");
}

// ============================================================================
// 8. Stage 2 Aspect-Preserving Letterbox, Inverse Hit-Test, Empty Defaults,
//    Enharmonics, PipeWire Label Formatter & Dropdown Direction Fixes
// ============================================================================
void testStage2UiScalingAndDefectFixes() {
    // 1. Aspect-preserving letterbox math across vertical split, ultrawide & 800x500
    {
        auto lb_tall = HighwayRenderer::computeLetterboxRect(860, 1400);
        check(lb_tall.w == 860 && std::abs(lb_tall.h - 538) <= 1 && lb_tall.x == 0 && lb_tall.y > 400,
              "Vertical split 860x1400 preserves 16:10 with vertical matte bars");
        float cx = 0.0f, cy = 0.0f;
        check(!HighwayRenderer::mapWindowToCanonical(100.0f, 100.0f, 860, 1400, cx, cy),
              "Point inside top matte bar maps outside canvas");
        check(HighwayRenderer::mapWindowToCanonical(430.0f, 700.0f, 860, 1400, cx, cy) &&
                  std::fabs(cx - 720.0f) < 2.0f && std::fabs(cy - 450.0f) < 2.0f,
              "Center of vertical split maps cleanly to canonical (720, 450)");

        auto lb_wide = HighwayRenderer::computeLetterboxRect(3440, 1440);
        check(lb_wide.h == 1440 && std::abs(lb_wide.w - 2304) <= 1 && lb_wide.y == 0 && lb_wide.x > 500,
              "Ultrawide 3440x1440 preserves 16:10 with horizontal pillarboxes");
        check(!HighwayRenderer::mapWindowToCanonical(20.0f, 720.0f, 3440, 1440, cx, cy),
              "Point inside left pillarbox maps outside canvas");
        check(HighwayRenderer::mapWindowToCanonical(1720.0f, 720.0f, 3440, 1440, cx, cy) &&
                  std::fabs(cx - 720.0f) < 2.0f && std::fabs(cy - 450.0f) < 2.0f,
              "Center of ultrawide maps cleanly to canonical (720, 450)");

        auto lb_min = HighwayRenderer::computeLetterboxRect(800, 500);
        check(lb_min.w == 800 && lb_min.h == 500 && lb_min.x == 0 && lb_min.y == 0,
              "800x500 fills exact 16:10 with zero bars");
    }

    // 2. PipeWire AUX channel formatter never drops AUX1/AUX2
    {
        check(HighwayRenderer::formatPipeWireSourceLabel("PIPEWIRE: UMC404HD 192k Capture AUX2") == "UMC404HD | AUX2",
              "PipeWire UMC404HD AUX2 label shortened cleanly");
        check(HighwayRenderer::formatPipeWireSourceLabel("PIPEWIRE: capture_AUX1") == "UMC404HD | AUX1",
              "PipeWire capture_AUX1 label shortened cleanly");
        check(HighwayRenderer::formatPipeWireSourceLabel("SHM TAP: Live Guitar") == "SHM TAP: Live Guitar",
              "SHM TAP label preserved verbatim");
    }

    // 3. Enharmonic flat spellings for Eb Standard (Db/Gb instead of C#/F#)
    {
        check(HighwayRenderer::midiToNoteName(49, true) == "Db3", "MIDI 49 flat enharmonic Db3");
        check(HighwayRenderer::midiToNoteName(54, true) == "Gb3", "MIDI 54 flat enharmonic Gb3");
        check(HighwayRenderer::midiToNoteName(49, false) == "C#3", "MIDI 49 sharp default C#3");
    }

    // 4. Tuning dropdown opens UPWARD cleanly and widens to 280px for Bass Eb Standard
    {
        bool opens_up = false;
        auto m_tun = HighwayRenderer::selectMenuRect(HighwayHudState::SelectId::Tuning, 5, &opens_up);
        check(opens_up && m_tun.w >= 280.0f && m_tun.y >= 12.0f && (m_tun.y + m_tun.h) <= 688.0f,
              "kTuning opens upward and is >= 280px wide");
        auto m_tt = HighwayRenderer::selectMenuRect(HighwayHudState::SelectId::TunerTuning, 4, nullptr);
        check(m_tt.w >= 280.0f && HighwayRenderer::SelectHitboxes::kTunerTuning.w >= 280.0f,
              "kTunerTuning trigger & menu are >= 280px wide");
    }

    // 5. Clean zero-input defaults (no fake 95.7%, 94%, F2, -11.4 dBFS!)
    {
        HighwayHudState empty_st;
        check(!empty_st.is_playing && !empty_st.shm_tap_active && !empty_st.pitch_detected,
              "Default HighwayHudState is stopped and un-pitched");
        check(empty_st.comp_score_pct == 0.0 && empty_st.in_pocket_pct == 0.0 &&
                  empty_st.input_peak_dbfs <= -90.0 && empty_st.di_peak_hold_dbfs <= -90.0,
              "Default HighwayHudState contains zero fake telemetry");
        HighwayRenderer::TunerSmoother sm;
        check(sm.smooth_peak_dbfs <= -90.0, "TunerSmoother initializes peak below -90 dBFS");
    }

    // 6. Offscreen resized renders (860x1400 and 800x500) produce matte bars & crisp content
    {
        HighwayRenderer renderer;
        OmarchyTheme theme = OmarchyTheme::loadDefaultOrUser();
        RiffChart gtr = makeShowcaseGuitarChart();
        HighwayHudState st;
        std::vector<uint8_t> rgba_tall;
        renderer.renderToRgbaBuffer(860, 1400, gtr, st, theme, rgba_tall);
        check(rgba_tall.size() == 860u * 1400u * 4u, "860x1400 output buffer size exact");
        // Top matte bar pixel (10,10) must differ from active center highway pixel
        size_t top_i = (10u * 860u + 10u) * 4u;
        size_t mid_i = (700u * 860u + 430u) * 4u;
        int luma_diff = std::abs(int(rgba_tall[mid_i]) - int(rgba_tall[top_i])) +
                        std::abs(int(rgba_tall[mid_i + 1]) - int(rgba_tall[top_i + 1])) +
                        std::abs(int(rgba_tall[mid_i + 2]) - int(rgba_tall[top_i + 2]));
        check(luma_diff > 10, "860x1400 renders clean dark matte bar separated from centered canvas");

        std::vector<uint8_t> rgba_min;
        renderer.renderToRgbaBuffer(800, 500, gtr, st, theme, rgba_min);
        check(rgba_min.size() == 800u * 500u * 4u, "800x500 output buffer size exact");
    }

    std::printf("[PASS] 8. Stage 2 Letterbox, Hit-Test Inverse, PipeWire AUX, Enharmonics, Dropdown & Empty Defaults\n");
}

} // namespace

int main() {
    testGpZipAndGpifImport();
    testGp5BinaryImport();
    testThemeAndOffscreenPngRenderer();
    testDynamicBpmAndIpcSync();
    testCoachingOverlaysAndComperUi();
    testSelectDropdownsTunerAndUiAnimations();
    testSpacebarPassThroughAndHostStopSync();
    testStage2UiScalingAndDefectFixes();
    std::printf("ALL TEST_GP_AND_UI CHECKS PASSED\n");
    return 0;
}
