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

#include "nova_riff_comper.h"
#include "nova_riff_shm.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace nova_riff {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr int64_t kSpliceGuardFrames = 2048; // ~42.67 ms pre/post guard for +-12ms search + 15ms xfade

inline float linToDb(float lin) noexcept {
  return 20.0f * std::log10(std::max(lin, 1.0e-7f));
}

inline float dbToLin(float db) noexcept {
  return std::pow(10.0f, db / 20.0f);
}

struct ButterworthHpf2 {
  double b0 = 1.0, b1 = 0.0, b2 = 0.0;
  double a1 = 0.0, a2 = 0.0;
  double z1 = 0.0, z2 = 0.0;

  void configure(double cutoff_hz, double sample_rate) noexcept {
    const double sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;
    const double fc = std::clamp(cutoff_hz, 10.0, 0.45 * sr);
    const double w0 = kTwoPi * fc / sr;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / std::sqrt(2.0); // Q = 1/sqrt(2) Butterworth
    const double a0 = 1.0 + alpha;
    b0 = ((1.0 + cos_w0) * 0.5) / a0;
    b1 = -(1.0 + cos_w0) / a0;
    b2 = ((1.0 + cos_w0) * 0.5) / a0;
    a1 = (-2.0 * cos_w0) / a0;
    a2 = (1.0 - alpha) / a0;
    z1 = 0.0;
    z2 = 0.0;
  }

  inline float process(float x) noexcept {
    const double in = static_cast<double>(x);
    const double out = b0 * in + z1;
    z1 = b1 * in - a1 * out + z2;
    z2 = b2 * in - a2 * out;
    return static_cast<float>(out);
  }
};

inline void writeLe16(uint8_t* dst, uint16_t v) noexcept {
  dst[0] = static_cast<uint8_t>(v & 0xFFu);
  dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void writeLe32(uint8_t* dst, uint32_t v) noexcept {
  dst[0] = static_cast<uint8_t>(v & 0xFFu);
  dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

} // namespace

struct LoopComper::Impl {
  double sample_rate = 48000.0;
  size_t max_passes = kMaxCompPasses;
  size_t max_bars = kMaxCompBars;
  size_t max_frames_per_pass = 0; // Excludes 2 * kSpliceGuardFrames
  size_t pass_stride = 0;         // max_frames_per_pass + 2 * kSpliceGuardFrames

  LoopCompConfig cfg{};
  double live_bpm_override = 0.0;

  // Flat pre-allocated RAM storage: max_passes * pass_stride floats (zero RT heap allocations!)
  std::vector<float> ram_pool;
  std::array<bool, kMaxCompPasses> pass_touched{};
  std::array<std::array<bool, kMaxCompBars>, kMaxCompPasses> bar_has_perf_score{};
  std::array<std::array<float, kMaxCompBars>, kMaxCompPasses> bar_pitch_acc{};
  std::array<std::array<float, kMaxCompBars>, kMaxCompPasses> bar_pocket{};

  // Per-pass curation flags & lock-free per-bar audit scalars (safe for noexcept selectWinningPasses)
  std::array<std::atomic<bool>, kMaxCompPasses> take_starred{};
  std::array<std::atomic<bool>, kMaxCompPasses> take_trashed{};
  std::array<std::atomic<bool>, kMaxCompPasses> take_audit_ready{};
  std::array<std::array<std::atomic<bool>, kMaxCompBars>, kMaxCompPasses> bar_audit_valid{};
  std::array<std::array<std::atomic<bool>, kMaxCompBars>, kMaxCompPasses> bar_audit_clipped{};
  std::array<std::array<std::atomic<float>, kMaxCompBars>, kMaxCompPasses> bar_audit_rest_bleed_db{};
  std::array<std::array<std::atomic<float>, kMaxCompBars>, kMaxCompPasses> bar_audit_cents_bias{};
  std::array<std::array<std::atomic<float>, kMaxCompBars>, kMaxCompPasses> bar_audit_fret_buzz{};

  // Off-RT audit structs & external overlay merge (NEVER touched on RT audio thread)
  mutable std::mutex audit_mutex;
  std::array<RiffTakeAudit, kMaxCompPasses> take_audits{};
  std::vector<RiffBarAudit> external_audits;

  // Background worker for automatic off-RT analyze_riff_take() on loop wrap
  mutable std::mutex pool_mutex;
  std::atomic<uint32_t> pending_audit_mask{0};
  std::atomic<bool> worker_busy{false};
  std::atomic<bool> worker_stop{false};
  std::mutex worker_cv_mutex;
  std::condition_variable worker_cv;
  std::thread worker_thread;

  uint32_t active_pass = 0;
  uint32_t recorded_passes = 0;
  bool has_prev_ppq = false;
  double prev_ppq = 0.0;

  void startWorker() {
    if (worker_thread.joinable()) return;
    worker_stop.store(false, std::memory_order_release);
    worker_thread = std::thread([this]() { workerLoop(); });
  }

  void stopWorker() noexcept {
    worker_stop.store(true, std::memory_order_release);
    {
      std::lock_guard<std::mutex> lk(worker_cv_mutex);
    }
    worker_cv.notify_all();
    if (worker_thread.joinable()) {
      worker_thread.join();
    }
  }

  void runAuditForPass(size_t pass_idx) {
    if (pass_idx >= max_passes || pass_idx >= kMaxCompPasses) return;

    std::vector<float> pcm_copy;
    double sr = 48000.0;
    bool is_bass = false;
    float bpm = 120.0f;
    double start_beat = 0.0;
    int n_bars = 4;

    {
      std::lock_guard<std::mutex> plk(pool_mutex);
      if (pass_idx >= max_passes || !pass_touched[pass_idx] || ram_pool.empty()) {
        return;
      }
      const int64_t exact_frames = computeExactFrames();
      if (exact_frames <= 0) return;
      pcm_copy.assign(passPtr(pass_idx), passPtr(pass_idx) + static_cast<size_t>(exact_frames));
      sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;
      is_bass = cfg.is_bass;
      bpm = static_cast<float>(getEffectiveBpm());
      start_beat = cfg.ppq_loop_start;
      n_bars = static_cast<int>(computeNumBars());
    }

    RiffTakeAudit audit = analyze_riff_take(pcm_copy.data(),
                                            pcm_copy.size(),
                                            static_cast<int>(std::lround(sr)),
                                            is_bass,
                                            bpm,
                                            start_beat,
                                            n_bars);

    for (size_t b = 0; b < kMaxCompBars; ++b) {
      bar_audit_valid[pass_idx][b].store(false, std::memory_order_relaxed);
    }
    for (const auto& ba : audit.bar_audits) {
      if (ba.bar_index >= 0 && static_cast<size_t>(ba.bar_index) < kMaxCompBars) {
        const size_t bi = static_cast<size_t>(ba.bar_index);
        bar_audit_clipped[pass_idx][bi].store(ba.clipped || ba.di_flag == "CLIPPED",
                                              std::memory_order_relaxed);
        bar_audit_rest_bleed_db[pass_idx][bi].store(ba.rest_bleed_db, std::memory_order_relaxed);
        bar_audit_cents_bias[pass_idx][bi].store(ba.intonation_cents_bias,
                                                 std::memory_order_relaxed);
        bar_audit_fret_buzz[pass_idx][bi].store(ba.fret_buzz_ratio, std::memory_order_relaxed);
        bar_audit_valid[pass_idx][bi].store(true, std::memory_order_release);
      }
    }
    {
      std::lock_guard<std::mutex> lk(audit_mutex);
      take_audits[pass_idx] = std::move(audit);
    }
    take_audit_ready[pass_idx].store(true, std::memory_order_release);
  }

  void drainPendingAudits() {
    uint32_t mask = pending_audit_mask.exchange(0u, std::memory_order_acq_rel);
    if (mask == 0u) return;
    worker_busy.store(true, std::memory_order_release);
    for (size_t p = 0; p < kMaxCompPasses; ++p) {
      if ((mask & (1u << p)) != 0u) {
        runAuditForPass(p);
      }
    }
    worker_busy.store(false, std::memory_order_release);
  }

  void workerLoop() {
    while (!worker_stop.load(std::memory_order_acquire)) {
      if (pending_audit_mask.load(std::memory_order_acquire) != 0u) {
        drainPendingAudits();
        continue;
      }
      std::unique_lock<std::mutex> lk(worker_cv_mutex);
      worker_cv.wait_for(lk, std::chrono::milliseconds(4), [this]() {
        return worker_stop.load(std::memory_order_acquire);
      });
    }
  }

  double getEffectiveBpm() const noexcept {
    if (live_bpm_override > 1.0) {
      return live_bpm_override;
    }
    return (cfg.bpm > 1.0) ? cfg.bpm : 120.0;
  }

  double loopBeats() const noexcept {
    const double beats = cfg.ppq_loop_end - cfg.ppq_loop_start;
    return (beats > 0.25) ? beats : 16.0;
  }

  uint32_t computeNumBars() const noexcept {
    const uint32_t bpb = (cfg.beats_per_bar > 0) ? cfg.beats_per_bar : 4u;
    const uint32_t bars =
        static_cast<uint32_t>(std::max<long>(1L, std::lround(loopBeats() / static_cast<double>(bpb))));
    return std::min<uint32_t>(bars, static_cast<uint32_t>(max_bars));
  }

  int64_t computeExactFrames() const noexcept {
    const double sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;
    const int64_t exact = std::llround(loopBeats() * 60.0 / getEffectiveBpm() * sr);
    return std::clamp<int64_t>(exact, 1, static_cast<int64_t>(max_frames_per_pass));
  }

  float* passPtr(size_t pass_idx) noexcept {
    return ram_pool.data() + pass_idx * pass_stride + kSpliceGuardFrames;
  }

  const float* passPtr(size_t pass_idx) const noexcept {
    return ram_pool.data() + pass_idx * pass_stride + kSpliceGuardFrames;
  }

  float readPassClamped(size_t pass_idx, int64_t frame_idx, int64_t exact_frames) const noexcept {
    if (pass_idx >= max_passes) {
      return 0.0f;
    }
    const int64_t min_idx = -kSpliceGuardFrames;
    const int64_t max_idx =
        std::min<int64_t>(exact_frames + kSpliceGuardFrames - 1,
                          static_cast<int64_t>(max_frames_per_pass) + kSpliceGuardFrames - 1);
    const int64_t clamped = std::clamp<int64_t>(frame_idx, min_idx, max_idx);
    return passPtr(pass_idx)[clamped];
  }

  void clearTakes() noexcept {
    pending_audit_mask.store(0u, std::memory_order_release);
    // Only zero passes that were actually touched so resetTakes() stays < 0.1 ms
    for (size_t p = 0; p < max_passes && p < kMaxCompPasses; ++p) {
      if (pass_touched[p] && !ram_pool.empty()) {
        std::memset(ram_pool.data() + p * pass_stride, 0, pass_stride * sizeof(float));
      }
      pass_touched[p] = false;
      take_starred[p].store(false, std::memory_order_relaxed);
      take_trashed[p].store(false, std::memory_order_relaxed);
      take_audit_ready[p].store(false, std::memory_order_relaxed);
      for (size_t b = 0; b < kMaxCompBars; ++b) {
        bar_has_perf_score[p][b] = false;
        bar_pitch_acc[p][b] = 0.0f;
        bar_pocket[p][b] = 0.0f;
        bar_audit_valid[p][b].store(false, std::memory_order_relaxed);
        bar_audit_clipped[p][b].store(false, std::memory_order_relaxed);
        bar_audit_rest_bleed_db[p][b].store(-90.0f, std::memory_order_relaxed);
        bar_audit_cents_bias[p][b].store(0.0f, std::memory_order_relaxed);
        bar_audit_fret_buzz[p][b].store(0.0f, std::memory_order_relaxed);
      }
    }
    active_pass = 0;
    recorded_passes = 0;
    has_prev_ppq = false;
    prev_ppq = 0.0;
  }

  BarTakeMetrics analyzeBar(size_t pass_idx, size_t bar_idx) const noexcept {
    BarTakeMetrics m{};
    const uint32_t n_bars = computeNumBars();
    if (pass_idx >= max_passes || bar_idx >= n_bars || !pass_touched[pass_idx]) {
      return m;
    }

    const int64_t exact_frames = computeExactFrames();
    const int64_t b0 = std::llround(static_cast<double>(bar_idx) * static_cast<double>(exact_frames) /
                                    static_cast<double>(n_bars));
    const int64_t b1 = std::llround(static_cast<double>(bar_idx + 1) * static_cast<double>(exact_frames) /
                                    static_cast<double>(n_bars));
    if (b1 <= b0) {
      return m;
    }

    const float* buf = passPtr(pass_idx);
    const int64_t len = b1 - b0;

    double sum_sq = 0.0;
    float peak = 0.0f;

    // Sub-window RMS histogram (16 chunks across the bar) to estimate signal vs noise floor SNR
    constexpr size_t kChunks = 16;
    std::array<float, kChunks> chunk_rms{};
    const int64_t chunk_len = std::max<int64_t>(1, len / static_cast<int64_t>(kChunks));
    size_t valid_chunks = 0;

    for (size_t c = 0; c < kChunks; ++c) {
      const int64_t cs = b0 + static_cast<int64_t>(c) * chunk_len;
      const int64_t ce = (c + 1 == kChunks) ? b1 : std::min<int64_t>(b1, cs + chunk_len);
      if (ce <= cs) {
        break;
      }
      double c_sq = 0.0;
      for (int64_t n = cs; n < ce; ++n) {
        const float s = buf[n];
        const float a = std::fabs(s);
        sum_sq += static_cast<double>(s) * static_cast<double>(s);
        c_sq += static_cast<double>(s) * static_cast<double>(s);
        if (a > peak) {
          peak = a;
        }
      }
      chunk_rms[valid_chunks++] =
          static_cast<float>(std::sqrt(c_sq / static_cast<double>(ce - cs)));
    }

    const float rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(len)));
    m.captured = (peak > 1.0e-5f);
    m.clipped = (peak >= 0.995f);
    m.rms_dbfs = linToDb(rms);
    m.peak_dbfs = linToDb(peak);

    if (valid_chunks >= 4) {
      for (size_t i = 1; i < valid_chunks; ++i) {
        const float key = chunk_rms[i];
        size_t j = i;
        while (j > 0 && chunk_rms[j - 1] > key) {
          chunk_rms[j] = chunk_rms[j - 1];
          --j;
        }
        chunk_rms[j] = key;
      }
      const float floor_rms = std::max(1.0e-5f, chunk_rms[0]);
      const float top_rms = std::max(floor_rms, chunk_rms[valid_chunks - 2]);
      m.snr_db = std::clamp(20.0f * std::log10(top_rms / floor_rms), 0.0f, 60.0f);
    } else {
      m.snr_db = m.captured ? 24.0f : 0.0f;
    }

    if (bar_has_perf_score[pass_idx][bar_idx]) {
      m.pitch_chord_accuracy = std::clamp(bar_pitch_acc[pass_idx][bar_idx], 0.0f, 1.0f);
      m.pocket_score = std::clamp(bar_pocket[pass_idx][bar_idx], 0.0f, 1.0f);
    } else {
      // Fallback signal-quality proxy if no explicit DSP bar grade was attached
      const float level_ok = (m.rms_dbfs > -42.0f && !m.clipped) ? 0.85f : 0.15f;
      m.pitch_chord_accuracy = level_ok;
      m.pocket_score = level_ok;
    }

    const float snr_norm = std::clamp(m.snr_db / 36.0f, 0.0f, 1.0f);
    float raw_score =
        100.0f * (0.45f * m.pitch_chord_accuracy + 0.35f * m.pocket_score + 0.12f * snr_norm + 0.08f);
    if (m.clipped) {
      raw_score *= 0.35f; // Heavy penalty for clipped DI takes
    }
    if (!m.captured) {
      raw_score = 0.0f;
    }
    m.composite_score = std::clamp(raw_score, 0.0f, 100.0f);
    return m;
  }
};

LoopComper::LoopComper() : impl_(std::make_unique<Impl>()) {
  init(48000.0, kMaxCompPasses, kMaxCompBars, 196608);
  impl_->startWorker();
}

LoopComper::~LoopComper() {
  if (impl_) {
    impl_->stopWorker();
  }
}

void LoopComper::init(double sample_rate,
                      size_t max_passes,
                      size_t max_bars,
                      size_t max_frames_per_bar) {
  std::lock_guard<std::mutex> plk(impl_->pool_mutex);
  impl_->sample_rate = (sample_rate > 8000.0) ? sample_rate : 48000.0;
  impl_->max_passes = std::clamp<size_t>(max_passes, 1, kMaxCompPasses);
  impl_->max_bars = std::clamp<size_t>(max_bars, 1, kMaxCompBars);
  impl_->max_frames_per_pass = impl_->max_bars * std::max<size_t>(max_frames_per_bar, 48000);
  impl_->pass_stride = impl_->max_frames_per_pass + static_cast<size_t>(2 * kSpliceGuardFrames);
  impl_->cfg.sample_rate = impl_->sample_rate;

  impl_->ram_pool.assign(impl_->max_passes * impl_->pass_stride, 0.0f);
  impl_->pass_touched.fill(false);
  impl_->clearTakes();
  {
    std::lock_guard<std::mutex> alk(impl_->audit_mutex);
    for (auto& a : impl_->take_audits) a = RiffTakeAudit{};
  }
}

void LoopComper::configureLoop(const LoopCompConfig& config) {
  std::lock_guard<std::mutex> plk(impl_->pool_mutex);
  impl_->cfg = config;
  if (config.sample_rate > 8000.0) {
    impl_->sample_rate = config.sample_rate;
  }
  impl_->live_bpm_override = 0.0;

  // Ensure pre-allocated RAM pool covers exact_frames even at ultra-slow BPM
  const double min_bpm = std::min(60.0, (config.bpm > 1.0 ? config.bpm : 120.0));
  const size_t needed_per_pass =
      static_cast<size_t>(std::llround(impl_->loopBeats() * 60.0 / min_bpm * impl_->sample_rate)) +
      4096u;
  if (needed_per_pass > impl_->max_frames_per_pass) {
    impl_->max_frames_per_pass = needed_per_pass;
    impl_->pass_stride = impl_->max_frames_per_pass + static_cast<size_t>(2 * kSpliceGuardFrames);
    impl_->ram_pool.assign(impl_->max_passes * impl_->pass_stride, 0.0f);
  }
  impl_->clearTakes();
  {
    std::lock_guard<std::mutex> alk(impl_->audit_mutex);
    for (auto& a : impl_->take_audits) a = RiffTakeAudit{};
  }
}

void LoopComper::resetTakes() noexcept {
  impl_->clearTakes();
}

void LoopComper::setLiveBpm(double live_daw_bpm) noexcept {
  if (live_daw_bpm > 1.0) {
    impl_->live_bpm_override = live_daw_bpm;
  }
}

double LoopComper::effectiveBpm() const noexcept {
  return impl_->getEffectiveBpm();
}

double LoopComper::syncLiveBpmFromShm(const NovaRiffShm* shm) noexcept {
  const double resolved = resolveEffectiveBpm(shm, impl_->cfg.bpm);
  if (shm) {
    TransportSnapshot snap{};
    if (readTransportSnapshot(shm, snap) && !snap.stale && snap.bpm > 1.0) {
      impl_->live_bpm_override = snap.bpm;
    }
  }
  return resolved;
}

const LoopCompConfig& LoopComper::config() const noexcept {
  return impl_->cfg;
}

int64_t LoopComper::exactLoopFrames() const noexcept {
  return impl_->computeExactFrames();
}

uint32_t LoopComper::numBars() const noexcept {
  return impl_->computeNumBars();
}

uint32_t LoopComper::recordedPassCount() const noexcept {
  return impl_->recorded_passes;
}

uint32_t LoopComper::activePassIndex() const noexcept {
  return impl_->active_pass;
}

void LoopComper::captureBlock(const float* mono_di,
                              size_t num_samples,
                              double block_start_ppq,
                              double bpm,
                              bool is_playing,
                              bool is_looping) noexcept {
  if (!mono_di || num_samples == 0 || !is_playing || impl_->ram_pool.empty()) {
    return;
  }
  if (bpm > 1.0) {
    impl_->live_bpm_override = bpm;
  }

  const double eff_bpm = impl_->getEffectiveBpm();
  const double loop_start = impl_->cfg.ppq_loop_start;
  const double loop_end = impl_->cfg.ppq_loop_end;
  const double loop_beats = loop_end - loop_start;
  if (loop_beats <= 0.25) {
    return;
  }

  // Detect Bitwig loop wrap-around to advance pass index cleanly (0 .. max_passes-1)
  if (is_looping && impl_->has_prev_ppq && (block_start_ppq + 0.5 * loop_beats < impl_->prev_ppq) &&
      block_start_ppq >= loop_start - 0.5 && impl_->prev_ppq <= loop_end + 0.5) {
    if (impl_->pass_touched[impl_->active_pass] &&
        (impl_->active_pass + 1u) < static_cast<uint32_t>(impl_->max_passes)) {
      const uint32_t finished_pass = impl_->active_pass;
      ++impl_->active_pass;
      // Lock-free zero-alloc trigger for off-RT analyze_riff_take() worker!
      impl_->pending_audit_mask.fetch_or(1u << finished_pass, std::memory_order_release);
    }
  }

  const double beats_per_sample = eff_bpm / (60.0 * impl_->sample_rate);
  const int64_t exact_frames = impl_->computeExactFrames();

  for (size_t i = 0; i < num_samples; ++i) {
    double cur_ppq = block_start_ppq + static_cast<double>(i) * beats_per_sample;
    uint32_t target_pass = impl_->active_pass;

    if (is_looping && cur_ppq >= loop_end) {
      // Sample crossed loop boundary mid-block!
      const double wrapped = loop_start + std::fmod(cur_ppq - loop_start, loop_beats);
      // Also write post-loop guard margin on current pass before advancing
      const int64_t guard_idx =
          exact_frames +
          std::llround((cur_ppq - loop_end) * (60.0 / eff_bpm) * impl_->sample_rate);
      if (guard_idx >= exact_frames && guard_idx < exact_frames + kSpliceGuardFrames) {
        impl_->passPtr(target_pass)[guard_idx] = mono_di[i];
      }
      if ((target_pass + 1u) < static_cast<uint32_t>(impl_->max_passes)) {
        target_pass += 1u;
      }
      cur_ppq = wrapped;
    }

    if (cur_ppq < loop_start - 0.25 || cur_ppq >= loop_end) {
      continue;
    }

    const int64_t frame_offset =
        std::llround(((cur_ppq - loop_start) / loop_beats) * static_cast<double>(exact_frames));
    if (frame_offset >= -kSpliceGuardFrames && frame_offset < exact_frames) {
      impl_->passPtr(target_pass)[frame_offset] = mono_di[i];
      if (frame_offset >= 0) {
        impl_->pass_touched[target_pass] = true;
        if (target_pass + 1u > impl_->recorded_passes) {
          impl_->recorded_passes = target_pass + 1u;
        }
        // Populate next pass pre-guard from tail of current pass for seamless wrap splices
        if (frame_offset >= exact_frames - kSpliceGuardFrames &&
            (target_pass + 1u) < static_cast<uint32_t>(impl_->max_passes)) {
          impl_->passPtr(target_pass + 1u)[frame_offset - exact_frames] = mono_di[i];
        }
      }
    }
  }

  const double block_end_ppq =
      block_start_ppq + static_cast<double>(num_samples) * beats_per_sample;
  if (is_looping && block_end_ppq >= loop_end) {
    if (impl_->pass_touched[impl_->active_pass] &&
        (impl_->active_pass + 1u) < static_cast<uint32_t>(impl_->max_passes)) {
      const uint32_t finished_pass = impl_->active_pass;
      ++impl_->active_pass;
      // Lock-free zero-alloc trigger for off-RT analyze_riff_take() worker!
      impl_->pending_audit_mask.fetch_or(1u << finished_pass, std::memory_order_release);
    }
    impl_->prev_ppq = loop_start + std::fmod(block_end_ppq - loop_start, loop_beats);
  } else {
    impl_->prev_ppq = block_end_ppq;
  }
  impl_->has_prev_ppq = true;
}

bool LoopComper::writePassSamples(size_t pass_index,
                                  int64_t loop_frame_offset,
                                  const float* mono_di,
                                  size_t num_samples) noexcept {
  if (!mono_di || num_samples == 0 || pass_index >= impl_->max_passes || impl_->ram_pool.empty()) {
    return false;
  }
  const int64_t min_idx = -kSpliceGuardFrames;
  const int64_t max_idx =
      static_cast<int64_t>(impl_->max_frames_per_pass) + kSpliceGuardFrames;

  float* dst = impl_->passPtr(pass_index);
  bool wrote_any = false;
  for (size_t i = 0; i < num_samples; ++i) {
    const int64_t idx = loop_frame_offset + static_cast<int64_t>(i);
    if (idx >= min_idx && idx < max_idx) {
      dst[idx] = mono_di[i];
      if (idx >= 0) {
        wrote_any = true;
      }
    }
  }
  if (wrote_any) {
    impl_->pass_touched[pass_index] = true;
    if (static_cast<uint32_t>(pass_index + 1) > impl_->recorded_passes) {
      impl_->recorded_passes = static_cast<uint32_t>(pass_index + 1);
    }
  }
  return wrote_any;
}

void LoopComper::setBarPerformanceScore(size_t pass_index,
                                        size_t bar_index,
                                        float pitch_chord_accuracy,
                                        float pocket_score) noexcept {
  if (pass_index >= kMaxCompPasses || bar_index >= kMaxCompBars) {
    return;
  }
  impl_->bar_has_perf_score[pass_index][bar_index] = true;
  impl_->bar_pitch_acc[pass_index][bar_index] = std::clamp(pitch_chord_accuracy, 0.0f, 1.0f);
  impl_->bar_pocket[pass_index][bar_index] = std::clamp(pocket_score, 0.0f, 1.0f);
}

BarTakeMetrics LoopComper::getBarMetrics(size_t pass_index, size_t bar_index) const noexcept {
  return impl_->analyzeBar(pass_index, bar_index);
}

void LoopComper::set_take_starred(int pass_idx, bool v) noexcept {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return;
  impl_->take_starred[static_cast<size_t>(pass_idx)].store(v, std::memory_order_release);
}

void LoopComper::set_take_trashed(int pass_idx, bool v) noexcept {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return;
  impl_->take_trashed[static_cast<size_t>(pass_idx)].store(v, std::memory_order_release);
}

bool LoopComper::is_take_starred(int pass_idx) const noexcept {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return false;
  return impl_->take_starred[static_cast<size_t>(pass_idx)].load(std::memory_order_acquire);
}

bool LoopComper::is_take_trashed(int pass_idx) const noexcept {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return false;
  return impl_->take_trashed[static_cast<size_t>(pass_idx)].load(std::memory_order_acquire);
}

void LoopComper::apply_external_audits(const std::vector<RiffBarAudit>& audits) {
  std::lock_guard<std::mutex> lk(impl_->audit_mutex);
  impl_->external_audits = audits;
}

void LoopComper::clear_external_audits() {
  std::lock_guard<std::mutex> lk(impl_->audit_mutex);
  impl_->external_audits.clear();
}

std::vector<RiffBarAudit> LoopComper::get_external_audits() const {
  std::lock_guard<std::mutex> lk(impl_->audit_mutex);
  return impl_->external_audits;
}

bool LoopComper::has_take_audit(int pass_idx) const noexcept {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return false;
  return impl_->take_audit_ready[static_cast<size_t>(pass_idx)].load(std::memory_order_acquire);
}

RiffTakeAudit LoopComper::get_take_audit(int pass_idx) const {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return RiffTakeAudit{};
  std::lock_guard<std::mutex> lk(impl_->audit_mutex);
  return impl_->take_audits[static_cast<size_t>(pass_idx)];
}

std::vector<RiffBarAudit> LoopComper::get_effective_bar_audits() const {
  const uint32_t n_bars = impl_->computeNumBars();
  const auto winners = selectWinningPasses();

  std::lock_guard<std::mutex> lk(impl_->audit_mutex);
  std::vector<RiffBarAudit> merged;
  merged.reserve(std::max<size_t>(n_bars, impl_->external_audits.size()));

  for (uint32_t b = 0; b < n_bars; ++b) {
    // External overlay cues (from bin/nova-audit-riff --push-overlay) override matching bar_index
    bool found_ext = false;
    for (const auto& ext : impl_->external_audits) {
      if (ext.bar_index == static_cast<int>(b)) {
        merged.push_back(ext);
        found_ext = true;
        break;
      }
    }
    if (found_ext) continue;

    const size_t w = winners[b];
    if (w < kMaxCompPasses && impl_->take_audit_ready[w].load(std::memory_order_acquire)) {
      const auto& ta = impl_->take_audits[w];
      if (b < ta.bar_audits.size()) {
        merged.push_back(ta.bar_audits[b]);
        continue;
      }
    }
    // Fallback: latest pass that has an audit for bar b
    for (int p = static_cast<int>(impl_->recorded_passes) - 1; p >= 0; --p) {
      const size_t pi = static_cast<size_t>(p);
      if (pi < kMaxCompPasses && impl_->take_audit_ready[pi].load(std::memory_order_acquire)) {
        const auto& ta = impl_->take_audits[pi];
        if (b < ta.bar_audits.size()) {
          merged.push_back(ta.bar_audits[b]);
          break;
        }
      }
    }
  }

  // Append any external audits whose bar_index lies outside [0..n_bars-1]
  for (const auto& ext : impl_->external_audits) {
    if (ext.bar_index < 0 || static_cast<uint32_t>(ext.bar_index) >= n_bars) {
      merged.push_back(ext);
    }
  }

  return merged;
}

void LoopComper::finalize_pass_audit(int pass_idx) {
  if (pass_idx < 0 || static_cast<size_t>(pass_idx) >= kMaxCompPasses) return;
  impl_->pending_audit_mask.fetch_and(~(1u << static_cast<uint32_t>(pass_idx)),
                                      std::memory_order_acq_rel);
  impl_->runAuditForPass(static_cast<size_t>(pass_idx));
}

void LoopComper::wait_for_pending_audits() {
  impl_->drainPendingAudits();
  for (int i = 0; i < 100 && impl_->worker_busy.load(std::memory_order_acquire); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

std::array<uint8_t, kMaxCompBars> LoopComper::selectWinningPasses(
    std::array<float, kMaxCompBars>* out_bar_scores_pct) const noexcept {
  std::array<uint8_t, kMaxCompBars> winners{};
  if (out_bar_scores_pct) {
    out_bar_scores_pct->fill(0.0f);
  }

  const uint32_t n_bars = impl_->computeNumBars();
  const uint32_t n_passes = std::max<uint32_t>(1u, impl_->recorded_passes);
  const int64_t exact_frames = impl_->computeExactFrames();

  uint8_t prev_winner = 0;
  for (uint32_t b = 0; b < n_bars; ++b) {
    const int64_t boundary = std::llround(
        static_cast<double>(b) * static_cast<double>(exact_frames) / static_cast<double>(n_bars));

    // Check if at least one non-trashed captured pass (and one non-trashed unclipped pass) exists
    bool any_non_trashed = false;
    bool any_unclipped = false;
    for (uint32_t p = 0; p < n_passes; ++p) {
      const BarTakeMetrics m = impl_->analyzeBar(p, b);
      if (!m.captured) continue;
      const bool trashed = impl_->take_trashed[p].load(std::memory_order_acquire);
      if (!trashed) {
        any_non_trashed = true;
        const bool audit_clip =
            impl_->bar_audit_valid[p][b].load(std::memory_order_acquire) &&
            impl_->bar_audit_clipped[p][b].load(std::memory_order_relaxed);
        if (!m.clipped && !audit_clip) {
          any_unclipped = true;
        }
      }
    }

    uint8_t best_p = 0;
    float best_rank_score = -1.0f;
    float best_reported_score = 0.0f;

    for (uint32_t p = 0; p < n_passes; ++p) {
      const BarTakeMetrics m = impl_->analyzeBar(p, b);
      if (!m.captured) {
        continue;
      }
      const bool trashed = impl_->take_trashed[p].load(std::memory_order_acquire);
      if (any_non_trashed && trashed) {
        continue; // Skip trashed takes
      }
      const bool has_audit = impl_->bar_audit_valid[p][b].load(std::memory_order_acquire);
      const bool is_clipped =
          m.clipped || (has_audit && impl_->bar_audit_clipped[p][b].load(std::memory_order_relaxed));
      if (any_unclipped && is_clipped) {
        continue; // Strictly prefer unclipped takes
      }

      // Compute 0.08 boundary continuity term against previous bar's winner
      float continuity = 1.0f;
      if (b > 0 && p != prev_winner && impl_->pass_touched[prev_winner]) {
        double e_prev = 0.0;
        double e_curr = 0.0;
        constexpr int64_t kWin = 240; // 5 ms boundary RMS match
        for (int64_t k = -kWin; k < 0; ++k) {
          const float sp = impl_->readPassClamped(prev_winner, boundary + k, exact_frames);
          e_prev += static_cast<double>(sp) * static_cast<double>(sp);
        }
        for (int64_t k = 0; k < kWin; ++k) {
          const float sc = impl_->readPassClamped(p, boundary + k, exact_frames);
          e_curr += static_cast<double>(sc) * static_cast<double>(sc);
        }
        const double rms_p = std::sqrt(e_prev / static_cast<double>(kWin)) + 1e-4;
        const double rms_c = std::sqrt(e_curr / static_cast<double>(kWin)) + 1e-4;
        const double db_diff = std::fabs(20.0 * std::log10(rms_c / rms_p));
        continuity = static_cast<float>(std::clamp(1.0 - db_diff / 24.0, 0.2, 1.0));
      } else if (b > 0 && p == prev_winner) {
        continuity = 1.0f; // Same-pass continuity bonus
      }

      const float snr_norm = std::clamp(m.snr_db / 36.0f, 0.0f, 1.0f);
      float score = 100.0f * (0.45f * m.pitch_chord_accuracy + 0.35f * m.pocket_score +
                              0.12f * snr_norm + 0.08f * continuity);

      if (is_clipped) {
        score *= 0.35f;
      }

      // Penalize severe open-string rest bleed, heavy sharp-fretting bias, and fret buzz
      if (has_audit) {
        const float rest_bleed = impl_->bar_audit_rest_bleed_db[p][b].load(std::memory_order_relaxed);
        const float cents_bias = std::fabs(impl_->bar_audit_cents_bias[p][b].load(std::memory_order_relaxed));
        const float fret_buzz = impl_->bar_audit_fret_buzz[p][b].load(std::memory_order_relaxed);
        if (rest_bleed > -30.0f) {
          score -= std::clamp((rest_bleed + 30.0f) * 1.5f, 0.0f, 22.0f);
        }
        if (cents_bias > 14.0f) {
          score -= std::clamp((cents_bias - 14.0f) * 1.25f, 0.0f, 20.0f);
        }
        if (fret_buzz > 0.35f) {
          score -= std::clamp((fret_buzz - 0.35f) * 35.0f, 0.0f, 14.0f);
        }
      }

      float rank_score = std::max(0.0f, score);
      if (impl_->take_starred[p].load(std::memory_order_acquire)) {
        rank_score += 8.0f; // +0.08 boost on normalized [0..1] scale for starred takes
      }

      if (rank_score > best_rank_score) {
        best_rank_score = rank_score;
        best_reported_score = std::clamp(rank_score, 0.0f, 100.0f);
        best_p = static_cast<uint8_t>(p);
      }
    }

    winners[b] = best_p;
    prev_winner = best_p;
    if (out_bar_scores_pct) {
      (*out_bar_scores_pct)[b] = best_reported_score;
    }
  }

  return winners;
}

bool LoopComper::stitchComp(const uint8_t* explicit_winners_per_bar,
                            std::vector<float>& out_mono_pcm,
                            CompStitchResult& out_result) const {
  out_result = CompStitchResult{};
  const uint32_t n_bars = impl_->computeNumBars();
  const int64_t exact_frames = impl_->computeExactFrames();
  if (n_bars == 0 || exact_frames <= 0 || impl_->recorded_passes == 0) {
    return false;
  }

  out_result.exact_frames = exact_frames;
  out_result.num_bars = n_bars;
  out_result.num_passes_recorded = impl_->recorded_passes;

  std::array<float, kMaxCompBars> auto_scores{};
  const auto auto_winners = selectWinningPasses(&auto_scores);
  float score_sum = 0.0f;
  for (uint32_t b = 0; b < n_bars; ++b) {
    uint8_t w = auto_winners[b];
    if (explicit_winners_per_bar) {
      w = std::min<uint8_t>(explicit_winners_per_bar[b],
                            static_cast<uint8_t>(impl_->max_passes - 1));
    }
    out_result.winning_pass_per_bar[b] = w;
    const BarTakeMetrics bm = impl_->analyzeBar(w, b);
    out_result.bar_scores_pct[b] = explicit_winners_per_bar ? bm.composite_score : auto_scores[b];
    score_sum += out_result.bar_scores_pct[b];
  }
  out_result.comp_score_pct = score_sum / static_cast<float>(n_bars);

  out_mono_pcm.assign(static_cast<size_t>(exact_frames), 0.0f);

  const int64_t search_radius = std::max<int64_t>(
      16, std::llround(static_cast<double>(impl_->cfg.splice_search_ms) * 0.001 * impl_->sample_rate));
  const int64_t xfade_len = std::max<int64_t>(
      32, std::llround(static_cast<double>(impl_->cfg.crossfade_ms) * 0.001 * impl_->sample_rate));
  const int64_t half_xfade = xfade_len / 2;

  // Nominal bar boundaries B[0..n_bars]
  std::array<int64_t, kMaxCompBars + 1> bar_bounds{};
  for (uint32_t b = 0; b <= n_bars; ++b) {
    bar_bounds[b] = std::llround(static_cast<double>(b) * static_cast<double>(exact_frames) /
                                 static_cast<double>(n_bars));
  }

  // Choose optimal splice center s_b in [B_b - 12ms, B_b + 12ms] for each bar transition b = 1..n_bars-1
  std::array<int64_t, kMaxCompBars + 1> splice_centers = bar_bounds;
  out_result.splice_offsets_samples.fill(0);

  for (uint32_t b = 1; b < n_bars; ++b) {
    const uint8_t p_prev = out_result.winning_pass_per_bar[b - 1];
    const uint8_t p_curr = out_result.winning_pass_per_bar[b];
    const int64_t nominal = bar_bounds[b];
    if (p_prev == p_curr) {
      splice_centers[b] = nominal;
      continue;
    }

    // Keep crossfade strictly on/before the upcoming bar's downbeat [nominal - search_radius .. nominal - half_xfade]
    // so p_prev never bleeds past the barline into bar b's downbeat transient!
    const int64_t lo = std::max<int64_t>(bar_bounds[b - 1] + half_xfade + 8,
                                         nominal - std::max<int64_t>(search_radius, half_xfade + 64));
    const int64_t hi = std::max<int64_t>(lo, nominal - half_xfade - 4);

    int64_t best_s = nominal;
    double best_cost = 1e30;

    // Step by 2 samples for coarse scan, refine +-2 samples around best zero-crossing + phase match
    for (int64_t s = lo; s <= hi; ++s) {
      const float a0 = impl_->readPassClamped(p_prev, s - 1, exact_frames);
      const float a1 = impl_->readPassClamped(p_prev, s, exact_frames);
      const float b0 = impl_->readPassClamped(p_curr, s - 1, exact_frames);
      const float b1 = impl_->readPassClamped(p_curr, s, exact_frames);

      // Prefer near-zero amplitude & matching slope polarity
      const bool zc_a = (a0 <= 0.0f && a1 >= 0.0f) || (a0 >= 0.0f && a1 <= 0.0f);
      const bool zc_b = (b0 <= 0.0f && b1 >= 0.0f) || (b0 >= 0.0f && b1 <= 0.0f);
      const float slope_a = a1 - a0;
      const float slope_b = b1 - b0;
      const bool same_slope = (slope_a * slope_b) >= 0.0f;

      // Short 64-sample local phase correlation & energy check around s
      double dot = 0.0, ea = 1e-10, eb = 1e-10;
      for (int64_t k = -32; k < 32; k += 2) {
        const double va = static_cast<double>(impl_->readPassClamped(p_prev, s + k, exact_frames));
        const double vb = static_cast<double>(impl_->readPassClamped(p_curr, s + k, exact_frames));
        dot += va * vb;
        ea += va * va;
        eb += vb * vb;
      }
      const double norm_corr = dot / std::sqrt(ea * eb); // -1 .. +1
      const double local_rms = std::sqrt(0.5 * (ea + eb) / 32.0);
      const double val_diff = std::fabs(static_cast<double>(a1 - b1));

      double cost = 2.5 * val_diff + 0.8 * local_rms + 0.45 * (1.0 - norm_corr);
      if (zc_a && zc_b && same_slope) {
        cost *= 0.45;
      } else if ((zc_a || zc_b) && same_slope) {
        cost *= 0.72;
      }
      // Gentle tie-breaker toward nominal barline
      cost += 0.02 * (static_cast<double>(std::llabs(s - nominal)) /
                      static_cast<double>(std::max<int64_t>(1, search_radius)));

      if (cost < best_cost) {
        best_cost = cost;
        best_s = s;
      }
    }

    splice_centers[b] = best_s;
    out_result.splice_offsets_samples[b] = static_cast<int32_t>(best_s - nominal);
  }

  // Fill base bars using chosen splice centers, then apply 15 ms equal-power (sin/cos) crossfades!
  for (uint32_t b = 0; b < n_bars; ++b) {
    const uint8_t pass_idx = out_result.winning_pass_per_bar[b];
    const int64_t start = (b == 0) ? 0 : splice_centers[b];
    const int64_t end = (b + 1 == n_bars) ? exact_frames : splice_centers[b + 1];
    for (int64_t n = start; n < end; ++n) {
      out_mono_pcm[static_cast<size_t>(n)] = impl_->readPassClamped(pass_idx, n, exact_frames);
    }
  }

  for (uint32_t b = 1; b < n_bars; ++b) {
    const uint8_t p_prev = out_result.winning_pass_per_bar[b - 1];
    const uint8_t p_curr = out_result.winning_pass_per_bar[b];
    if (p_prev == p_curr) {
      continue;
    }
    const int64_t center = splice_centers[b];
    const int64_t xf_start = std::max<int64_t>(0, center - half_xfade);
    const int64_t xf_end = std::min<int64_t>(exact_frames, xf_start + xfade_len);
    const int64_t actual_len = xf_end - xf_start;
    if (actual_len <= 1) {
      continue;
    }

    // Check micro-phase alignment (+-24 samples = +-0.5ms) in case sustained tones were slightly
    // out-of-phase at the splice center, tapering lag smoothly back to 0 at xf_end!
    int64_t best_lag = 0;
    double best_dot = -1e30;
    for (int64_t lag = -24; lag <= 24; ++lag) {
      double d = 0.0;
      for (int64_t k = 0; k < actual_len; k += 4) {
        const float sp = impl_->readPassClamped(p_prev, xf_start + k, exact_frames);
        const float sc = impl_->readPassClamped(p_curr, xf_start + k + lag, exact_frames);
        d += static_cast<double>(sp) * static_cast<double>(sc);
      }
      if (d > best_dot) {
        best_dot = d;
        best_lag = lag;
      }
    }

    for (int64_t k = 0; k < actual_len; ++k) {
      const double t = static_cast<double>(k) / static_cast<double>(actual_len - 1);
      // Equal-power sin/cos crossfade (cos^2 + sin^2 == 1)
      const float g_out = static_cast<float>(std::cos(0.5 * kPi * t));
      const float g_in = static_cast<float>(std::sin(0.5 * kPi * t));

      const float s_prev = impl_->readPassClamped(p_prev, xf_start + k, exact_frames);
      // Smoothly relax any micro-lag to 0.0 across the crossfade so beat timing is 100% unchanged
      const double frac_pos =
          static_cast<double>(xf_start + k) + (1.0 - t) * static_cast<double>(best_lag);
      const int64_t idx0 = static_cast<int64_t>(std::floor(frac_pos));
      const float frac = static_cast<float>(frac_pos - static_cast<double>(idx0));
      const float c0 = impl_->readPassClamped(p_curr, idx0, exact_frames);
      const float c1 = impl_->readPassClamped(p_curr, idx0 + 1, exact_frames);
      const float s_curr = c0 + frac * (c1 - c0);

      out_mono_pcm[static_cast<size_t>(xf_start + k)] = g_out * s_prev + g_in * s_curr;
    }
  }

  // 2. 85 Hz 2nd-Order Butterworth Rumble HPF (pre-warmed on mirrored lead-in for zero start click)
  if (impl_->cfg.rumble_hpf_hz > 10.0f) {
    ButterworthHpf2 hpf{};
    hpf.configure(impl_->cfg.rumble_hpf_hz, impl_->sample_rate);
    const int64_t warm = std::min<int64_t>(512, exact_frames);
    const uint8_t p0 = out_result.winning_pass_per_bar[0];
    for (int64_t n = -warm; n < 0; ++n) {
      hpf.process(impl_->readPassClamped(p0, n, exact_frames));
    }
    for (int64_t n = 0; n < exact_frames; ++n) {
      out_mono_pcm[static_cast<size_t>(n)] = hpf.process(out_mono_pcm[static_cast<size_t>(n)]);
    }
  }

  // 3. Soft -14 dB silent-gap floor reduction (with 4 ms lookahead so note attacks are 100% preserved)
  if (impl_->cfg.silent_gap_reduction_db < -0.5f) {
    const float floor_gain = dbToLin(impl_->cfg.silent_gap_reduction_db); // -14 dB -> ~0.1995
    const float thresh_lin = dbToLin(impl_->cfg.silent_gap_threshold_db); // -45 dB -> ~0.00562
    const int64_t lookahead =
        std::max<int64_t>(1, std::llround(0.004 * impl_->sample_rate)); // 4 ms lookahead
    const float att_coeff = static_cast<float>(std::exp(-1.0 / (0.0025 * impl_->sample_rate)));
    const float rel_coeff = static_cast<float>(std::exp(-1.0 / (0.035 * impl_->sample_rate)));
    const float gain_smooth = static_cast<float>(std::exp(-1.0 / (0.006 * impl_->sample_rate)));

    float env = 0.0f;
    float smoothed_gain = 1.0f;
    for (int64_t n = 0; n < exact_frames; ++n) {
      // Max absolute value in small 16-sample lookahead peek
      float peek = std::fabs(out_mono_pcm[static_cast<size_t>(n)]);
      const int64_t la_idx = std::min<int64_t>(exact_frames - 1, n + lookahead);
      peek = std::max(peek, std::fabs(out_mono_pcm[static_cast<size_t>(la_idx)]));

      env = (peek > env) ? (att_coeff * env + (1.0f - att_coeff) * peek)
                         : (rel_coeff * env + (1.0f - rel_coeff) * peek);

      float target_gain = 1.0f;
      if (env < thresh_lin) {
        // Smooth soft-knee expansion between [0.25*thresh .. thresh] -> [floor_gain .. 1.0]
        const float ratio = std::clamp((env - 0.2f * thresh_lin) / (0.8f * thresh_lin), 0.0f, 1.0f);
        const float smooth_t = ratio * ratio * (3.0f - 2.0f * ratio);
        target_gain = floor_gain + smooth_t * (1.0f - floor_gain);
      }
      smoothed_gain = gain_smooth * smoothed_gain + (1.0f - gain_smooth) * target_gain;
      out_mono_pcm[static_cast<size_t>(n)] *= smoothed_gain;
    }
  }

  // 4. -1.5 dBFS Peak Ceiling (smooth lookahead gain limiter + exact hard safety clamp at -1.5 dBFS)
  const float ceiling_lin = dbToLin(impl_->cfg.ceiling_dbfs); // -1.5 dBFS -> 0.84139514f
  float raw_peak = 0.0f;
  for (int64_t n = 0; n < exact_frames; ++n) {
    raw_peak = std::max(raw_peak, std::fabs(out_mono_pcm[static_cast<size_t>(n)]));
  }
  if (raw_peak > ceiling_lin && raw_peak > 1e-9f) {
    // Clean transparent gain scale + soft-knee safety so dynamic punch and waveform phase stay pristine
    const float scale = ceiling_lin / raw_peak;
    for (int64_t n = 0; n < exact_frames; ++n) {
      out_mono_pcm[static_cast<size_t>(n)] =
          std::clamp(out_mono_pcm[static_cast<size_t>(n)] * scale, -ceiling_lin, ceiling_lin);
    }
  }

  // Measure final peak_dbfs and max splice discontinuity around every bar splice zone
  float final_peak = 0.0f;
  for (int64_t n = 0; n < exact_frames; ++n) {
    final_peak = std::max(final_peak, std::fabs(out_mono_pcm[static_cast<size_t>(n)]));
  }
  out_result.peak_dbfs = linToDb(final_peak);

  float max_disc = 0.0f;
  for (uint32_t b = 1; b < n_bars; ++b) {
    const int64_t center = splice_centers[b];
    const int64_t z0 = std::max<int64_t>(1, center - half_xfade - 4);
    const int64_t z1 = std::min<int64_t>(exact_frames - 1, center + half_xfade + 4);
    for (int64_t n = z0; n <= z1; ++n) {
      const float step =
          std::fabs(out_mono_pcm[static_cast<size_t>(n)] - out_mono_pcm[static_cast<size_t>(n - 1)]);
      if (step > max_disc) {
        max_disc = step;
      }
    }
  }
  out_result.max_splice_discontinuity = max_disc;
  out_result.ok = true;
  return true;
}

bool LoopComper::writeMonoWav24(const std::string& wav_path,
                                const float* samples,
                                size_t num_frames,
                                uint32_t sample_rate) {
  if (wav_path.empty() || !samples || num_frames == 0) {
    return false;
  }

  FILE* fp = std::fopen(wav_path.c_str(), "wb");
  if (!fp) {
    return false;
  }

  const uint32_t data_bytes = static_cast<uint32_t>(num_frames * 3u);
  const uint32_t riff_chunk_size = 36u + data_bytes;
  const uint32_t byte_rate = sample_rate * 3u;

  uint8_t header[44] = {};
  std::memcpy(header + 0, "RIFF", 4);
  writeLe32(header + 4, riff_chunk_size);
  std::memcpy(header + 8, "WAVE", 4);
  std::memcpy(header + 12, "fmt ", 4);
  writeLe32(header + 16, 16u);          // PCM fmt chunk size
  writeLe16(header + 20, 1u);           // AudioFormat = 1 (PCM)
  writeLe16(header + 22, 1u);           // NumChannels = 1 (Mono)
  writeLe32(header + 24, sample_rate);  // SampleRate = 48000
  writeLe32(header + 28, byte_rate);    // ByteRate = 144000
  writeLe16(header + 32, 3u);           // BlockAlign = 3 bytes
  writeLe16(header + 34, 24u);          // BitsPerSample = 24
  std::memcpy(header + 36, "data", 4);
  writeLe32(header + 40, data_bytes);

  if (std::fwrite(header, 1, sizeof(header), fp) != sizeof(header)) {
    std::fclose(fp);
    return false;
  }

  constexpr size_t kChunkFrames = 4096;
  std::array<uint8_t, kChunkFrames * 3> pcm_buf{};
  size_t offset = 0;
  while (offset < num_frames) {
    const size_t batch = std::min<size_t>(kChunkFrames, num_frames - offset);
    for (size_t i = 0; i < batch; ++i) {
      const double clamped = std::clamp(static_cast<double>(samples[offset + i]), -1.0, 1.0);
      int32_t q = static_cast<int32_t>(std::llround(clamped * 8388607.0));
      q = std::clamp<int32_t>(q, -8388608, 8388607);
      const uint32_t u = static_cast<uint32_t>(q);
      pcm_buf[3 * i + 0] = static_cast<uint8_t>(u & 0xFFu);
      pcm_buf[3 * i + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
      pcm_buf[3 * i + 2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    }
    if (std::fwrite(pcm_buf.data(), 1, batch * 3, fp) != batch * 3) {
      std::fclose(fp);
      return false;
    }
    offset += batch;
  }

  std::fclose(fp);
  return true;
}

bool LoopComper::stitchAndWriteWav24(const std::string& wav_path,
                                     const uint8_t* explicit_winners_per_bar,
                                     CompStitchResult& out_result) const {
  std::vector<float> pcm;
  if (!stitchComp(explicit_winners_per_bar, pcm, out_result)) {
    return false;
  }
  const uint32_t sr = static_cast<uint32_t>(std::lround(impl_->sample_rate));
  if (!writeMonoWav24(wav_path, pcm.data(), pcm.size(), sr)) {
    out_result.ok = false;
    return false;
  }
  out_result.wav_path = wav_path;
  return true;
}

} // namespace nova_riff
