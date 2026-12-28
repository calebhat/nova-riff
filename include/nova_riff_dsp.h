/*
 * MIT License
 *
 * Copyright (c) 2026 Caleb Hattingh / NOVA Open Studio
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

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace nova_riff {

struct NovaRiffShm;

// Converts a beat error (detected_onset_ppq - expected_beat) into milliseconds using the
// effective live BPM (live NovaRiffShm::bpm when active, overriding static chart bpm).
inline double beatOffsetToMs(double beat_offset, double effective_bpm) noexcept {
  const double safe_bpm = (effective_bpm > 1.0) ? effective_bpm : 120.0;
  return beat_offset * (60000.0 / safe_bpm);
}

enum class InstrumentMode : uint8_t {
  Guitar = 0, // 70..1400 Hz (E2..E6 + Drop-D2)
  Bass = 1    // 34..550 Hz  (Drop-D1 / E1 .. C5)
};

// Lane 0: Sub-3ms Transient Onset Detection Event
struct OnsetEvent {
  bool triggered = false;
  int64_t raw_sample = -1;       // Sample index where onset detector fired
  int64_t attack_sample = -1;    // Estimated physical pluck start before calibration
  int64_t onset_sample = -1;     // Calibrated onset (attack_sample - calib_offset_samples)
  double onset_ppq = 0.0;        // Calibrated onset position in Bitwig PPQ beats
  float velocity = 0.0f;         // Normalized 0..1 pluck velocity
  float env_ratio = 0.0f;        // Fast / slow rectified envelope ratio
  float spectral_flux = 0.0f;    // 256-pt half-wave spectral flux (64-sample hop)
  double detection_latency_ms = 0.0;
};

// Lane 1: Monophonic Cycfi Q BACF + 512-Sample Harmonic-Comb Pre-Lock
struct PitchEstimate {
  bool pitched = false;
  bool locked = false;
  bool prelocked_harmonic_comb = false;
  float frequency_hz = 0.0f;
  int midi_note = -1;
  float continuous_midi = 0.0f;
  float cents_offset = 0.0f;            // -50..+50 cents from nearest midi_note
  int anchor_midi = -1;                 // Initial note at onset (for bend/vibrato tracking)
  float bend_cents_from_anchor = 0.0f;  // Continuous cents delta (+100..+400 ct bends, slides)
  float confidence = 0.0f;              // 0..1 periodicity / harmonic comb confidence
  int64_t onset_sample = -1;            // Backdated to onset_sample
  double onset_ppq = 0.0;
  int64_t lock_sample = -1;             // Sample index when pitch lock was achieved
  double lock_latency_ms = 0.0;         // Effective onset-to-lock latency in milliseconds
};

// Lane 2: Chart-Guided Polyphonic Chord Template & Verification Result
inline constexpr size_t kMaxChordNotes = 6;

struct ChordTemplate {
  char name[24] = {};
  uint8_t num_notes = 0;
  uint8_t midi_notes[kMaxChordNotes] = {};
  int8_t frets[kMaxChordNotes] = {-1, -1, -1, -1, -1, -1};
  uint8_t tuning_midi[kMaxChordNotes] = {40, 45, 50, 55, 59, 64};

  static ChordTemplate fromMidiNotes(const char* chord_name,
                                     const uint8_t* notes,
                                     size_t count) noexcept;

  static ChordTemplate fromFrets(const char* chord_name,
                                 const int8_t* fret_list,
                                 const uint8_t* tuning,
                                 size_t num_strings = 6) noexcept;
};

struct ChordVerifyResult {
  bool valid = false;
  bool matched = false;
  bool refined_2048 = false;
  float expected_score = 0.0f;          // 0..1 template match score
  int32_t chord_score_x1000 = 0;        // 0..1000 scalar for Blood grader ABI
  float best_neighbor_score = 0.0f;     // Highest competing mistake score
  float distinguishing_margin_db = 0.0f;// Expected vs competing distinguishing tone margin (dB)
  char rejected_mistake[32] = {};       // e.g. "minor_3rd", "major_3rd", "fret_+1", "wrong_bass_root"
  int64_t onset_sample = -1;
  int64_t lock_sample = -1;
  double lock_latency_ms = 0.0;
};

// Lane 2: Sliding 512-Sample (10.67 ms, 128-Sample Hop) Blackman-Harris Sparse Goertzel/CQT
// Harmonic Filterbank (E2..E5, h=1,2,3 + overtone cancellation) + 2048-Sample Sustain Refiner.
class ChordVerifier {
public:
  ChordVerifier();
  ~ChordVerifier();
  ChordVerifier(const ChordVerifier&) = delete;
  ChordVerifier& operator=(const ChordVerifier&) = delete;

  void init(double sample_rate = 48000.0);
  void reset() noexcept;

  void setExpectedChord(const ChordTemplate& chord) noexcept;
  void clearExpectedChord() noexcept;
  bool hasExpectedChord() const noexcept;
  const ChordTemplate& expectedChord() const noexcept;

  // Zero-allocation RT streaming entry point.
  bool pushSamples(const float* samples,
                   size_t count,
                   int64_t block_start_sample,
                   int64_t active_onset_sample,
                   ChordVerifyResult& out_latest) noexcept;

  // Direct single-window evaluators (zero heap allocations).
  ChordVerifyResult evaluateWindow512(const float* window512) const noexcept;
  ChordVerifyResult evaluateWindow2048(const float* window2048) const noexcept;

  const ChordVerifyResult& latestResult() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Combined Zero-Allocation Output of RiffDspEngine::processBlock
inline constexpr size_t kMaxOnsetsPerBlock = 8;

// Studio Chromatic Precision Tuner Result (4096-sample FFT-MPM NSDF, phase-invariant,
// weak-fundamental Low-E octave-locked, <+-0.3 cent accuracy, zero RT heap allocations)
struct TunerEstimate {
  bool pitched = false;
  float frequency_hz = 0.0f;
  int midi_note = -1;
  float continuous_midi = 0.0f;
  float cents_offset = 0.0f; // -50..+50 cents from nearest midi_note
  float clarity = 0.0f;      // 0..1 MPM NSDF peak clarity
  float rms_level = 0.0f;
};

struct DspBlockResult {
  size_t num_onsets = 0;
  std::array<OnsetEvent, kMaxOnsetsPerBlock> onsets{};
  PitchEstimate pitch{};
  TunerEstimate tuner{};
  ChordVerifyResult chord{};
  float rms_level = 0.0f;
  float peak_level = 0.0f;
};

// Unified 3-Lane Sub-12ms Guitar/Bass DSP Engine (Zero Heap Allocations in processBlock)
class RiffDspEngine {
public:
  RiffDspEngine();
  ~RiffDspEngine();
  RiffDspEngine(const RiffDspEngine&) = delete;
  RiffDspEngine& operator=(const RiffDspEngine&) = delete;

  void init(double sample_rate = 48000.0,
            InstrumentMode mode = InstrumentMode::Guitar,
            size_t max_block_size = 4096);
  void reset() noexcept;

  void setInstrumentMode(InstrumentMode mode) noexcept;
  InstrumentMode instrumentMode() const noexcept;
  double sampleRate() const noexcept;

  void setCalibrationOffsetSamples(int64_t offset_samples) noexcept;
  int64_t calibrationOffsetSamples() const noexcept;

  void setExpectedChord(const ChordTemplate& chord) noexcept;
  void clearExpectedChord() noexcept;
  void setAnchorMidiHint(int expected_midi) noexcept;

  // Strict zero-heap-allocation real-time block processor.
  void processBlock(const float* mono_di,
                    size_t num_samples,
                    int64_t block_start_sample,
                    double block_start_ppq,
                    double bpm,
                    DspBlockResult& out_result) noexcept;

  DspBlockResult processBlock(const float* mono_di,
                              size_t num_samples,
                              int64_t block_start_sample = 0,
                              double block_start_ppq = 0.0,
                              double bpm = 120.0) noexcept;

  // Dynamic DAW BPM override overload: reads live NovaRiffShm::bpm & PPQ when SHM is active/fresh,
  // automatically overriding fallback_chart_bpm without chart regeneration (zero heap allocs).
  void processBlockWithShm(const NovaRiffShm* shm,
                           double fallback_chart_bpm,
                           const float* mono_di,
                           size_t num_samples,
                           int64_t fallback_block_start_sample,
                           double fallback_block_start_ppq,
                           DspBlockResult& out_result) noexcept;

  const PitchEstimate& latestPitch() const noexcept;
  const TunerEstimate& latestTuner() const noexcept;
  const ChordVerifyResult& latestChord() const noexcept;
  ChordVerifier& chordVerifier() noexcept;
  const ChordVerifier& chordVerifier() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// 1-Second Impulse / Metronome Loopback Cross-Correlation Latency Calibrator
class LatencyCalibrator {
public:
  struct Result {
    bool valid = false;
    int64_t calib_offset_samples = 0;
    double calib_offset_ms = 0.0;
    float correlation_peak = 0.0f;
    float snr_db = 0.0f;
  };

  LatencyCalibrator();
  ~LatencyCalibrator();

  void init(double sample_rate = 48000.0, double max_latency_ms = 150.0);
  void reset() noexcept;

  // Fills a 1-second probe signal containing asymmetric coded click bursts for unambiguous xcorr.
  static void generateProbeSignal(float* out_samples,
                                  size_t num_samples,
                                  double sample_rate = 48000.0) noexcept;

  // Estimates loopback latency offset between reference probe and recorded loopback input.
  static Result estimateOffset(const float* reference_samples,
                               const float* loopback_samples,
                               size_t num_samples,
                               double sample_rate = 48000.0,
                               double max_latency_ms = 150.0) noexcept;

  // Streaming loopback capture interface (zero allocs after init).
  void generateBlockAndCapture(float* out_probe,
                               const float* in_loopback,
                               size_t num_samples) noexcept;
  bool isCaptureComplete() const noexcept;
  Result computeStreamingResult() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nova_riff
