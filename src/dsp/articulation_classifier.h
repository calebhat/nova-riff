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

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace nova_riff {

// ============================================================================
// Zero-Allocation Real-Time Bass/Guitar Pitch & 20-50 ms Articulation
// Micro-Classifier (slap, pop, palm_mute, slide, natural_harmonic).
//
// Designed for NOVARiff.clap Slot 0 dry DI input:
// - Strict zero heap allocation during processBlock()
// - Fixed-size L1/L2-friendly ring buffers & 1-pole/2-pole band splitters
// - Sub-150 us worst-case per 128/256-sample block @ 48 kHz (<< 2 ms budget)
// ============================================================================

enum class Articulation : uint8_t {
  None = 0,
  Finger = 1,
  Slap = 2,
  Pop = 3,
  PalmMute = 4,
  Slide = 5,
  NaturalHarmonic = 6,
};

inline const char* articulationName(Articulation a) noexcept {
  switch (a) {
    case Articulation::Finger: return "finger";
    case Articulation::Slap: return "slap";
    case Articulation::Pop: return "pop";
    case Articulation::PalmMute: return "palm_mute";
    case Articulation::Slide: return "slide";
    case Articulation::NaturalHarmonic: return "natural_harmonic";
    case Articulation::None:
    default: return "none";
  }
}

struct ArticulationFeatures {
  float rms_early = 0.0f;       // 0..14 ms RMS
  float rms_late = 0.0f;        // 18..34 ms RMS
  float peak_early = 0.0f;      // 0..14 ms peak
  float crest_early = 0.0f;     // peak_early / rms_early
  float decay_ratio = 1.0f;     // rms_late / rms_early
  float sub_ratio = 0.0f;       // < 170 Hz energy / total (0..18 ms)
  float mid_ratio = 0.0f;       // 170..1000 Hz energy / total
  float hi_ratio = 0.0f;        // > 1400 Hz energy / total (0..18 ms)
  float hi_late_ratio = 0.0f;   // > 1400 Hz energy / total (18..34 ms)
  float zcr_early = 0.0f;       // zero-crossing rate in 0..14 ms
  float zcr_late = 0.0f;        // zero-crossing rate in 18..34 ms
  float pitch_hz = 0.0f;
  float pitch_conf = 0.0f;      // 0..1 NSDF clarity
  float attack_ms = 0.0f;       // estimated 10%->90% rise time
  float transient_flux = 0.0f;  // fast/slow envelope peak ratio
};

enum class ArticulationEventKind : uint8_t {
  None = 0,
  NoteOn = 1,
  NoteOff = 2,
  ArticulationTag = 3,
  SlideUpdate = 4,
};

struct ArticulationEvent {
  ArticulationEventKind kind = ArticulationEventKind::None;
  uint32_t sample_offset = 0; // Sample-accurate offset within current block
  Articulation articulation = Articulation::None;
  int16_t midi_key = 40;
  float continuous_midi = 40.0f;
  float velocity = 0.0f;      // 0..1
  float brightness = 0.5f;    // 0..1
  float pressure = 0.0f;      // 0..1
  float expression = 0.5f;    // 0..1
  float tuning_st = 0.0f;     // semitones relative to active base note
  float confidence = 0.0f;    // 0..1
};

inline constexpr size_t kMaxArticulationEventsPerBlock = 8u;

struct ArticulationBlockOutput {
  uint32_t count = 0;
  std::array<ArticulationEvent, kMaxArticulationEventsPerBlock> events{};
  bool note_active = false;
  int16_t active_key = -1;
  float current_hz = 0.0f;
  float current_cont_midi = 0.0f;
  float pitch_confidence = 0.0f;
  float envelope = 0.0f;
  Articulation latest_articulation = Articulation::None;
  ArticulationFeatures latest_features{};

  void push(const ArticulationEvent& ev) noexcept {
    if (count < kMaxArticulationEventsPerBlock) {
      events[count++] = ev;
    }
  }
};

class ArticulationClassifier {
public:
  ArticulationClassifier() noexcept;

  void init(double sample_rate = 48000.0, bool is_bass = true) noexcept;
  void reset() noexcept;

  void setInstrumentBass(bool is_bass) noexcept;
  void setSensitivity(float sens_0_to_1) noexcept;
  void setBendRange(float semitones) noexcept;

  // Strict zero-allocation real-time block processor.
  void processBlock(const float* mono_di,
                    uint32_t frames,
                    ArticulationBlockOutput& out) noexcept;

  bool isNoteActive() const noexcept { return note_active_; }
  int16_t activeKey() const noexcept { return active_key_; }
  Articulation latestArticulation() const noexcept { return latest_art_; }
  const ArticulationFeatures& latestFeatures() const noexcept { return latest_features_; }

private:
  static constexpr uint32_t kRingSize = 4096u;
  static constexpr uint32_t kRingMask = kRingSize - 1u;
  static constexpr uint32_t kDecimSize = 1536u;
  static constexpr uint32_t kPitchWindow = 512u; // @ 24 kHz = 21.3 ms correlation window

  struct PitchResult {
    bool valid = false;
    float hz = 0.0f;
    float cont_midi = 0.0f;
    float conf = 0.0f;
  };

  void updateCoeffs() noexcept;
  PitchResult estimatePitchLocked() const noexcept;
  ArticulationFeatures computeWindowFeatures(float pitch_hz, float pitch_conf) const noexcept;
  Articulation classifyFeatures(const ArticulationFeatures& f) const noexcept;
  void pushSlidePoint(float cont_midi, float conf, int64_t sample_pos) noexcept;
  bool detectSlide(float& out_delta_st, float& out_speed_st_per_s) const noexcept;

  double sample_rate_ = 48000.0;
  bool is_bass_ = true;
  float sensitivity_ = 0.5f;
  float bend_range_ = 12.0f;

  // Fixed-size history ring of raw mono DI samples (16 KB)
  std::array<float, kRingSize> ring_{};
  uint32_t ring_write_ = 0;
  uint32_t total_written_ = 0;
  int64_t sample_clock_ = 0;

  // Real-time 1-pole band-splitters & envelope followers
  float a_lp170_ = 0.0f;
  float a_lp1400_ = 0.0f;
  float lp170_ = 0.0f;
  float lp1400_ = 0.0f;
  float a_env_fast_ = 0.0f;
  float a_env_slow_ = 0.0f;
  float env_fast_ = 0.0f;
  float env_slow_ = 0.0f;
  float prev_sample_ = 0.0f;
  float prev_env_fast_ = 0.0f;

  // Onset & 20-50 ms micro-window accumulator
  bool awaiting_classify_ = false;
  uint32_t onset_age_samples_ = 0;
  uint32_t early_end_samples_ = 0;  // ~14 ms
  uint32_t late_start_samples_ = 0; // ~16 ms
  uint32_t window_end_samples_ = 0; // ~32 ms
  uint32_t refrac_samples_ = 0;
  uint32_t min_hold_samples_ = 0;
  uint32_t onset_block_offset_ = 0;
  uint32_t pitch_hop_samples_ = 0;
  uint32_t samples_since_pitch_ = 0;

  // Attack rise time tracker (10% -> 90% of early peak)
  float onset_start_env_ = 0.0f;
  float attack_peak_env_ = 0.0f;
  float attack_peak_age_ = 0.0f;
  float transient_flux_peak_ = 0.0f;

  // Micro-window energy accumulators (zero alloc)
  double early_sq_sum_ = 0.0;
  double early_sub_sq_ = 0.0;
  double early_mid_sq_ = 0.0;
  double early_hi_sq_ = 0.0;
  float early_peak_ = 0.0f;
  uint32_t early_zc_ = 0;
  uint32_t early_n_ = 0;

  double late_sq_sum_ = 0.0;
  double late_sub_sq_ = 0.0;
  double late_mid_sq_ = 0.0;
  double late_hi_sq_ = 0.0;
  uint32_t late_zc_ = 0;
  uint32_t late_n_ = 0;

  float win_prev_s_ = 0.0f;

  // Active note & slide state
  bool note_active_ = false;
  bool note_on_emitted_ = false;
  int16_t active_key_ = -1;
  float anchor_cont_midi_ = 40.0f;
  float last_hz_ = 0.0f;
  float last_cont_midi_ = 40.0f;
  float last_pitch_conf_ = 0.0f;
  float smoothed_midi_ = 40.0f;
  bool smoothed_midi_init_ = false;
  uint32_t hold_samples_ = 0;
  uint32_t samples_since_onset_ = 999999u;
  uint32_t slide_cooldown_samples_ = 0;
  bool slide_active_ = false;

  // Compact pitch history ring for slide trajectory detection
  static constexpr uint32_t kPitchHistLen = 16u;
  std::array<float, kPitchHistLen> pitch_hist_midi_{};
  std::array<float, kPitchHistLen> pitch_hist_conf_{};
  std::array<int64_t, kPitchHistLen> pitch_hist_pos_{};
  uint32_t pitch_hist_write_ = 0;
  uint32_t pitch_hist_count_ = 0;

  Articulation latest_art_ = Articulation::None;
  ArticulationFeatures latest_features_{};
};

} // namespace nova_riff
