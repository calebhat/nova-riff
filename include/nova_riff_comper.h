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

#include "nova_riff_audit.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nova_riff {

struct NovaRiffShm;

inline constexpr size_t kMaxCompPasses = 16;
inline constexpr size_t kMaxCompBars = 32;

struct LoopCompConfig {
  double sample_rate = 48000.0;
  double bpm = 120.0;
  double ppq_loop_start = 0.0;
  double ppq_loop_end = 16.0;
  uint32_t beats_per_bar = 4;
  bool is_bass = false;

  float splice_search_ms = 12.0f;         // +-12 ms phase-correlated zero-crossing search
  float crossfade_ms = 15.0f;             // 15 ms equal-power (sin/cos) crossfade
  float rumble_hpf_hz = 85.0f;            // 85 Hz 2nd-order Butterworth rumble HPF
  float silent_gap_reduction_db = -14.0f; // Soft -14 dB silent-gap floor reduction
  float silent_gap_threshold_db = -45.0f;
  float ceiling_dbfs = -1.5f;             // -1.5 dBFS peak ceiling
};

struct BarTakeMetrics {
  bool captured = false;
  bool clipped = false;
  float rms_dbfs = -120.0f;
  float peak_dbfs = -120.0f;
  float snr_db = 0.0f;
  float pitch_chord_accuracy = 0.0f; // 0..1
  float pocket_score = 0.0f;         // 0..1
  float composite_score = 0.0f;      // 0..100
};

struct CompStitchResult {
  bool ok = false;
  int64_t exact_frames = 0; // llround(loop_beats * 60.0 / bpm * sample_rate)
  uint32_t num_bars = 0;
  uint32_t num_passes_recorded = 0;
  std::array<uint8_t, kMaxCompBars> winning_pass_per_bar{};
  std::array<int32_t, kMaxCompBars> splice_offsets_samples{};
  std::array<float, kMaxCompBars> bar_scores_pct{};
  float comp_score_pct = 0.0f;
  float max_splice_discontinuity = 0.0f;
  float peak_dbfs = -120.0f;
  std::string wav_path;
};

// Multi-Pass Pre-Allocated RAM Dry DI Loop Comper & 24-Bit WAV Stitcher
class LoopComper {
public:
  LoopComper();
  ~LoopComper();
  LoopComper(const LoopComper&) = delete;
  LoopComper& operator=(const LoopComper&) = delete;

  // Pre-allocates RAM pool for up to 16 passes x 32 bars of 48 kHz dry DI (down to 60 BPM).
  void init(double sample_rate = 48000.0,
            size_t max_passes = kMaxCompPasses,
            size_t max_bars = kMaxCompBars,
            size_t max_frames_per_bar = 196608);

  void configureLoop(const LoopCompConfig& config);
  void resetTakes() noexcept;

  // Dynamic DAW BPM override: updates live BPM in-place (zero heap allocs) so exactLoopFrames()
  // and stitched WAV length dynamically track live NovaRiffShm::bpm (60..240+ BPM).
  void setLiveBpm(double live_daw_bpm) noexcept;
  double effectiveBpm() const noexcept;
  double syncLiveBpmFromShm(const NovaRiffShm* shm) noexcept;

  const LoopCompConfig& config() const noexcept;
  int64_t exactLoopFrames() const noexcept;
  uint32_t numBars() const noexcept;
  uint32_t recordedPassCount() const noexcept;
  uint32_t activePassIndex() const noexcept;

  // Zero-allocation RT/poll block capture aligned to [ppq_loop_start, ppq_loop_end].
  // Automatically advances pass index (0..15) on Bitwig loop wrap-around.
  void captureBlock(const float* mono_di,
                    size_t num_samples,
                    double block_start_ppq,
                    double bpm,
                    bool is_playing = true,
                    bool is_looping = true) noexcept;

  // Direct deterministic pass writer (supports pre/post splice guard margin; zero heap allocs).
  // loop_frame_offset may be negative (pre-roll before bar 0) up to loop_frames + margin.
  bool writePassSamples(size_t pass_index,
                        int64_t loop_frame_offset,
                        const float* mono_di,
                        size_t num_samples) noexcept;

  // Record DSP pitch/chord accuracy and timing pocket score (0..1) for a specific (pass, bar).
  void setBarPerformanceScore(size_t pass_index,
                              size_t bar_index,
                              float pitch_chord_accuracy,
                              float pocket_score) noexcept;

  BarTakeMetrics getBarMetrics(size_t pass_index, size_t bar_index) const noexcept;

  // Per-pass star/trash curation, automatic technique audit & external overlay merge
  void set_take_starred(int pass_idx, bool v) noexcept;
  void set_take_trashed(int pass_idx, bool v) noexcept;
  bool is_take_starred(int pass_idx) const noexcept;
  bool is_take_trashed(int pass_idx) const noexcept;

  // Merges external bin/nova-audit-riff --push-overlay per-bar audits onto comper & highway
  void apply_external_audits(const std::vector<RiffBarAudit>& audits);
  void clear_external_audits();
  std::vector<RiffBarAudit> get_external_audits() const;

  // Off-RT audit accessors & deterministic finalizers
  bool has_take_audit(int pass_idx) const noexcept;
  RiffTakeAudit get_take_audit(int pass_idx) const;
  std::vector<RiffBarAudit> get_effective_bar_audits() const;
  void finalize_pass_audit(int pass_idx);
  void wait_for_pending_audits();

  // Selects winning pass per bar (0.45*pitch_chord + 0.35*pocket + 0.12*snr + 0.08*continuity,
  // skipping trashed takes, boosting starred takes +0.08, and penalizing clipped / rest-bleed /
  // sharp-fretting / buzz bars).
  std::array<uint8_t, kMaxCompBars> selectWinningPasses(
      std::array<float, kMaxCompBars>* out_bar_scores_pct = nullptr) const noexcept;

  // Stitches winning pass per bar with +-12ms phase-correlated zero-crossing search,
  // 15ms sin/cos equal-power crossfade, 85Hz 2nd-order Butterworth HPF, soft -14dB
  // silent-gap floor reduction, and -1.5 dBFS ceiling -> exact_frames float buffer.
  bool stitchComp(const uint8_t* explicit_winners_per_bar,
                  std::vector<float>& out_mono_pcm,
                  CompStitchResult& out_result) const;

  // Stitches and writes exact bar-length 48 kHz / 24-bit little-endian PCM WAV file.
  bool stitchAndWriteWav24(const std::string& wav_path,
                           const uint8_t* explicit_winners_per_bar,
                           CompStitchResult& out_result) const;

  static bool writeMonoWav24(const std::string& wav_path,
                             const float* samples,
                             size_t num_frames,
                             uint32_t sample_rate = 48000);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nova_riff
