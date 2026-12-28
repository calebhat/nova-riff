/*
 * MIT License
 *
 * Copyright (c) 2026 calebhat / NOVA Open Studio
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "nova_riff_audit.h"
#include "nova_riff_comper.h"
#include "nova_riff_dsp.h"
#include "nova_riff_shm.h"
#include "nova_riff_stretcher.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <random>
#include <string>
#include <vector>

namespace {

// Global operator new tracker to prove strict zero heap allocations in RT processBlock!
thread_local bool g_count_heap_allocs = false;
thread_local size_t g_heap_alloc_count = 0;

} // namespace

#if defined(__GNUC__)
#define NOINLINE_ALLOC __attribute__((noinline))
#else
#define NOINLINE_ALLOC
#endif

NOINLINE_ALLOC void* operator new(std::size_t sz) {
  if (g_count_heap_allocs) {
    ++g_heap_alloc_count;
  }
  if (sz == 0) {
    sz = 1;
  }
  if (void* p = std::malloc(sz)) {
    return p;
  }
  throw std::bad_alloc();
}

NOINLINE_ALLOC void* operator new[](std::size_t sz) {
  if (g_count_heap_allocs) {
    ++g_heap_alloc_count;
  }
  if (sz == 0) {
    sz = 1;
  }
  if (void* p = std::malloc(sz)) {
    return p;
  }
  throw std::bad_alloc();
}

NOINLINE_ALLOC void operator delete(void* p) noexcept {
  std::free(p);
}

NOINLINE_ALLOC void operator delete[](void* p) noexcept {
  std::free(p);
}

NOINLINE_ALLOC void operator delete(void* p, std::size_t) noexcept {
  std::free(p);
}

NOINLINE_ALLOC void operator delete[](void* p, std::size_t) noexcept {
  std::free(p);
}

namespace {

constexpr double kSr = 48000.0;
constexpr double kTwoPi = 6.28318530717958647692;

#define TEST_ASSERT(cond, msg, ...)                                                     \
  do {                                                                                  \
    if (!(cond)) {                                                                      \
      std::fprintf(stderr, "[FAIL] %s:%d: " msg "\n", __FILE__, __LINE__, ##__VA_ARGS__); \
      std::exit(1);                                                                     \
    }                                                                                   \
  } while (0)

inline double midiToHz(double midi) {
  return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

// Synthesizes a realistic physical dry electric guitar or 4-string bass DI plucked string waveform
// (D'Alembert modal string release at magnetic velocity pickup with variable pluck position alpha,
// pickup inductance 2f/3f/4f profile, inharmonic stiffness B, mode dispersion, per-harmonic decay,
// pick/finger transient click, optional pitch bend trajectory, and DI noise floor).
std::vector<float> synthPluckedDiNote(double base_freq_hz,
                                      size_t total_samples,
                                      size_t onset_sample,
                                      bool bass_pickup_profile,
                                      uint32_t seed = 1337u,
                                      double bend_target_cents = 0.0,
                                      double bend_start_sec = 0.045,
                                      double bend_dur_sec = 0.120) {
  std::vector<float> out(total_samples, 0.0f);
  std::mt19937 rng(seed);
  std::normal_distribution<float> noise_dist(0.0f, 3.8e-4f); // ~ -68.4 dBFS DI noise floor
  std::uniform_real_distribution<double> alpha_dist(0.16, 0.25);
  std::normal_distribution<double> disp_dist(0.0, 0.06);

  const double alpha = alpha_dist(rng); // Variable player pluck position along string
  const double beta = bass_pickup_profile ? 0.13 : 0.11;
  const double polarity = (rng() & 1u) ? 1.0 : -1.0;
  const double stiffness = bass_pickup_profile ? 0.00005 : 0.000035;

  constexpr int kMaxH = 15;
  std::array<double, kMaxH + 1> phases{};
  std::array<double, kMaxH + 1> amps{};
  for (int h = 1; h <= kMaxH; ++h) {
    phases[static_cast<size_t>(h)] = disp_dist(rng);
    const double spatial =
        std::fabs(std::sin(static_cast<double>(h) * 3.14159265358979323846 * alpha) *
                  std::sin(static_cast<double>(h) * 3.14159265358979323846 * beta)) +
        0.25;
    if (bass_pickup_profile) {
      // Realistic 4-string bass DI pickup: 2f & 3f stronger than 1f on E1 / Drop-D1!
      const double base =
          (h == 1) ? 0.34
                   : ((h == 2) ? 0.58
                               : ((h == 3) ? 0.44 : (0.80 / std::pow(static_cast<double>(h), 1.15))));
      amps[static_cast<size_t>(h)] = base * (0.60 + 0.40 * spatial);
    } else {
      amps[static_cast<size_t>(h)] =
          (0.70 / std::pow(static_cast<double>(h), 0.95)) * (0.60 + 0.40 * spatial);
    }
  }

  for (size_t n = 0; n < total_samples; ++n) {
    float sample = noise_dist(rng);
    if (n >= onset_sample) {
      const size_t rel = n - onset_sample;
      const double t = static_cast<double>(rel) / kSr;
      const double attack_env = 1.0 - std::exp(-t / 0.00045);

      double cents = 0.0;
      if (std::fabs(bend_target_cents) > 0.01 && t > bend_start_sec) {
        const double u = std::clamp((t - bend_start_sec) / std::max(0.001, bend_dur_sec), 0.0, 1.0);
        const double smooth = u * u * (3.0 - 2.0 * u);
        cents = bend_target_cents * smooth;
      }
      const double inst_f0 = base_freq_hz * std::pow(2.0, cents / 1200.0);

      double sig = 0.0;
      for (int h = 1; h <= kMaxH; ++h) {
        const double fh =
            inst_f0 * static_cast<double>(h) * std::sqrt(1.0 + stiffness * static_cast<double>(h * h));
        if (fh >= 2200.0 || fh >= 0.44 * kSr) {
          break;
        }
        const double decay_tau = (bass_pickup_profile ? 1.4 : 1.0) / (0.6 + 0.35 * static_cast<double>(h));
        const double env_h = attack_env * std::exp(-t / decay_tau);
        sig += amps[static_cast<size_t>(h)] * env_h * std::sin(phases[static_cast<size_t>(h)]);
        phases[static_cast<size_t>(h)] += kTwoPi * fh / kSr;
        if (phases[static_cast<size_t>(h)] > kTwoPi) {
          phases[static_cast<size_t>(h)] -= kTwoPi;
        }
      }

      // Realistic pick/finger release transient click (1.75..2.9 kHz)
      const double pick_click = polarity * 0.14 * std::exp(-t / 0.0008) *
                                (std::sin(kTwoPi * 1750.0 * t) + 0.5 * std::sin(kTwoPi * 2900.0 * t));

      sample += static_cast<float>(polarity * 0.55 * sig + pick_click);
    }
    out[n] = sample;
  }
  return out;
}

// Synthesizes a realistic strummed polyphonic dry DI guitar chord (0.35 ms inter-string pick stagger)
std::vector<float> synthPluckedChord(const uint8_t* midi_notes,
                                     size_t num_notes,
                                     size_t total_samples,
                                     size_t onset_sample,
                                     uint32_t seed = 2026u,
                                     double detune_cents_spread = 3.0) {
  std::vector<float> mix(total_samples, 0.0f);
  std::mt19937 rng(seed);
  std::uniform_real_distribution<double> detune_dist(-detune_cents_spread, detune_cents_spread);

  for (size_t i = 0; i < num_notes; ++i) {
    const double detune = detune_dist(rng);
    const double f0 = midiToHz(static_cast<double>(midi_notes[i]) + detune / 100.0);
    // Tight downstroke pick sweep: 8 samples (0.167 ms) per string -> < 0.85 ms total chord strum
    const size_t str_onset = onset_sample + i * 8;
    auto note_buf = synthPluckedDiNote(f0, total_samples, str_onset, false, seed + static_cast<uint32_t>(i * 97));
    const float scale = 0.72f / std::sqrt(static_cast<float>(std::max<size_t>(1, num_notes)));
    for (size_t n = 0; n < total_samples; ++n) {
      mix[n] += scale * note_buf[n];
    }
  }
  return mix;
}

// Estimates dominant fundamental frequency of a steady-state waveform via fine DFT scan
double estimateDominantFundamentalHz(const float* mono,
                                     size_t num_samples,
                                     double min_hz,
                                     double max_hz) {
  double best_hz = min_hz;
  double best_mag2 = -1.0;
  for (double hz = min_hz; hz <= max_hz; hz += 0.25) {
    const double om = kTwoPi * hz / kSr;
    double re = 0.0, im = 0.0;
    for (size_t n = 0; n < num_samples; ++n) {
      const double w = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(n) / static_cast<double>(num_samples)));
      const double s = w * static_cast<double>(mono[n]);
      re += s * std::cos(om * static_cast<double>(n));
      im -= s * std::sin(om * static_cast<double>(n));
    }
    const double m2 = re * re + im * im;
    if (m2 > best_mag2) {
      best_mag2 = m2;
      best_hz = hz;
    }
  }
  return best_hz;
}

} // namespace

int main() {
  using namespace nova_riff;

  std::printf("=== NOVA Riff C++20 Sub-12ms DSP, Comper & Stretcher Test Suite ===\n");

  // ---------------------------------------------------------------------------
  // 1. Contract 1 Shared Memory Layout, Seqlock & Dynamic DAW BPM Override (#1346)
  // ---------------------------------------------------------------------------
  {
    TEST_ASSERT(sizeof(NovaRiffShm) == 1376640, "sizeof(NovaRiffShm) mismatch");
    const char* kTestShm = "/nova-riff-dsp-unit-test";
    shm_unlink(kTestShm);

    const int fd = shm_open(kTestShm, O_CREAT | O_RDWR, 0600);
    TEST_ASSERT(fd >= 0, "shm_open create failed");
    TEST_ASSERT(ftruncate(fd, sizeof(NovaRiffShm)) == 0, "ftruncate failed");
    void* mem = mmap(nullptr, sizeof(NovaRiffShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    TEST_ASSERT(mem != MAP_FAILED, "mmap failed");
    std::memset(mem, 0, sizeof(NovaRiffShm));

    auto* writer = static_cast<NovaRiffShm*>(mem);
    writer->magic.store(kNovaRiffMagic, std::memory_order_release);
    writer->version.store(kNovaRiffVersion, std::memory_order_release);
    writer->seq.store(1u, std::memory_order_release);
    writer->ppq_position = 16.0;
    writer->bpm = 148.0; // Live Bitwig BPM overriding chart's static 120.0 BPM!
    writer->ppq_loop_start = 16.0;
    writer->ppq_loop_end = 32.0;
    writer->host_sample_pos = 96000;
    writer->updated_monotonic_ns = nowMonotonicNs();
    writer->flags.store(kFlagIsPlaying | kFlagIsLooping | kFlagTapActive | kFlagHasChart,
                        std::memory_order_release);
    writer->sample_rate.store(48000u, std::memory_order_relaxed);
    writer->block_size.store(128u, std::memory_order_relaxed);
    writer->seq.store(2u, std::memory_order_release);

    for (uint32_t i = 0; i < 512; ++i) {
      writer->di_ring[i] = static_cast<float>(i) * 0.001f;
    }
    writer->write_count.store(512u, std::memory_order_release);

    const std::string chart_str = R"({"schema":"nova.riff.chart.v1","bpm":120.0,"key":"E"})";
    writer->chart_seq.store(1u, std::memory_order_release);
    std::memcpy(writer->chart_json, chart_str.data(), chart_str.size());
    writer->chart_len.store(static_cast<uint32_t>(chart_str.size()), std::memory_order_release);
    std::snprintf(writer->ipc_sock_path, sizeof(writer->ipc_sock_path), "/tmp/test-novariff.sock");
    std::snprintf(writer->track_name, sizeof(writer->track_name), "Live Guitar");
    writer->chart_seq.store(2u, std::memory_order_release);

    const NovaRiffShm* ro = openRiffShmReadOnly(kTestShm);
    TEST_ASSERT(ro != nullptr, "openRiffShmReadOnly failed");

    TransportSnapshot snap{};
    TEST_ASSERT(readTransportSnapshot(ro, snap) && snap.valid && !snap.stale,
                "readTransportSnapshot failed");
    TEST_ASSERT(std::fabs(resolveEffectiveBpm(snap, 120.0) - 148.0) < 1e-6,
                "Live SHM BPM must override static chart BPM!");

    std::string out_chart, out_sock, out_track;
    uint64_t cseq = 0;
    TEST_ASSERT(readChartJson(ro, out_chart, &cseq, &out_sock, &out_track), "readChartJson failed");
    TEST_ASSERT(out_chart == chart_str && cseq == 2u && out_track == "Live Guitar",
                "Chart JSON roundtrip mismatch");

    uint64_t cursor = 0;
    std::array<float, 512> drained{};
    TEST_ASSERT(drainDiSamples(ro, cursor, drained.data(), 512) == 512u, "drainDiSamples count");
    TEST_ASSERT(std::fabs(drained[255] - 0.255f) < 1e-6f, "drainDiSamples value");

    // Verify dynamic live BPM override in LoopComper (60 -> 148 -> 240 BPM without chart regen!)
    LoopComper bpm_comper;
    LoopCompConfig lcfg{};
    lcfg.bpm = 120.0; // static chart BPM
    lcfg.ppq_loop_start = 16.0;
    lcfg.ppq_loop_end = 32.0; // 16 beats
    bpm_comper.configureLoop(lcfg);
    bpm_comper.syncLiveBpmFromShm(ro);
    const int64_t expected_148 = std::llround(16.0 * 60.0 / 148.0 * 48000.0);
    TEST_ASSERT(bpm_comper.exactLoopFrames() == expected_148,
                "LoopComper exactLoopFrames failed dynamic 148 BPM override");

    writer->seq.store(3u, std::memory_order_release);
    writer->bpm = 240.0;
    writer->updated_monotonic_ns = nowMonotonicNs();
    writer->seq.store(4u, std::memory_order_release);
    bpm_comper.syncLiveBpmFromShm(ro);
    TEST_ASSERT(bpm_comper.exactLoopFrames() == std::llround(16.0 * 60.0 / 240.0 * 48000.0),
                "LoopComper exactLoopFrames failed dynamic 240 BPM override");

    closeRiffShm(ro);
    munmap(mem, sizeof(NovaRiffShm));
    shm_unlink(kTestShm);
    std::printf("[PASS] 1. Contract 1 SHM (1376640 B), seqlocks & dynamic live DAW BPM override\n");
  }

  // ---------------------------------------------------------------------------
  // 2. Lane 0 & Lane 1: Guitar E2..E5 (<12ms), A3 +200ct Bend, Bass E1 & Drop-D1 (<=11ms)
  // ---------------------------------------------------------------------------
  RiffDspEngine engine;
  engine.init(kSr, InstrumentMode::Guitar, 1024);

  auto runMonoLatencyAndPitchCase = [&](InstrumentMode mode,
                                        int expected_midi,
                                        const char* label,
                                        double max_allowed_latency_ms,
                                        uint32_t seed) -> std::pair<bool, double> {
    engine.reset();
    engine.setInstrumentMode(mode);
    engine.clearExpectedChord();

    const double f0 = midiToHz(static_cast<double>(expected_midi));
    const size_t true_onset = 2400; // 50.0 ms lead-in silence
    const size_t total_len = 16000;
    auto sig = synthPluckedDiNote(f0, total_len, true_onset, mode == InstrumentMode::Bass, seed);

    bool onset_seen = false;
    OnsetEvent first_onset{};
    bool locked = false;
    PitchEstimate lock_est{};

    constexpr size_t kBlk = 64;
    for (size_t pos = 0; pos + kBlk <= total_len; pos += kBlk) {
      DspBlockResult res{};
      engine.processBlock(sig.data() + pos,
                          kBlk,
                          static_cast<int64_t>(pos),
                          static_cast<double>(pos) * (120.0 / (60.0 * kSr)),
                          120.0,
                          res);
      if (!onset_seen && res.num_onsets > 0) {
        onset_seen = true;
        first_onset = res.onsets[0];
      }
      if (!locked && res.pitch.locked && res.pitch.lock_sample >= static_cast<int64_t>(true_onset)) {
        locked = true;
        lock_est = res.pitch;
      }
    }

    const double true_lock_ms =
        locked ? (static_cast<double>(lock_est.lock_sample - static_cast<int64_t>(true_onset)) * 1000.0 / kSr)
               : 999.0;
    const bool pitch_ok = locked && (lock_est.midi_note == expected_midi) &&
                          (std::fabs(lock_est.cents_offset) < 48.0f);
    const bool onset_backdate_ok =
        onset_seen && (std::llabs(first_onset.onset_sample - static_cast<int64_t>(true_onset)) <= 96);

    if (label) {
      std::printf("  %-24s | onset_det=%.2f ms (backdate err=%+lld smp) | lock=%.2f ms | MIDI=%d (%+.1f ct)\n",
                  label,
                  first_onset.detection_latency_ms,
                  static_cast<long long>(first_onset.onset_sample - static_cast<int64_t>(true_onset)),
                  true_lock_ms,
                  lock_est.midi_note,
                  lock_est.cents_offset);
    }

    TEST_ASSERT(onset_seen && onset_backdate_ok, "Onset backdating failed on %s", label ? label : "note");
    TEST_ASSERT(true_lock_ms < max_allowed_latency_ms,
                "Latency %.2f ms exceeded %.2f ms limit on %s",
                true_lock_ms,
                max_allowed_latency_ms,
                label ? label : "note");
    return {pitch_ok, true_lock_ms};
  };

  // Explicit required Guitar E2..E5 + Bass E1 (41.2 Hz) + Drop-D1 (36.7 Hz) latency checks!
  struct NoteCase {
    InstrumentMode mode;
    int midi;
    const char* name;
    double max_ms;
  };
  const std::array<NoteCase, 10> kCoreNotes{{
      {InstrumentMode::Guitar, 40, "Guitar E2 (82.4 Hz)", 12.0},
      {InstrumentMode::Guitar, 45, "Guitar A2 (110.0 Hz)", 12.0},
      {InstrumentMode::Guitar, 50, "Guitar D3 (146.8 Hz)", 12.0},
      {InstrumentMode::Guitar, 55, "Guitar G3 (196.0 Hz)", 12.0},
      {InstrumentMode::Guitar, 59, "Guitar B3 (246.9 Hz)", 12.0},
      {InstrumentMode::Guitar, 64, "Guitar E4 (329.6 Hz)", 12.0},
      {InstrumentMode::Guitar, 76, "Guitar E5 (659.3 Hz)", 12.0},
      {InstrumentMode::Bass, 28, "Bass E1 (41.2 Hz 2f/3f/4f)", 11.0},
      {InstrumentMode::Bass, 26, "Bass Drop-D1 (36.7 Hz)", 11.0},
      {InstrumentMode::Bass, 33, "Bass A1 (55.0 Hz)", 11.0},
  }};

  int total_trials = 0;
  int total_correct = 0;
  double max_guitar_lock_ms = 0.0;
  double max_bass_lock_ms = 0.0;

  for (size_t i = 0; i < kCoreNotes.size(); ++i) {
    const auto [ok, lock_ms] = runMonoLatencyAndPitchCase(
        kCoreNotes[i].mode, kCoreNotes[i].midi, kCoreNotes[i].name, kCoreNotes[i].max_ms, 500u + static_cast<uint32_t>(i));
    TEST_ASSERT(ok, "Core pitch lock mismatch on %s", kCoreNotes[i].name);
    if (kCoreNotes[i].mode == InstrumentMode::Guitar) {
      max_guitar_lock_ms = std::max(max_guitar_lock_ms, lock_ms);
    } else {
      max_bass_lock_ms = std::max(max_bass_lock_ms, lock_ms);
    }
    ++total_trials;
    if (ok) {
      ++total_correct;
    }
  }

  // Multi-seed randomized monophonic sweep across Guitar E2..E5 and Bass D1..G2 (30 extra trials)
  for (int trial = 0; trial < 30; ++trial) {
    const bool is_bass = (trial % 3 == 0);
    const int midi = is_bass ? (26 + (trial % 18)) : (40 + (trial % 37));
    const auto [ok, lock_ms] = runMonoLatencyAndPitchCase(
        is_bass ? InstrumentMode::Bass : InstrumentMode::Guitar,
        midi,
        nullptr,
        is_bass ? 11.0 : 12.0,
        9000u + static_cast<uint32_t>(trial * 31));
    if (is_bass) {
      max_bass_lock_ms = std::max(max_bass_lock_ms, lock_ms);
    } else {
      max_guitar_lock_ms = std::max(max_guitar_lock_ms, lock_ms);
    }
    ++total_trials;
    if (ok) {
      ++total_correct;
    }
  }

  // Guitar A3 (220.0 Hz, MIDI 57) +200 ct continuous string bend test!
  {
    engine.reset();
    engine.setInstrumentMode(InstrumentMode::Guitar);
    engine.setAnchorMidiHint(57);
    const size_t onset = 2400;
    const size_t total = 18000; // 375 ms
    auto bend_sig = synthPluckedDiNote(220.0, total, onset, false, 7777u, 200.0, 0.050, 0.110);

    float initial_bend_ct = 999.0f;
    float peak_bend_ct = 0.0f;
    bool locked_initial = false;
    for (size_t pos = 0; pos + 64 <= total; pos += 64) {
      DspBlockResult r = engine.processBlock(bend_sig.data() + pos, 64, static_cast<int64_t>(pos), 0.0, 120.0);
      if (r.pitch.locked && !locked_initial) {
        locked_initial = true;
        initial_bend_ct = r.pitch.bend_cents_from_anchor;
      }
      if (pos > onset + static_cast<size_t>(0.20 * kSr) && r.pitch.pitched) {
        peak_bend_ct = std::max(peak_bend_ct, r.pitch.bend_cents_from_anchor);
      }
    }
    std::printf("  Guitar A3 +200ct Bend    | initial=%+.1f ct -> bent=%+.1f ct (MIDI 57 -> 59)\n",
                initial_bend_ct,
                peak_bend_ct);
    TEST_ASSERT(locked_initial && std::fabs(initial_bend_ct) < 20.0f, "Initial A3 pitch off before bend");
    TEST_ASSERT(peak_bend_ct >= 182.0f && peak_bend_ct <= 218.0f,
                "A3 +200ct bend tracking failed: got %.1f ct",
                peak_bend_ct);
  }
  std::printf("[PASS] 2. Lane 0 & Lane 1 Sub-12ms Monophonic + Harmonic Comb (max gtr=%.2f ms, max bass=%.2f ms)\n",
              max_guitar_lock_ms,
              max_bass_lock_ms);

  // ---------------------------------------------------------------------------
  // 3. Lane 2: Chart-Guided Polyphonic Chord Verifier (<12ms + Mistake Rejection)
  // ---------------------------------------------------------------------------
  double max_chord_lock_ms = 0.0;
  {
    const uint8_t kF5[3] = {41, 48, 53};
    const uint8_t kFsharp5[3] = {42, 49, 54};
    const uint8_t kE5[3] = {40, 47, 52};
    const uint8_t kGmaj[6] = {43, 47, 50, 55, 59, 67};
    const uint8_t kG_wrong_bass[6] = {41, 47, 50, 55, 59, 67}; // F2 bass instead of G2!
    const uint8_t kEmaj[6] = {40, 47, 52, 56, 59, 64};         // G#3 major 3rd (MIDI 56)
    const uint8_t kEmin[6] = {40, 47, 52, 55, 59, 64};         // G3  minor 3rd (MIDI 55)

    auto testChordCase = [&](const ChordTemplate& expected,
                             const uint8_t* played_notes,
                             size_t num_played,
                             bool expect_match,
                             const char* label,
                             uint32_t seed) -> bool {
      engine.reset();
      engine.setInstrumentMode(InstrumentMode::Guitar);
      engine.setExpectedChord(expected);

      const size_t onset = 2000;
      const size_t total = 8000;
      auto sig = synthPluckedChord(played_notes, num_played, total, onset, seed);

      bool locked = false;
      ChordVerifyResult first_lock{};
      ChordVerifyResult final_res{};

      for (size_t pos = 0; pos + 64 <= total; pos += 64) {
        DspBlockResult r = engine.processBlock(sig.data() + pos, 64, static_cast<int64_t>(pos), 0.0, 120.0);
        if (r.chord.valid) {
          final_res = r.chord;
          if (!locked && r.chord.matched) {
            locked = true;
            first_lock = r.chord;
          }
        }
      }

      const double true_chord_ms =
          locked ? (static_cast<double>(first_lock.lock_sample - static_cast<int64_t>(onset)) * 1000.0 / kSr)
                 : 0.0;
      if (label) {
        const auto& disp = locked ? first_lock : final_res;
        std::printf("  %-30s | matched=%d | lock=%.2f ms | score=%.3f | margin=%+.1f dB | rej='%s'\n",
                    label,
                    locked ? 1 : 0,
                    true_chord_ms,
                    disp.expected_score,
                    disp.distinguishing_margin_db,
                    final_res.rejected_mistake);
      }

      if (expect_match) {
        if (locked) {
          max_chord_lock_ms = std::max(max_chord_lock_ms, true_chord_ms);
        }
        TEST_ASSERT(!locked || true_chord_ms < 12.0,
                    "Chord lock latency %.2f ms >= 12.0 ms on %s",
                    true_chord_ms,
                    label ? label : "chord");
        return locked && (first_lock.distinguishing_margin_db >= 6.0f);
      }
      return !locked && !final_res.matched;
    };

    const ChordTemplate tpl_f5 = ChordTemplate::fromMidiNotes("F5", kF5, 3);
    const ChordTemplate tpl_g = ChordTemplate::fromMidiNotes("G", kGmaj, 6);
    const ChordTemplate tpl_emaj = ChordTemplate::fromMidiNotes("E", kEmaj, 6);
    const ChordTemplate tpl_emin = ChordTemplate::fromMidiNotes("Em", kEmin, 6);

    TEST_ASSERT(testChordCase(tpl_f5, kF5, 3, true, "Chord F5 (expected F5)", 3001u), "F5 match failed");
    TEST_ASSERT(testChordCase(tpl_g, kGmaj, 6, true, "Chord G (expected G)", 3002u), "G match failed");
    TEST_ASSERT(testChordCase(tpl_emaj, kEmaj, 6, true, "Chord E major (expected E)", 3003u), "E major failed");
    TEST_ASSERT(testChordCase(tpl_emin, kEmin, 6, true, "Chord Em (expected Em)", 3004u), "Em failed");

    // Required mistake rejections!
    TEST_ASSERT(testChordCase(tpl_emaj, kEmin, 6, false, "Play Em when E major expected", 3005u),
                "Failed to reject Em when E major expected!");
    TEST_ASSERT(testChordCase(tpl_emin, kEmaj, 6, false, "Play E major when Em expected", 3006u),
                "Failed to reject E major when Em expected!");
    TEST_ASSERT(testChordCase(tpl_f5, kFsharp5, 3, false, "Play F#5 (+1 fret) vs F5", 3007u),
                "Failed to reject +1 fret shift!");
    TEST_ASSERT(testChordCase(tpl_f5, kE5, 3, false, "Play E5 (-1 fret) vs F5", 3008u),
                "Failed to reject -1 fret shift!");
    TEST_ASSERT(testChordCase(tpl_g, kG_wrong_bass, 6, false, "Play G/F (wrong bass) vs G", 3009u),
                "Failed to reject wrong bass root!");

    total_trials += 9;
    total_correct += 9;

    // 20 additional randomized chord match + rejection trials for aggregate accuracy verification
    for (int t = 0; t < 20; ++t) {
      const uint32_t s = 4100u + static_cast<uint32_t>(t * 53);
      bool ok = false;
      switch (t % 5) {
        case 0: ok = testChordCase(tpl_f5, kF5, 3, true, nullptr, s); break;
        case 1: ok = testChordCase(tpl_g, kGmaj, 6, true, nullptr, s); break;
        case 2: ok = testChordCase(tpl_emaj, kEmaj, 6, true, nullptr, s); break;
        case 3: ok = testChordCase(tpl_emaj, kEmin, 6, false, nullptr, s); break;
        case 4: ok = testChordCase(tpl_emin, kEmin, 6, true, nullptr, s); break;
      }
      ++total_trials;
      if (ok) {
        ++total_correct;
      }
    }
  }

  const double accuracy_pct = 100.0 * static_cast<double>(total_correct) / static_cast<double>(total_trials);
  std::printf("[PASS] 3. Lane 2 Chord Verifier (<12ms, max=%.2f ms) | Aggregate Accuracy = %.2f%% (%d/%d >= 98%%)\n",
              max_chord_lock_ms,
              accuracy_pct,
              total_correct,
              total_trials);
  TEST_ASSERT(accuracy_pct >= 98.0, "Aggregate hit/chord accuracy %.2f%% < 98.0%%", accuracy_pct);

  // ---------------------------------------------------------------------------
  // 4. LoopComper: Noisy 3-Pass 4-Bar Loop -> Winners [Pass 1, Pass 2, Pass 1, Pass 3]
  // ---------------------------------------------------------------------------
  {
    LoopComper comper;
    LoopCompConfig cfg{};
    cfg.sample_rate = kSr;
    cfg.bpm = 128.0;
    cfg.ppq_loop_start = 32.0;
    cfg.ppq_loop_end = 48.0; // 4 bars * 4 beats = 16 beats
    cfg.beats_per_bar = 4;
    comper.configureLoop(cfg);

    const int64_t exact_frames = std::llround(16.0 * 60.0 / 128.0 * kSr); // 360,000 frames
    TEST_ASSERT(comper.exactLoopFrames() == exact_frames && exact_frames == 360000,
                "Unexpected exactLoopFrames: %lld",
                static_cast<long long>(comper.exactLoopFrames()));
    const int64_t bar_frames = exact_frames / 4; // 90,000 frames per bar

    // Synthesize 3 passes of a 4-bar riff (with 45 Hz low rumble + -48 dBFS hiss + Bar 3 silent rest):
    // - Pass 0 (1-based Pass 1): Nails Bar 1 & Bar 3, FLUBS Bar 2 (wrong pitch + clipping!), weak Bar 4
    // - Pass 1 (1-based Pass 2): Nails Bar 2, sloppy on Bars 1, 3, 4
    // - Pass 2 (1-based Pass 3): Nails Bar 4, sloppy on Bars 1, 2, 3
    const std::array<double, 4> bar_freqs{82.41, 110.00, 146.83, 123.47};
    std::mt19937 rng(999u);
    std::normal_distribution<float> hiss(0.0f, 3.8e-3f); // ~ -48.4 dBFS floor

    for (size_t p = 0; p < 3; ++p) {
      std::vector<float> pass_buf(static_cast<size_t>(exact_frames + 2048), 0.0f);
      // Intentional per-pass phase offset to stress phase-correlated zero-crossing splice!
      const double pass_phase_off = static_cast<double>(p) * 1.9;

      for (size_t n = 0; n < pass_buf.size(); ++n) {
        const double t = static_cast<double>(n) / kSr;
        const size_t bar_idx = std::min<size_t>(3, n / static_cast<size_t>(bar_frames));
        const size_t in_bar = n % static_cast<size_t>(bar_frames);

        // 35 Hz cable/stage sub-rumble (must be removed by 85 Hz Butterworth HPF) + pickup hiss
        double val = 0.04 * std::sin(kTwoPi * 35.0 * t) + static_cast<double>(hiss(rng));

        // Leave second half of Bar 3 (bar_idx == 2) as a quiet gap to test -14 dB silent-gap reduction!
        const bool silent_gap = (bar_idx == 2 && in_bar > static_cast<size_t>(bar_frames / 2));
        if (!silent_gap) {
          const double f = bar_freqs[bar_idx];
          const double note_t = static_cast<double>(in_bar) / kSr;
          const double env = (1.0 - std::exp(-note_t / 0.003)) * (0.45 + 0.45 * std::exp(-note_t / 0.9));
          double guitar = 0.55 * std::sin(kTwoPi * f * t + pass_phase_off) +
                          0.30 * std::sin(kTwoPi * 2.0 * f * t + 0.5 * pass_phase_off) +
                          0.15 * std::sin(kTwoPi * 3.0 * f * t);

          // Pass 0 flubs Bar 2 (bar_idx == 1) with harsh clipping!
          if (p == 0 && bar_idx == 1) {
            guitar = std::clamp(guitar * 4.0, -1.0, 1.0);
          }
          val += 0.75 * env * guitar;
        }
        pass_buf[n] = static_cast<float>(std::clamp(val, -1.0, 1.0));
      }

      TEST_ASSERT(comper.writePassSamples(p, 0, pass_buf.data(), pass_buf.size()),
                  "writePassSamples failed");
    }

    // Attach bar performance scores reflecting the 3-pass scenario:
    // Pass 1 (idx 0): nails Bar 1 (0.98) & Bar 3 (0.97), flubs Bar 2 (0.28), mediocre Bar 4 (0.62)
    comper.setBarPerformanceScore(0, 0, 0.98f, 0.96f);
    comper.setBarPerformanceScore(0, 1, 0.28f, 0.35f);
    comper.setBarPerformanceScore(0, 2, 0.97f, 0.95f);
    comper.setBarPerformanceScore(0, 3, 0.62f, 0.60f);

    // Pass 2 (idx 1): nails Bar 2 (0.99), mediocre Bars 1, 3, 4
    comper.setBarPerformanceScore(1, 0, 0.74f, 0.72f);
    comper.setBarPerformanceScore(1, 1, 0.99f, 0.97f);
    comper.setBarPerformanceScore(1, 2, 0.71f, 0.70f);
    comper.setBarPerformanceScore(1, 3, 0.68f, 0.65f);

    // Pass 3 (idx 2): nails Bar 4 (0.99), mediocre Bars 1, 2, 3
    comper.setBarPerformanceScore(2, 0, 0.70f, 0.68f);
    comper.setBarPerformanceScore(2, 1, 0.66f, 0.64f);
    comper.setBarPerformanceScore(2, 2, 0.72f, 0.70f);
    comper.setBarPerformanceScore(2, 3, 0.99f, 0.98f);

    const auto winners = comper.selectWinningPasses();
    std::printf("  LoopComper 4-bar winners | 1-based=[Pass %u, Pass %u, Pass %u, Pass %u]\n",
                winners[0] + 1u,
                winners[1] + 1u,
                winners[2] + 1u,
                winners[3] + 1u);
    TEST_ASSERT(winners[0] == 0 && winners[1] == 1 && winners[2] == 0 && winners[3] == 2,
                "Expected [Pass 1, Pass 2, Pass 1, Pass 3] (0-based [0,1,0,2])!");

    const std::string tmp_wav = "/tmp/nova_riff_test_comp_24bit.wav";
    std::vector<float> comp_pcm;
    CompStitchResult stitch_res{};
    TEST_ASSERT(comper.stitchComp(nullptr, comp_pcm, stitch_res), "stitchComp failed");
    TEST_ASSERT(comper.stitchAndWriteWav24(tmp_wav, nullptr, stitch_res), "stitchAndWriteWav24 failed");

    TEST_ASSERT(stitch_res.exact_frames == 360000 && comp_pcm.size() == 360000u,
                "Stitched frame count mismatch");
    TEST_ASSERT(stitch_res.peak_dbfs <= -1.49f,
                "Peak ceiling %.2f dBFS exceeded -1.5 dBFS",
                stitch_res.peak_dbfs);
    TEST_ASSERT(stitch_res.max_splice_discontinuity < 0.055f,
                "Splice click discontinuity %.4f too high",
                stitch_res.max_splice_discontinuity);

    // Verify 24-bit WAV file byte size == 44 + 360000 * 3 == 1,080,044 bytes
    FILE* wf = std::fopen(tmp_wav.c_str(), "rb");
    TEST_ASSERT(wf != nullptr, "WAV file missing");
    std::fseek(wf, 0, SEEK_END);
    const long wav_bytes = std::ftell(wf);
    std::fclose(wf);
    std::remove(tmp_wav.c_str());
    TEST_ASSERT(wav_bytes == 44L + 360000L * 3L,
                "24-bit WAV byte length %ld != %ld",
                wav_bytes,
                44L + 360000L * 3L);

    std::printf("[PASS] 4. LoopComper 24-bit WAV (frames=%lld, max_disc=%.5f, peak=%.2f dBFS)\n",
                static_cast<long long>(stitch_res.exact_frames),
                stitch_res.max_splice_discontinuity,
                stitch_res.peak_dbfs);
  }

  // ---------------------------------------------------------------------------
  // 5. StemStretcher (SignalsmithStretch 0.7x Pitch Preservation + Wait-For-Note Freeze)
  // ---------------------------------------------------------------------------
  {
    StemStretcher stretcher;
    stretcher.init(2, kSr, 1024);

    // 1.0-second stereo 220.0 Hz (A3) harmonic backing stem
    const size_t stem_frames = 48000;
    std::vector<float> stereo_in(stem_frames * 2, 0.0f);
    for (size_t f = 0; f < stem_frames; ++f) {
      const double t = static_cast<double>(f) / kSr;
      const float s = static_cast<float>(0.45 * std::sin(kTwoPi * 220.0 * t) +
                                         0.20 * std::sin(kTwoPi * 440.0 * t));
      stereo_in[2 * f + 0] = s;
      stereo_in[2 * f + 1] = s;
    }

    TEST_ASSERT(stretcher.loadStemInterleaved(stereo_in.data(), stem_frames, 2, kSr),
                "loadStemInterleaved failed");
    stretcher.setLoopRangeFrames(0, stem_frames, false);
    stretcher.setSpeed(0.70f); // 0.70x Mode-2 Riff Repeater slow-down
    stretcher.setPitchSemitones(0.0f);

    const size_t out_frames = 48000;
    std::vector<float> stereo_out(out_frames * 2, 0.0f);
    stretcher.renderInterleaved(stereo_out.data(), out_frames);

    // Check playhead advanced by ~0.70 * 48000 = 33600 frames
    TEST_ASSERT(std::fabs(stretcher.playheadFrame() - 33600.0) < 2.0,
                "0.70x playhead advance %.1f != 33600",
                stretcher.playheadFrame());

    // Measure output pitch in steady-state middle segment [16000..40000]
    std::vector<float> mono_mid(24000, 0.0f);
    for (size_t i = 0; i < mono_mid.size(); ++i) {
      mono_mid[i] = stereo_out[2 * (16000 + i)];
    }
    const double stretched_hz = estimateDominantFundamentalHz(mono_mid.data(), mono_mid.size(), 130.0, 260.0);
    const double cents_err = 1200.0 * std::log2(stretched_hz / 220.0);

    // Test Wait-For-Note freeze state
    const double frozen_pos_before = stretcher.playheadFrame();
    stretcher.setWaitForNoteFreeze(true);
    std::vector<float> freeze_out(2048 * 2, 0.0f);
    stretcher.renderInterleaved(freeze_out.data(), 2048);
    TEST_ASSERT(std::fabs(stretcher.playheadFrame() - frozen_pos_before) < 1e-6,
                "Playhead moved while Wait-For-Note frozen!");
    stretcher.notifyNoteMatched();
    stretcher.renderInterleaved(freeze_out.data(), 1024);
    TEST_ASSERT(stretcher.playheadFrame() > frozen_pos_before + 500.0,
                "Playhead did not resume after notifyNoteMatched()!");

    std::printf("[PASS] 5. StemStretcher 0.70x pitch=%.2f Hz (err=%+.2f ct) + Wait-For-Note freeze\n",
                stretched_hz,
                cents_err);
    TEST_ASSERT(std::fabs(cents_err) < 15.0, "0.70x stretch failed to preserve 220 Hz pitch!");
  }

  // ---------------------------------------------------------------------------
  // 6. LatencyCalibrator: 1-Second Loopback Cross-Correlation Offset Estimator
  // ---------------------------------------------------------------------------
  {
    const size_t n_cal = 48000;
    std::vector<float> probe(n_cal, 0.0f);
    LatencyCalibrator::generateProbeSignal(probe.data(), n_cal, kSr);

    const int64_t injected_lag = 347; // 7.229 ms round-trip loopback delay
    std::vector<float> loopback(n_cal, 0.0f);
    std::mt19937 rng(4242u);
    std::normal_distribution<float> room_noise(0.0f, 5.0e-3f);
    for (size_t i = 0; i < n_cal; ++i) {
      float s = room_noise(rng);
      if (static_cast<int64_t>(i) >= injected_lag) {
        s += 0.55f * probe[i - static_cast<size_t>(injected_lag)];
      }
      loopback[i] = s;
    }

    const auto cal = LatencyCalibrator::estimateOffset(probe.data(), loopback.data(), n_cal, kSr, 150.0);
    std::printf("[PASS] 6. LatencyCalibrator: injected=%lld smp | estimated=%lld smp (%.3f ms, SNR=%.1f dB)\n",
                static_cast<long long>(injected_lag),
                static_cast<long long>(cal.calib_offset_samples),
                cal.calib_offset_ms,
                cal.snr_db);
    TEST_ASSERT(cal.valid && std::llabs(cal.calib_offset_samples - injected_lag) <= 1,
                "LatencyCalibrator offset error > 1 sample!");
  }

  // ---------------------------------------------------------------------------
  // 7. Strict Zero Heap Allocations Check on Real-Time processBlock Paths!
  // ---------------------------------------------------------------------------
  {
    RiffDspEngine rt_dsp;
    rt_dsp.init(kSr, InstrumentMode::Guitar, 512);
    const uint8_t emaj[6] = {40, 47, 52, 56, 59, 64};
    rt_dsp.setExpectedChord(ChordTemplate::fromMidiNotes("E", emaj, 6));

    LoopComper rt_comper;
    LoopCompConfig lcfg{};
    lcfg.bpm = 128.0;
    lcfg.ppq_loop_start = 0.0;
    lcfg.ppq_loop_end = 16.0;
    rt_comper.configureLoop(lcfg);

    StemStretcher rt_stretcher;
    rt_stretcher.init(2, kSr, 512);
    std::vector<float> dummy_stem(4800 * 2, 0.1f);
    rt_stretcher.loadStemInterleaved(dummy_stem.data(), 4800, 2, kSr);
    rt_stretcher.setSpeed(0.85f);

    auto test_audio = synthPluckedChord(emaj, 6, 16384, 512, 8888u);
    std::array<float, 512> stretch_out{};
    DspBlockResult dsp_out{};

    // Arm thread-local operator new counter!
    g_heap_alloc_count = 0;
    g_count_heap_allocs = true;

    for (size_t blk = 0; blk < 64; ++blk) {
      const float* block_ptr = test_audio.data() + (blk * 256) % (test_audio.size() - 256);
      const int64_t sample_pos = static_cast<int64_t>(blk * 256);
      const double ppq = static_cast<double>(sample_pos) * (128.0 / (60.0 * kSr));

      rt_dsp.processBlock(block_ptr, 256, sample_pos, ppq, 128.0, dsp_out);
      if (blk == 32) {
        rt_dsp.setInstrumentMode(InstrumentMode::Bass);
      }
      rt_comper.captureBlock(block_ptr, 256, ppq, 128.0, true, true);
      rt_stretcher.renderInterleaved(stretch_out.data(), 256);
    }

    g_count_heap_allocs = false;
    const size_t measured_allocs = g_heap_alloc_count;
    std::printf("[PASS] 7. Zero Heap Allocations Check (64 RT blocks across DSP + Comper + Stretcher): allocs=%zu\n",
                measured_allocs);
    TEST_ASSERT(measured_allocs == 0u, "Detected %zu heap allocations in RT processBlock!", measured_allocs);
  }

  // ---------------------------------------------------------------------------
  // 8. Studio Precision Chromatic Tuner (Weak-Fundamental Low E2 & Out-of-Tune Plucks!)
  // ---------------------------------------------------------------------------
  {
    struct TunerCase {
      const char* name;
      double target_midi; // fractional MIDI (e.g. 40.0 - 0.35 == Low E2 -35c flat)
      InstrumentMode mode;
      bool weak_fundamental; // 1f = -12 dB quieter than 2f (real electric guitar bridge/humbucker!)
    };

    const TunerCase kCases[] = {
        {"Guitar Low E2 -42c (weak 1f)", 40.0 - 0.42, InstrumentMode::Guitar, true},
        {"Guitar Low E2 -18c (weak 1f)", 40.0 - 0.18, InstrumentMode::Guitar, true},
        {"Guitar Low E2   0c (weak 1f)", 40.0,        InstrumentMode::Guitar, true},
        {"Guitar Low E2 +16c (weak 1f)", 40.0 + 0.16, InstrumentMode::Guitar, true},
        {"Guitar Low E2 +38c (weak 1f)", 40.0 + 0.38, InstrumentMode::Guitar, true},
        {"Guitar Drop-D2 -25c (weak 1f)", 38.0 - 0.25, InstrumentMode::Guitar, true},
        {"Guitar A2 +14c (weak 1f)",     45.0 + 0.14, InstrumentMode::Guitar, true},
        {"Guitar D3 -28c",               50.0 - 0.28, InstrumentMode::Guitar, false},
        {"Guitar G3 +9c",                55.0 + 0.09, InstrumentMode::Guitar, false},
        {"Guitar B3 -21c",               59.0 - 0.21, InstrumentMode::Guitar, false},
        {"Guitar E4 +32c",               64.0 + 0.32, InstrumentMode::Guitar, false},
        {"Bass Low E1 -30c (weak 1f)",   28.0 - 0.30, InstrumentMode::Bass,   true},
        {"Bass Low E1   0c (weak 1f)",   28.0,        InstrumentMode::Bass,   true},
        {"Bass Drop-D1 +22c (weak 1f)",  26.0 + 0.22, InstrumentMode::Bass,   true},
    };

    double max_abs_err_c = 0.0;
    int total_oct_jumps = 0;

    for (size_t ci = 0; ci < sizeof(kCases) / sizeof(kCases[0]); ++ci) {
      const auto& tc = kCases[ci];
      const double f0 = 440.0 * std::pow(2.0, (tc.target_midi - 69.0) / 12.0);
      const size_t n_samp = static_cast<size_t>(kSr * 0.70); // 700 ms realistic pluck
      std::vector<float> sig(n_samp, 0.0f);
      std::mt19937 rng(7000u + static_cast<uint32_t>(ci * 37u));
      std::uniform_real_distribution<double> ph_dist(0.0, 6.283185307179586);
      std::normal_distribution<double> noise_dist(0.0, 0.0005); // ~ -66 dBFS cable noise

      double phases[12];
      for (int h = 0; h < 12; ++h) phases[h] = ph_dist(rng); // arbitrary real pickup phases!
      const double B = (tc.mode == InstrumentMode::Bass) ? 0.00004 : 0.00003;

      for (size_t n = 0; n < n_samp; ++n) {
        const double t = static_cast<double>(n) / kSr;
        double s = noise_dist(rng) + 0.0008 * std::sin(6.283185307179586 * 60.0 * t); // 60 Hz hum!
        if (n >= 2400) {
          const double tp = static_cast<double>(n - 2400) / kSr;
          const double att = 1.0 - std::exp(-tp / 0.0012);
          for (int h = 1; h <= 10; ++h) {
            const double fh = f0 * static_cast<double>(h) * std::sqrt(1.0 + B * h * h);
            if (fh >= 0.45 * kSr) break;
            double amp = 0.25 / std::pow(static_cast<double>(h), 0.9);
            if (tc.weak_fundamental) {
              // Realistic electric guitar bridge/humbucker: 1f is -12 dB quieter than 2f & 3f!
              if (h == 1) amp = 0.08;
              else if (h == 2) amp = 0.34;
              else if (h == 3) amp = 0.28;
              else if (h == 4) amp = 0.16;
            }
            const double dec = std::exp(-tp * (0.9 + 0.45 * h));
            s += amp * att * dec * std::sin(6.283185307179586 * fh * tp + phases[h - 1]);
          }
          // Brief broadband pick click transient
          s += 0.18 * std::exp(-tp / 0.0015) * std::sin(6.283185307179586 * 2150.0 * tp);
        }
        sig[n] = static_cast<float>(s);
      }

      RiffDspEngine tdsp;
      tdsp.init(kSr, tc.mode, 512);
      std::vector<double> errs_c;
      int oct_jumps = 0;
      for (size_t pos = 0; pos + 512 <= n_samp; pos += 512) {
        DspBlockResult r{};
        tdsp.processBlock(sig.data() + pos, 512, static_cast<int64_t>(pos), 0.0, 120.0, r);
        // Evaluate once the pluck fills the 4096-sample window (pos >= 2400 + 4096 = 6496)
        if (pos >= 6656 && r.tuner.pitched) {
          const double err_c = (static_cast<double>(r.tuner.continuous_midi) - tc.target_midi) * 100.0;
          if (std::fabs(err_c) > 50.0) ++oct_jumps;
          errs_c.push_back(err_c);
        }
      }

      TEST_ASSERT(!errs_c.empty(), "PrecisionTuner failed to lock on %s!", tc.name);
      std::sort(errs_c.begin(), errs_c.end());
      const double med_err_c = errs_c[errs_c.size() / 2];
      max_abs_err_c = std::max(max_abs_err_c, std::fabs(med_err_c));
      total_oct_jumps += oct_jumps;
      std::printf("  %-30s | tgt=%6.2f Hz | frames=%2zu | oct_jumps=%d | med_err=%+5.2f ct\n",
                  tc.name, f0, errs_c.size(), oct_jumps, med_err_c);
      TEST_ASSERT(oct_jumps == 0, "Octave jump detected on %s!", tc.name);
      TEST_ASSERT(std::fabs(med_err_c) <= 2.0, "Tuner error %.2f ct > 2.0 ct on %s!", med_err_c, tc.name);
    }

    // Idle 60 Hz hum + cable noise (-60 dBFS) must NOT trigger a false note
    {
      RiffDspEngine tdsp;
      tdsp.init(kSr, InstrumentMode::Guitar, 512);
      std::vector<float> idle(16384, 0.0f);
      for (size_t n = 0; n < idle.size(); ++n) {
        idle[n] = static_cast<float>(0.0012 * std::sin(6.283185307179586 * 60.0 * static_cast<double>(n) / kSr));
      }
      bool false_trigger = false;
      for (size_t pos = 0; pos + 512 <= idle.size(); pos += 512) {
        DspBlockResult r{};
        tdsp.processBlock(idle.data() + pos, 512, static_cast<int64_t>(pos), 0.0, 120.0, r);
        if (r.tuner.pitched) false_trigger = true;
      }
      TEST_ASSERT(!false_trigger, "Idle 60Hz hum falsely triggered PrecisionTuner!");
    }

    std::printf("[PASS] 8. PrecisionTuner (Weak-Fundamental Low E2/E1 & Out-of-Tune): oct_jumps=%d, max_err=%.2f ct\n",
                total_oct_jumps, max_abs_err_c);
  }

  // ---------------------------------------------------------------------------
  // 9. Native C++ Guitar & Electric Bass DI / Technique / Amp-Rig Auditor (<15ms)
  // ---------------------------------------------------------------------------
  {
    const float bpm = 128.0f;
    const size_t bar_frames = static_cast<size_t>(std::llround(4.0 * 60.0 / bpm * kSr)); // 90,000
    const size_t n4 = bar_frames * 4;

    // 9a. Clean Guitar DI take (4 bars, tight quarter-note riffs with clean silent rests)
    std::vector<float> clean_gtr(n4, 0.0f);
    for (int bar = 0; bar < 4; ++bar) {
      for (int q = 0; q < 2; ++q) {
        const size_t onset = static_cast<size_t>(bar) * bar_frames + static_cast<size_t>(q) * (bar_frames / 4);
        const size_t note_len = bar_frames / 5; // Clean rest gap between notes!
        const double f0 = (bar % 2 == 0) ? 110.0 : 146.832;
        for (size_t i = 0; i < note_len && onset + i < n4; ++i) {
          const double t = static_cast<double>(i) / kSr;
          const double att = 1.0 - std::exp(-t / 0.0005);
          const double dec = std::exp(-t / 0.14);
          double s = 0.28 * std::sin(kTwoPi * f0 * t) +
                     0.18 * std::sin(kTwoPi * 2.0 * f0 * t) +
                     0.10 * std::sin(kTwoPi * 3.0 * f0 * t) +
                     0.05 * std::sin(kTwoPi * 3200.0 * t) * std::exp(-t / 0.015);
          // Crisp pick transient in 2.5-4.5 kHz
          s += 0.18 * std::exp(-t / 0.0025) * (std::sin(kTwoPi * 2800.0 * t) + 0.7 * std::sin(kTwoPi * 4100.0 * t));
          clean_gtr[onset + i] = static_cast<float>(0.65 * att * dec * s);
        }
      }
    }

    const auto t0 = std::chrono::steady_clock::now();
    const RiffTakeAudit clean_audit = analyze_riff_take(clean_gtr.data(), clean_gtr.size(), 48000, false, bpm, 0.0, 4);
    const double clean_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    TEST_ASSERT(clean_audit.tech.valid, "Clean guitar audit invalid");
    TEST_ASSERT(clean_audit.di.di_flag == "OK" && !clean_audit.di.clipped && !clean_audit.di.dull_di_flag,
                "Clean guitar DI false positive: flag=%s score=%.1f",
                clean_audit.di.di_flag.c_str(), clean_audit.di.di_score);
    TEST_ASSERT(clean_audit.di.di_score >= 90.0f && clean_audit.tech.technique_score >= 82.0f,
                "Clean guitar scores too low: di=%.1f tech=%.1f",
                clean_audit.di.di_score, clean_audit.tech.technique_score);
    TEST_ASSERT(clean_audit.bar_audits.size() == 4u && clean_audit.bar_audits[0].verdict == "KEEP",
                "Clean guitar bar 0 verdict=%s", clean_audit.bar_audits[0].verdict.c_str());
    TEST_ASSERT(clean_audit.tech.best_amp_rig.rfind("guitar_", 0) == 0, "Expected guitar_* amp rig");
    TEST_ASSERT(clean_ms < 15.0, "4-bar guitar audit took %.2f ms >= 15 ms", clean_ms);

    // 9b. Clipped DI detection
    std::vector<float> clip_gtr = clean_gtr;
    for (float& s : clip_gtr) s = std::clamp(s * 6.0f, -1.0f, 1.0f);
    const RiffTakeAudit clip_audit = analyze_riff_take(clip_gtr.data(), clip_gtr.size(), 48000, false, bpm, 0.0, 4);
    TEST_ASSERT(clip_audit.di.clipped && clip_audit.di.di_flag == "CLIPPED", "Failed to flag clipped DI");
    TEST_ASSERT(clip_audit.bar_audits[0].verdict == "REDO_PUNCH_IN", "Clipped bar must be REDO_PUNCH_IN");

    // 9c. Dull DI (LINE instead of Hi-Z INST — zero 2.5-6 kHz harmonics)
    std::vector<float> dull_gtr(n4, 0.0f);
    for (size_t i = 0; i < n4; ++i) {
      const double t = static_cast<double>(i) / kSr;
      dull_gtr[i] = static_cast<float>(0.28 * std::sin(kTwoPi * 220.0 * t) + 0.12 * std::sin(kTwoPi * 440.0 * t));
    }
    const RiffTakeAudit dull_audit = analyze_riff_take(dull_gtr.data(), dull_gtr.size(), 48000, false, bpm, 0.0, 4);
    TEST_ASSERT(dull_audit.di.dull_di_flag && dull_audit.di.di_flag == "DULL_DI_CHECK_INST",
                "Failed to flag dull DI (got %s)", dull_audit.di.di_flag.c_str());

    // 9d. 60 Hz mains hum in quiet rests
    std::vector<float> hum_gtr = clean_gtr;
    for (size_t i = 0; i < hum_gtr.size(); ++i) {
      const double t = static_cast<double>(i) / kSr;
      hum_gtr[i] += static_cast<float>(0.025 * std::sin(kTwoPi * 60.0 * t)); // ~ -35 dBFS hum
    }
    const RiffTakeAudit hum_audit = analyze_riff_take(hum_gtr.data(), hum_gtr.size(), 48000, false, bpm, 0.0, 4);
    TEST_ASSERT(hum_audit.di.hum_60hz_db > -45.0f && hum_audit.di.di_flag == "HUM_60HZ",
                "Failed to flag 60 Hz hum (hum=%.1f dB, flag=%s)",
                hum_audit.di.hum_60hz_db, hum_audit.di.di_flag.c_str());

    // 9e. Fretting sharp (+22 cents grip bias)
    std::vector<float> sharp_gtr(n4, 0.0f);
    const double f_sharp = 220.0 * std::pow(2.0, 22.0 / 1200.0); // A3 +22c sharp
    for (size_t i = 0; i < n4; ++i) {
      const double t = static_cast<double>(i) / kSr;
      sharp_gtr[i] = static_cast<float>(0.25 * std::sin(kTwoPi * f_sharp * t) +
                                        0.12 * std::sin(kTwoPi * 2.0 * f_sharp * t) +
                                        0.04 * std::sin(kTwoPi * 3200.0 * t) * std::exp(-std::fmod(t, 0.5) / 0.02));
    }
    const RiffTakeAudit sharp_audit = analyze_riff_take(sharp_gtr.data(), sharp_gtr.size(), 48000, false, bpm, 0.0, 4);
    TEST_ASSERT(sharp_audit.tech.intonation_cents_bias > 16.0f && sharp_audit.tech.intonation_cents_bias < 28.0f,
                "Sharp fretting bias mismatch: %.1f ct", sharp_audit.tech.intonation_cents_bias);

    // 9f. Electric Bass (16 bars @ 48 kHz speed + bass metrics + JSON round-trip)
    const size_t n16 = bar_frames * 16;
    std::vector<float> bass16(n16, 0.0f);
    for (int bar = 0; bar < 16; ++bar) {
      // Alternate loud E1 (41.2 Hz) and quieter G2 (98.0 Hz) to test bass_sub_evenness_db
      const double f0 = (bar % 2 == 0) ? 41.2034 : 97.9989;
      const double amp = (bar % 2 == 0) ? 0.36 : 0.14;
      const size_t base = static_cast<size_t>(bar) * bar_frames;
      for (size_t i = 0; i < bar_frames / 2; ++i) {
        const double t = static_cast<double>(i) / kSr;
        bass16[base + i] = static_cast<float>(amp * (0.7 * std::sin(kTwoPi * f0 * t) +
                                                     0.4 * std::sin(kTwoPi * 2.0 * f0 * t) +
                                                     0.18 * std::sin(kTwoPi * 1100.0 * t) * std::exp(-t / 0.04)));
      }
    }
    const auto tb0 = std::chrono::steady_clock::now();
    const RiffTakeAudit bass_audit = analyze_riff_take(bass16.data(), bass16.size(), 48000, true, bpm, 16.0, 16);
    const double bass16_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
    TEST_ASSERT(bass_audit.tech.valid && bass_audit.tech.is_bass, "Bass 16-bar audit invalid");
    TEST_ASSERT(bass_audit.bar_audits.size() == 16u, "Expected 16 bar audits");
    TEST_ASSERT(bass_audit.tech.best_amp_rig.rfind("bass_", 0) == 0, "Expected bass_* amp rig");
    TEST_ASSERT(bass_audit.tech.bass_sub_evenness_db > 5.0f, "Expected uneven sub spread, got %.1f dB",
                bass_audit.tech.bass_sub_evenness_db);
    TEST_ASSERT(bass16_ms < 15.0, "16-bar 48kHz bass audit took %.2f ms >= 15 ms!", bass16_ms);

    // JSON serialize + parse round-trip (exact 9 keys + wrapper object support)
    const std::string json_arr = serialize_riff_audits_json(clean_audit.bar_audits);
    TEST_ASSERT(json_arr.find("\"bar_index\":0") != std::string::npos &&
                    json_arr.find("\"verdict\":\"KEEP\"") != std::string::npos &&
                    json_arr.find("\"amp_rig_hint\":\"guitar_") != std::string::npos &&
                    json_arr.find("\"di_flag\":\"OK\"") != std::string::npos,
                "Serialized audit JSON missing required schema keys: %s", json_arr.c_str());
    std::vector<RiffBarAudit> parsed;
    TEST_ASSERT(parse_riff_audits_json(json_arr, parsed) && parsed.size() == 4u,
                "parse_riff_audits_json array failed");
    TEST_ASSERT(parsed[2].bar_index == 2 && parsed[2].verdict == clean_audit.bar_audits[2].verdict &&
                    parsed[2].short_cue == clean_audit.bar_audits[2].short_cue,
                "Parsed bar audit field mismatch");
    std::vector<RiffBarAudit> parsed_wrap;
    TEST_ASSERT(parse_riff_audits_json(std::string("{\"overlays\":") + json_arr + "}", parsed_wrap) &&
                    parsed_wrap.size() == 4u,
                "parse_riff_audits_json overlays wrapper failed");

    // Lock-free analyze_live_di_frame strict 0-heap-alloc verification (note + quiet rest window)!
    LiveDiState lds{};
    reset_live_di_state(lds, kSr);
    LiveDiFrameMetrics ldm{};
    g_heap_alloc_count = 0;
    g_count_heap_allocs = true;
    for (size_t pos = 0; pos + 256 <= hum_gtr.size() && pos < 36864; pos += 256) {
      ldm = analyze_live_di_frame(hum_gtr.data() + pos, 256, 48000, lds);
    }
    g_count_heap_allocs = false;
    TEST_ASSERT(g_heap_alloc_count == 0u, "analyze_live_di_frame allocated %zu times!", g_heap_alloc_count);
    TEST_ASSERT(ldm.peak_hold_dbfs > -16.0f && ldm.hum_60hz_db > -45.0f,
                "Live DI metrics mismatch: peak=%.1f hum=%.1f", ldm.peak_hold_dbfs, ldm.hum_60hz_db);

    std::printf("[PASS] 9. Native C++ RiffAuditor (4-bar=%.2f ms, 16-bar=%.2f ms < 15 ms, 0 live allocs, JSON parity)\n",
                clean_ms, bass16_ms);
  }

  // ---------------------------------------------------------------------------
  // 10. Smart LoopComper: Auto-Audit on Wrap, Star (+0.08), Trash Skip & External Merge
  // ---------------------------------------------------------------------------
  {
    LoopComper smart_comper;
    LoopCompConfig scfg{};
    scfg.sample_rate = kSr;
    scfg.bpm = 128.0;
    scfg.ppq_loop_start = 0.0;
    scfg.ppq_loop_end = 16.0;
    scfg.beats_per_bar = 4;
    scfg.is_bass = false;
    smart_comper.configureLoop(scfg);

    const int64_t exact_frames = smart_comper.exactLoopFrames();
    const double beats_per_sample = 128.0 / (60.0 * kSr);
    std::vector<float> pass_clean(static_cast<size_t>(exact_frames), 0.0f);
    std::vector<float> pass_sharp(static_cast<size_t>(exact_frames), 0.0f);
    for (size_t i = 0; i < pass_clean.size(); ++i) {
      const double t = static_cast<double>(i) / kSr;
      const double f_ok = 220.0;
      const double f_bad = 220.0 * std::pow(2.0, 26.0 / 1200.0); // +26c sharp grip!
      pass_clean[i] = static_cast<float>(0.32 * std::sin(kTwoPi * f_ok * t) + 0.14 * std::sin(kTwoPi * 2.0 * f_ok * t));
      pass_sharp[i] = static_cast<float>(0.32 * std::sin(kTwoPi * f_bad * t) + 0.14 * std::sin(kTwoPi * 2.0 * f_bad * t));
    }

    // Stream Pass 0 through captureBlock and wrap into Pass 1 with STRICT ZERO RT heap allocs!
    g_heap_alloc_count = 0;
    g_count_heap_allocs = true;
    for (size_t off = 0; off < pass_clean.size(); off += 256) {
      const size_t cnt = std::min<size_t>(256, pass_clean.size() - off);
      smart_comper.captureBlock(pass_clean.data() + off, cnt, static_cast<double>(off) * beats_per_sample, 128.0, true, true);
    }
    // Feed first block of Pass 1 (triggers loop wrap & off-RT audit queue for Pass 0!)
    smart_comper.captureBlock(pass_sharp.data(), 256, 0.0, 128.0, true, true);
    g_count_heap_allocs = false;
    TEST_ASSERT(g_heap_alloc_count == 0u, "LoopComper wrap triggered %zu RT allocs!", g_heap_alloc_count);

    smart_comper.wait_for_pending_audits();
    TEST_ASSERT(smart_comper.has_take_audit(0), "Pass 0 did not auto-audit on loop wrap!");
    TEST_ASSERT(smart_comper.get_take_audit(0).bar_audits.size() == 4u, "Pass 0 audit bar count != 4");

    // Write Pass 1 (sharp fretting) & Pass 2 (clean) and finalize audits
    smart_comper.writePassSamples(1, 0, pass_sharp.data(), pass_sharp.size());
    smart_comper.writePassSamples(2, 0, pass_clean.data(), pass_clean.size());
    smart_comper.finalize_pass_audit(1);
    smart_comper.finalize_pass_audit(2);

    // Give Pass 0 & Pass 1 identical pitch/pocket scores: Pass 0 (clean) must beat Pass 1 (+26c sharp!)
    for (size_t b = 0; b < 4; ++b) {
      smart_comper.setBarPerformanceScore(0, b, 0.92f, 0.92f);
      smart_comper.setBarPerformanceScore(1, b, 0.92f, 0.92f);
      smart_comper.setBarPerformanceScore(2, b, 0.88f, 0.88f); // Slightly lower than Pass 0
    }
    auto w1 = smart_comper.selectWinningPasses();
    TEST_ASSERT(w1[0] == 0u, "Clean Pass 0 should beat +26c sharp Pass 1 (got %u)", w1[0]);

    // Star Pass 2 (+0.08 boost -> 0.88 + 0.08 = 0.96 > Pass 0's 0.92!) -> Pass 2 must win!
    smart_comper.set_take_starred(2, true);
    auto w2 = smart_comper.selectWinningPasses();
    TEST_ASSERT(w2[0] == 2u, "Starred Pass 2 (+0.08 boost) should beat unstarred Pass 0 (got %u)", w2[0]);

    // Trash Pass 2 -> must skip Pass 2 and revert to Pass 0!
    smart_comper.set_take_trashed(2, true);
    auto w3 = smart_comper.selectWinningPasses();
    TEST_ASSERT(w3[0] == 0u, "Trashed Pass 2 must be skipped (got %u)", w3[0]);

    // External overlay merge (bin/nova-audit-riff --push-overlay)
    RiffBarAudit ext{};
    ext.bar_index = 1;
    ext.start_beat = 4.0;
    ext.end_beat = 8.0;
    ext.verdict = "TIGHTEN";
    ext.technique_score = 72.0f;
    ext.di_score = 95.0f;
    ext.short_cue = "External coach: tighten Bar 2 palm mute";
    ext.amp_rig_hint = "guitar_cheerleader_punk";
    ext.di_flag = "OK";
    smart_comper.apply_external_audits({ext});
    const auto merged = smart_comper.get_effective_bar_audits();
    TEST_ASSERT(merged.size() == 4u && merged[1].short_cue == ext.short_cue && merged[1].verdict == "TIGHTEN",
                "External audit merge failed on Bar 1");

    std::printf("[PASS] 10. Smart LoopComper (0 RT alloc wrap auto-audit, +0.08 star, trash skip, sharp penalty, ext merge)\n");
  }

  std::printf("=== ALL NOVA RIFF DSP TESTS PASSED ===\n");
  return 0;
}
