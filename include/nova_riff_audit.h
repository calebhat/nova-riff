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
#include <string>
#include <string_view>
#include <vector>

namespace nova_riff {

// ============================================================================
// Guitar & Electric Bass DI Health, Technique & Amp-Rig Auditor (C++20)
// Pure C++20, zero external deps, <15 ms per 4-16 bar 48 kHz take.
// ============================================================================

struct RiffDiDiag {
  float peak_dbfs = -120.0f;
  float rms_dbfs = -120.0f;
  float hum_60hz_db = -120.0f; // 60/120/180 Hz mains hum floor in dBFS
  bool dull_di_flag = false;   // 2.5-6 kHz vs 150-600 Hz roll-off (possible LINE vs INST Hi-Z)
  bool clipped = false;        // >= 3 samples >= 0.995 full scale
  bool too_hot = false;        // peak_dbfs > -3.0 dBFS before NAM/TONE3000 amp sim
  bool too_quiet = false;      // peak_dbfs < -26.0 dBFS
  float di_score = 100.0f;     // 0..100
  std::string di_flag = "OK";  // OK | CLIPPED | DULL_DI_CHECK_INST | HUM_60HZ | TOO_HOT | TOO_QUIET
  std::string di_tip;
};

struct RiffTechMetrics {
  bool valid = false;
  bool is_bass = false;
  float technique_score = 0.0f;       // 0..100
  float di_score = 0.0f;              // 0..100
  float pick_attack_flux = 0.0f;      // 0..1 pick transient sharpness & consistency
  float palm_mute_tightness = 0.0f;   // 0..1 120-280 Hz low-mid chug decay control
  float rest_bleed_db = -90.0f;       // Quiet/rest trough level in dBFS (higher = open-string bleed)
  float fret_buzz_ratio = 0.0f;       // 0..1 sustain 3-8 kHz metallic buzz / choked ratio
  float intonation_cents_bias = 0.0f; // Signed median cents bias (+ = fretting sharp from heavy grip)
  float bass_sub_evenness_db = 0.0f;  // 40-120 Hz note-to-note spread in dB (lower = more even)
  float bass_mid_growl_db = 0.0f;     // 700 Hz-2.5 kHz vs 40-150 Hz cut in dB
  std::array<float, 4> amp_scores = {0.0f, 0.0f, 0.0f, 0.0f}; // 0..100 per rig
  std::string best_amp_rig;
  std::string tech_tag;
};

struct RiffBarAudit {
  int bar_index = 0;
  double start_beat = 0.0;
  double end_beat = 4.0;
  std::string verdict = "KEEP"; // KEEP | TIGHTEN | REDO_PUNCH_IN
  float technique_score = 0.0f; // 0..100
  float di_score = 0.0f;        // 0..100
  std::string short_cue;
  std::string amp_rig_hint;
  std::string di_flag = "OK";

  // Extra per-bar diagnostic scalars (used internally by LoopComper penalties; not serialized to JSON)
  bool clipped = false;
  float rest_bleed_db = -90.0f;
  float intonation_cents_bias = 0.0f;
  float fret_buzz_ratio = 0.0f;
};

struct RiffTakeAudit {
  RiffDiDiag di;
  RiffTechMetrics tech;
  std::vector<RiffBarAudit> bar_audits;
};

// Returns canonical amp rig slug for index 0..3 (Guitar vs Electric Bass)
const char* amp_rig_name(bool is_bass, size_t index) noexcept;

// Full off-RT Guitar / Electric Bass DI + Technique + Amp-Rig + Per-Bar Analyzer
RiffTakeAudit analyze_riff_take(const float* samples,
                                size_t n_frames,
                                int sample_rate,
                                bool is_bass,
                                float bpm,
                                double start_beat,
                                int total_bars);

// ============================================================================
// Lock-Free Zero-Allocation Live DI Frame Telemetry (Audio-Thread Safe)
// ============================================================================

struct LiveDiState {
  double sample_rate = 48000.0;
  float peak_hold_lin = 0.0f;
  float peak_hold_dbfs = -120.0f;
  uint32_t clipped_count = 0;
  float hum_60hz_db = -120.0f;
  float dull_ratio_db = 0.0f;
  bool dull_di_flag = false;

  // Fixed-size Goertzel state for 60 Hz hum + 48/72 Hz reference sidebands (zero allocs)
  double hum_coeff_60 = 0.0;
  double hum_coeff_48 = 0.0;
  double hum_coeff_72 = 0.0;
  double g60_s1 = 0.0, g60_s2 = 0.0;
  double g48_s1 = 0.0, g48_s2 = 0.0;
  double g72_s1 = 0.0, g72_s2 = 0.0;
  double win_sq_sum = 0.0;
  uint32_t hum_win_samples = 1600;
  uint32_t hum_n = 0;

  // Lightweight 1-pole band splitters for live dull-DI detection (150-600 Hz vs 2.5-6 kHz)
  double a_lp150 = 0.0, a_lp600 = 0.0, a_lp2500 = 0.0, a_lp6000 = 0.0;
  double lp150 = 0.0, lp600 = 0.0, lp2500 = 0.0, lp6000 = 0.0;
  double body_energy_ema = 1.0e-12;
  double hi_energy_ema = 1.0e-12;
  uint32_t active_blocks = 0;

  bool initialized = false;
};

struct LiveDiFrameMetrics {
  float block_peak_dbfs = -120.0f;
  float peak_hold_dbfs = -120.0f;
  float hum_60hz_db = -120.0f;
  uint32_t clipped_count = 0;
  bool dull_di_flag = false;
  bool clipped_this_block = false;
};

void reset_live_di_state(LiveDiState& state, double sample_rate = 48000.0) noexcept;
void reset_live_di_peak(LiveDiState& state) noexcept;

LiveDiFrameMetrics analyze_live_di_frame(const float* samples,
                                         size_t n_frames,
                                         int sample_rate,
                                         LiveDiState& state) noexcept;

// ============================================================================
// JSON Serialization / Deserialization (1:1 parity with daemon/riff_audit.py)
// Schema: [{bar_index, start_beat, end_beat, verdict, technique_score,
//           di_score, short_cue, amp_rig_hint, di_flag}, ...]
// ============================================================================

std::string serialize_riff_audits_json(const std::vector<RiffBarAudit>& audits);
bool parse_riff_audits_json(std::string_view json, std::vector<RiffBarAudit>& out_audits);

} // namespace nova_riff
