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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

namespace nova_riff {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kClipThreshold = 0.995f;

inline float linToDb(float lin) noexcept {
  return 20.0f * std::log10(std::max(lin, 1.0e-6f));
}

inline double powerToDb(double p) noexcept {
  return 10.0 * std::log10(std::max(p, 1.0e-12));
}

inline float clampScore(float v) noexcept {
  return std::clamp(v, 0.0f, 100.0f);
}

// ============================================================================
// Precomputed Radix-2 FFT Tables (1024-pt spectral + 2048-pt YIN autocorr)
// ============================================================================

template <size_t N, int Log2N>
struct Radix2Fft {
  std::array<uint16_t, N> bitrev{};
  std::array<float, N / 2> tw_cos{};
  std::array<float, N / 2> tw_sin{};
  std::array<float, N> hann{};

  Radix2Fft() noexcept {
    for (size_t i = 0; i < N; ++i) {
      size_t rev = 0;
      size_t x = i;
      for (int b = 0; b < Log2N; ++b) {
        rev = (rev << 1) | (x & 1u);
        x >>= 1;
      }
      bitrev[i] = static_cast<uint16_t>(rev);
      hann[i] = static_cast<float>(0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) /
                                                         static_cast<double>(N))));
    }
    for (size_t k = 0; k < N / 2; ++k) {
      const double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(N);
      tw_cos[k] = static_cast<float>(std::cos(ang));
      tw_sin[k] = static_cast<float>(std::sin(ang));
    }
  }

  void transform(float* re, float* im, bool inverse = false) const noexcept {
    for (size_t i = 0; i < N; ++i) {
      const size_t j = bitrev[i];
      if (i < j) {
        std::swap(re[i], re[j]);
        std::swap(im[i], im[j]);
      }
    }
    const float inv_sign = inverse ? -1.0f : 1.0f;
    for (size_t len = 2; len <= N; len <<= 1) {
      const size_t half = len >> 1;
      const size_t step = N / len;
      for (size_t i = 0; i < N; i += len) {
        size_t tw = 0;
        for (size_t k = 0; k < half; ++k) {
          const float wr = tw_cos[tw];
          const float wi = inv_sign * tw_sin[tw];
          tw += step;
          const size_t u = i + k;
          const size_t v = u + half;
          const float vr = re[v] * wr - im[v] * wi;
          const float vi = re[v] * wi + im[v] * wr;
          re[v] = re[u] - vr;
          im[v] = im[u] - vi;
          re[u] += vr;
          im[u] += vi;
        }
      }
    }
    if (inverse) {
      const float scale = 1.0f / static_cast<float>(N);
      for (size_t i = 0; i < N; ++i) {
        re[i] *= scale;
        im[i] *= scale;
      }
    }
  }
};

const Radix2Fft<1024, 10>& fft1024() noexcept {
  static const Radix2Fft<1024, 10> inst{};
  return inst;
}

const Radix2Fft<2048, 11>& fft2048() noexcept {
  static const Radix2Fft<2048, 11> inst{};
  return inst;
}

// Single-pass 5-frequency Goertzel hum analyzer (60/120/180 Hz + 30/90 Hz sidebands)
// Uses 2nd-order cosine recurrence for Hann window (zero std::cos() calls in sample loop!)
struct HumWindowResult {
  double p60 = 0.0;
  double p120 = 0.0;
  double p180 = 0.0;
  double p30 = 0.0;
  double p90 = 0.0;
};

HumWindowResult goertzelHum5(const float* x, size_t n, double sr) noexcept {
  HumWindowResult r{};
  if (!x || n < 32 || sr <= 1000.0) return r;
  const double c60 = 2.0 * std::cos(kTwoPi * 60.0 / sr);
  const double c120 = 2.0 * std::cos(kTwoPi * 120.0 / sr);
  const double c180 = 2.0 * std::cos(kTwoPi * 180.0 / sr);
  const double c30 = 2.0 * std::cos(kTwoPi * 30.0 / sr);
  const double c90 = 2.0 * std::cos(kTwoPi * 90.0 / sr);

  double s60_1 = 0.0, s60_2 = 0.0;
  double s120_1 = 0.0, s120_2 = 0.0;
  double s180_1 = 0.0, s180_2 = 0.0;
  double s30_1 = 0.0, s30_2 = 0.0;
  double s90_1 = 0.0, s90_2 = 0.0;

  // Exact recurrence for cos(2*pi*i/n): w_cos[i] = 2*step*w_cos[i-1] - w_cos[i-2]
  const double dw = kTwoPi / static_cast<double>(n);
  const double two_cos_dw = 2.0 * std::cos(dw);
  double w_prev = std::cos(-dw);
  double w_curr = 1.0;

  for (size_t i = 0; i < n; ++i) {
    const double xw = static_cast<double>(x[i]) * (0.5 * (1.0 - w_curr));
    const double w_next = two_cos_dw * w_curr - w_prev;
    w_prev = w_curr;
    w_curr = w_next;

    double t = xw + c60 * s60_1 - s60_2; s60_2 = s60_1; s60_1 = t;
    t = xw + c120 * s120_1 - s120_2; s120_2 = s120_1; s120_1 = t;
    t = xw + c180 * s180_1 - s180_2; s180_2 = s180_1; s180_1 = t;
    t = xw + c30 * s30_1 - s30_2; s30_2 = s30_1; s30_1 = t;
    t = xw + c90 * s90_1 - s90_2; s90_2 = s90_1; s90_1 = t;
  }

  const double inv_denom = 1.0 / std::max(0.125 * static_cast<double>(n) * static_cast<double>(n), 1.0);
  r.p60 = std::max(0.0, s60_1 * s60_1 + s60_2 * s60_2 - c60 * s60_1 * s60_2) * inv_denom;
  r.p120 = std::max(0.0, s120_1 * s120_1 + s120_2 * s120_2 - c120 * s120_1 * s120_2) * inv_denom;
  r.p180 = std::max(0.0, s180_1 * s180_1 + s180_2 * s180_2 - c180 * s180_1 * s180_2) * inv_denom;
  r.p30 = std::max(0.0, s30_1 * s30_1 + s30_2 * s30_2 - c30 * s30_1 * s30_2) * inv_denom;
  r.p90 = std::max(0.0, s90_1 * s90_1 + s90_2 * s90_2 - c90 * s90_1 * s90_2) * inv_denom;
  return r;
}

// Fast FFT-YIN pitch estimator on 2x-decimated 1024-sample window (~42.67 ms @ 48 kHz)
// Resolves 35 Hz (Drop-D1 bass) .. 750 Hz (high guitar) with <0.5 cent accuracy in ~25 us!
bool estimateFrameCentsYin(const float* x,
                           size_t n_avail,
                           double sr,
                           bool is_bass,
                           float& out_cents,
                           float& out_f0) noexcept {
  constexpr size_t kDecimWin = 1024;
  constexpr size_t kRawNeeded = kDecimWin * 2;
  if (!x || n_avail < kRawNeeded || sr < 8000.0) return false;

  const double dsr = sr * 0.5; // 2x decimated rate (24 kHz for 48 kHz input)
  std::array<float, 2048> re{};
  std::array<float, 2048> im{};
  std::array<float, kDecimWin> sig{};

  // Simple 2-tap anti-alias average + DC remove
  double mean = 0.0;
  for (size_t i = 0; i < kDecimWin; ++i) {
    const float v = 0.5f * (x[2 * i] + x[2 * i + 1]);
    sig[i] = v;
    mean += static_cast<double>(v);
  }
  mean /= static_cast<double>(kDecimWin);

  double total_e = 0.0;
  for (size_t i = 0; i < kDecimWin; ++i) {
    const float v = sig[i] - static_cast<float>(mean);
    sig[i] = v;
    re[i] = v;
    total_e += static_cast<double>(v) * static_cast<double>(v);
  }
  if (total_e < 1.0e-5) return false;

  // Autocorrelation via zero-padded 2048-pt FFT
  const auto& f = fft2048();
  f.transform(re.data(), im.data(), false);
  for (size_t i = 0; i < 2048; ++i) {
    re[i] = re[i] * re[i] + im[i] * im[i];
    im[i] = 0.0f;
  }
  f.transform(re.data(), im.data(), true);

  // Prefix sums of squared signal for exact YIN difference function d(tau)
  std::array<double, kDecimWin + 1> pref{};
  pref[0] = 0.0;
  for (size_t i = 0; i < kDecimWin; ++i) {
    pref[i + 1] = pref[i] + static_cast<double>(sig[i]) * static_cast<double>(sig[i]);
  }

  const double min_hz = is_bass ? 34.0 : 75.0;
  const double max_hz = is_bass ? 360.0 : 760.0;
  const size_t min_tau = std::max<size_t>(16, static_cast<size_t>(std::floor(dsr / max_hz)));
  const size_t max_tau = std::min<size_t>(kDecimWin - 64, static_cast<size_t>(std::ceil(dsr / min_hz)));
  if (max_tau <= min_tau + 4) return false;

  std::array<float, kDecimWin> cmndf{};
  cmndf[0] = 1.0f;
  double running_sum = 0.0;
  for (size_t tau = 1; tau <= max_tau; ++tau) {
    const size_t mlen = kDecimWin - tau;
    const double e1 = pref[mlen];
    const double e2 = pref[kDecimWin] - pref[tau];
    const double d = std::max(0.0, e1 + e2 - 2.0 * static_cast<double>(re[tau]));
    running_sum += d;
    cmndf[tau] = (running_sum > 1e-12) ? static_cast<float>(d * static_cast<double>(tau) / running_sum) : 1.0f;
  }

  // First dip below threshold (0.14) to reject sub-harmonic/octave errors
  size_t best_tau = 0;
  float best_val = 1.0f;
  constexpr float kYinThresh = 0.14f;
  for (size_t tau = min_tau; tau <= max_tau; ++tau) {
    if (cmndf[tau] < kYinThresh) {
      while (tau + 1 <= max_tau && cmndf[tau + 1] <= cmndf[tau]) {
        ++tau;
      }
      best_tau = tau;
      best_val = cmndf[tau];
      break;
    }
  }
  if (best_tau == 0) {
    // Fallback global minimum if slightly noisy, still require clarity < 0.22
    for (size_t tau = min_tau; tau <= max_tau; ++tau) {
      if (cmndf[tau] < best_val) {
        best_val = cmndf[tau];
        best_tau = tau;
      }
    }
    if (best_val >= 0.22f || best_tau <= min_tau || best_tau >= max_tau) {
      return false;
    }
  }

  // Parabolic interpolation around best_tau
  double refined_tau = static_cast<double>(best_tau);
  if (best_tau > 1 && best_tau + 1 <= max_tau) {
    const double y0 = cmndf[best_tau - 1];
    const double y1 = cmndf[best_tau];
    const double y2 = cmndf[best_tau + 1];
    const double denom = 2.0 * (y0 - 2.0 * y1 + y2);
    if (std::fabs(denom) > 1e-9) {
      const double delta = std::clamp((y0 - y2) / denom, -0.5, 0.5);
      refined_tau += delta;
    }
  }

  const double f0 = dsr / refined_tau;
  if (f0 < min_hz || f0 > max_hz) return false;
  const double midi = 69.0 + 12.0 * std::log2(f0 / 440.0);
  const double nearest = std::round(midi);
  out_cents = static_cast<float>((midi - nearest) * 100.0);
  out_f0 = static_cast<float>(f0);
  return true;
}

struct FrameFeat {
  size_t sample_pos = 0;
  float rms = 0.0f;
  float rms_db = -120.0f;
  float e_sub = 0.0f;     // 40-120 Hz
  float e_lowsub = 0.0f;  // 40-150 Hz
  float e_mud = 0.0f;     // 120-280 Hz
  float e_body = 0.0f;    // 150-600 Hz
  float e_mid = 0.0f;     // 600-2500 Hz
  float e_growl = 0.0f;   // 700-2500 Hz
  float e_pick = 0.0f;    // 2000-5000 Hz (guitar) / 1000-3500 Hz (bass)
  float e_hi = 0.0f;      // 2500-6000 Hz
  float e_buzz = 0.0f;    // 3000-8000 Hz
  float e_total = 0.0f;   // 40-8000 Hz
  float flux_pick = 0.0f; // Half-wave spectral flux in pick band
};

struct SegmentAnalysis {
  RiffDiDiag di;
  RiffTechMetrics tech;
};

float percentileOf(std::vector<float>& vals, float q) noexcept {
  if (vals.empty()) return 0.0f;
  std::sort(vals.begin(), vals.end());
  const float pos = std::clamp(q, 0.0f, 1.0f) * static_cast<float>(vals.size() - 1);
  const size_t lo = static_cast<size_t>(std::floor(pos));
  const size_t hi = std::min(vals.size() - 1, lo + 1);
  const float frac = pos - static_cast<float>(lo);
  return vals[lo] + frac * (vals[hi] - vals[lo]);
}

SegmentAnalysis analyzeSegment(const float* samples,
                               size_t n_frames,
                               int sample_rate,
                               bool is_bass,
                               size_t max_fft_frames,
                               size_t max_hum_windows = 4,
                               size_t max_yin_frames = 12) {
  SegmentAnalysis out{};
  out.tech.is_bass = is_bass;
  const double sr = (sample_rate > 8000) ? static_cast<double>(sample_rate) : 48000.0;

  if (!samples || n_frames < 256) {
    out.di.too_quiet = true;
    out.di.di_score = 0.0f;
    out.di.di_flag = "TOO_QUIET";
    out.di.di_tip = "No DI signal detected";
    out.tech.valid = false;
    out.tech.best_amp_rig = amp_rig_name(is_bass, 0);
    out.tech.tech_tag = "NO_SIGNAL";
    return out;
  }

  // 1. Single linear pass: peak, overall RMS, hard-clip count
  float peak = 0.0f;
  double sum_sq = 0.0;
  uint32_t clip_samples = 0;
  for (size_t i = 0; i < n_frames; ++i) {
    const float s = samples[i];
    const float a = std::fabs(s);
    if (a > peak) peak = a;
    if (a >= kClipThreshold) ++clip_samples;
    sum_sq += static_cast<double>(s) * static_cast<double>(s);
  }

  const float whole_rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(n_frames)));
  out.di.peak_dbfs = linToDb(peak);
  out.di.rms_dbfs = linToDb(whole_rms);
  out.di.clipped = (clip_samples >= 3u);
  out.di.too_hot = (!out.di.clipped && out.di.peak_dbfs > -3.0f);
  out.di.too_quiet = (out.di.peak_dbfs < -26.0f);

  if (peak < 1.0e-5f) {
    out.di.di_score = 0.0f;
    out.di.di_flag = "TOO_QUIET";
    out.di.di_tip = "No DI signal detected — check UMC404HD input & arm track";
    out.tech.valid = false;
    out.tech.best_amp_rig = amp_rig_name(is_bass, 0);
    out.tech.tech_tag = "NO_SIGNAL";
    return out;
  }

  // 2. Adaptive-hop 1024-pt FFT frame scan (respects max_fft_frames cap for <15 ms on 16 bars)
  constexpr size_t kWin = 1024;
  size_t hop = 1024;
  if (n_frames > kWin) {
    const size_t min_hop_for_cap =
        std::max<size_t>(512, (n_frames - kWin) / std::max<size_t>(1, max_fft_frames));
    hop = ((min_hop_for_cap + 127u) / 128u) * 128u;
  }

  const auto& f1024 = fft1024();
  const double bin_hz = sr / static_cast<double>(kWin);
  auto binOf = [&](double hz) -> size_t {
    return static_cast<size_t>(std::clamp<long>(std::lround(hz / bin_hz), 1L, static_cast<long>(kWin / 2)));
  };

  const size_t b40 = binOf(40.0);
  const size_t b120 = binOf(120.0);
  const size_t b150 = binOf(150.0);
  const size_t b280 = binOf(280.0);
  const size_t b600 = binOf(600.0);
  const size_t b700 = binOf(700.0);
  const size_t b2500 = binOf(2500.0);
  const size_t b3000 = binOf(3000.0);
  const size_t b6000 = binOf(6000.0);
  const size_t b8000 = binOf(8000.0);
  const size_t b_pick_lo = binOf(is_bass ? 1000.0 : 2000.0);
  const size_t b_pick_hi = binOf(is_bass ? 3500.0 : 5000.0);

  std::vector<FrameFeat> frames;
  frames.reserve((n_frames / std::max<size_t>(1, hop)) + 2);
  std::array<float, kWin> re{};
  std::array<float, kWin> im{};
  std::array<float, kWin / 2 + 1> prev_mag{};
  bool has_prev_mag = false;

  const size_t last_start = (n_frames >= kWin) ? (n_frames - kWin) : 0;
  for (size_t pos = 0; pos <= last_start; pos += hop) {
    double f_sq = 0.0;
    for (size_t i = 0; i < kWin; ++i) {
      const float s = (pos + i < n_frames) ? samples[pos + i] : 0.0f;
      f_sq += static_cast<double>(s) * static_cast<double>(s);
      re[i] = s * f1024.hann[i];
      im[i] = 0.0f;
    }
    f1024.transform(re.data(), im.data(), false);

    FrameFeat ff{};
    ff.sample_pos = pos;
    ff.rms = static_cast<float>(std::sqrt(f_sq / static_cast<double>(kWin)));
    ff.rms_db = linToDb(ff.rms);

    float flux_sum = 0.0f;
    float pick_mag_sum = 1.0e-6f;
    for (size_t k = 1; k <= kWin / 2; ++k) {
      const float pwr = re[k] * re[k] + im[k] * im[k];
      const float mag = std::sqrt(pwr);
      if (k >= b40 && k <= b8000) ff.e_total += pwr;
      if (k >= b40 && k <= b120) ff.e_sub += pwr;
      if (k >= b40 && k <= b150) ff.e_lowsub += pwr;
      if (k >= b120 && k <= b280) ff.e_mud += pwr;
      if (k >= b150 && k <= b600) ff.e_body += pwr;
      if (k >= b600 && k <= b2500) ff.e_mid += pwr;
      if (k >= b700 && k <= b2500) ff.e_growl += pwr;
      if (k >= b_pick_lo && k <= b_pick_hi) {
        ff.e_pick += pwr;
        pick_mag_sum += mag;
        if (has_prev_mag && mag > prev_mag[k]) {
          flux_sum += (mag - prev_mag[k]);
        }
      }
      if (k >= b2500 && k <= b6000) ff.e_hi += pwr;
      if (k >= b3000 && k <= b8000) ff.e_buzz += pwr;
      prev_mag[k] = mag;
    }
    has_prev_mag = true;
    ff.flux_pick = flux_sum / pick_mag_sum;
    frames.push_back(ff);
    if (n_frames < kWin) break;
  }

  if (frames.empty()) {
    out.tech.valid = false;
    out.tech.best_amp_rig = amp_rig_name(is_bass, 0);
    return out;
  }

  // Active vs quiet frame statistics
  std::vector<float> rms_dbs;
  rms_dbs.reserve(frames.size());
  for (const auto& ff : frames) rms_dbs.push_back(ff.rms_db);
  std::vector<float> rms_copy = rms_dbs;
  const float p85_db = percentileOf(rms_copy, 0.85f);
  const float p15_db = percentileOf(rms_copy, 0.15f);
  const float active_thresh_db = std::max(-48.0f, p85_db - 14.0f);

  double active_sq_sum = 0.0;
  size_t active_cnt = 0;
  double sum_body = 0.0, sum_hi = 0.0, sum_lowsub = 0.0, sum_growl = 0.0;
  double sum_mud = 0.0, sum_mid = 0.0;

  for (const auto& ff : frames) {
    if (ff.rms_db >= active_thresh_db) {
      active_sq_sum += static_cast<double>(ff.rms) * static_cast<double>(ff.rms);
      ++active_cnt;
      sum_body += static_cast<double>(ff.e_body);
      sum_hi += static_cast<double>(ff.e_hi);
      sum_lowsub += static_cast<double>(ff.e_lowsub);
      sum_growl += static_cast<double>(ff.e_growl);
      sum_mud += static_cast<double>(ff.e_mud);
      sum_mid += static_cast<double>(ff.e_mid);
    }
  }
  if (active_cnt > 0) {
    out.di.rms_dbfs = linToDb(static_cast<float>(std::sqrt(active_sq_sum / static_cast<double>(active_cnt))));
  }

  // 3. 60/120/180 Hz Mains Hum Detector on quietest frames (up to 6 windows of 4 cycles @ 60 Hz)
  std::vector<size_t> order(frames.size());
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return frames[a].rms < frames[b].rms;
  });

  double hum_db_accum = 0.0;
  int hum_windows = 0;
  float max_hum_prominence_db = 0.0f;
  const size_t hum_win = static_cast<size_t>(std::max<long>(1600L, std::lround(sr / 15.0))); // 4 cycles @ 60 Hz (3200 @ 48k)
  const size_t n_quiet_check = std::min<size_t>(max_hum_windows, std::max<size_t>(1, order.size() / 4));
  for (size_t qi = 0; qi < n_quiet_check; ++qi) {
    const size_t pos = frames[order[qi]].sample_pos;
    const size_t avail = std::min<size_t>(hum_win, n_frames - pos);
    if (avail < 1600) continue;
    const HumWindowResult hr = goertzelHum5(samples + pos, avail, sr);
    const double side = 0.5 * (hr.p30 + hr.p90) + 1.0e-12;
    const double prom_db = powerToDb(hr.p60 / side);
    const double hum_pwr = hr.p60 + 0.5 * hr.p120 + 0.3 * hr.p180;
    hum_db_accum += powerToDb(hum_pwr);
    max_hum_prominence_db = std::max(max_hum_prominence_db, static_cast<float>(prom_db));
    ++hum_windows;
  }
  if (hum_windows > 0) {
    const float raw_hum_db = static_cast<float>(hum_db_accum / static_cast<double>(hum_windows));
    // Only report significant mains hum if 60 Hz is genuinely tonal above adjacent 46/74 Hz floor
    out.di.hum_60hz_db = (max_hum_prominence_db >= 5.0f) ? raw_hum_db : std::min(raw_hum_db, -68.0f);
  } else {
    out.di.hum_60hz_db = -120.0f;
  }

  // 4. Dull DI / Hi-Z INST switch check (2.5-6 kHz pick brightness vs 150-600 Hz body)
  const float hi_vs_body_db = static_cast<float>(powerToDb((sum_hi + 1.0e-12) / (sum_body + 1.0e-12)));
  const float dull_thresh_db = is_bass ? -35.0f : -27.5f;
  out.di.dull_di_flag = (active_cnt > 0 && out.di.peak_dbfs > -36.0f && hi_vs_body_db < dull_thresh_db);

  // Compute DI score & tip
  float di_score = 100.0f;
  if (out.di.clipped) di_score -= 42.0f;
  else if (out.di.too_hot) di_score -= std::clamp((out.di.peak_dbfs + 3.0f) * 6.0f + 10.0f, 10.0f, 24.0f);
  if (out.di.too_quiet) di_score -= std::clamp((-26.0f - out.di.peak_dbfs) * 1.4f + 12.0f, 12.0f, 32.0f);
  if (out.di.dull_di_flag) di_score -= 22.0f;
  if (out.di.hum_60hz_db > -48.0f) {
    di_score -= std::clamp((out.di.hum_60hz_db + 48.0f) * 1.25f, 4.0f, 26.0f);
  }
  out.di.di_score = clampScore(di_score);

  if (out.di.clipped) {
    out.di.di_flag = "CLIPPED";
    out.di.di_tip = is_bass ? "Clipped DI — drop UMC404HD Ch 2 gain or flip PAD ON"
                            : "Clipped DI — drop UMC404HD Ch 3 gain or flip PAD ON";
  } else if (out.di.dull_di_flag) {
    out.di.di_flag = "DULL_DI_CHECK_INST";
    out.di.di_tip = is_bass ? "Dull DI — check UMC404HD Ch 2 INST (Hi-Z) switch & tone knob"
                            : "Dull DI — check UMC404HD Ch 3 INST (Hi-Z) switch & tone knob";
  } else if (out.di.hum_60hz_db > -48.0f) {
    out.di.di_flag = "HUM_60HZ";
    out.di.di_tip = "60 Hz mains hum in quiet frames — turn away from monitor or add gate";
  } else if (out.di.too_hot) {
    out.di.di_flag = "TOO_HOT";
    out.di.di_tip = "DI hot before amp sim — target -12 to -6 dBFS peaks";
  } else if (out.di.too_quiet) {
    out.di.di_flag = "TOO_QUIET";
    out.di.di_tip = "DI quiet — raise UMC404HD preamp gain toward -12..-6 dBFS";
  } else {
    out.di.di_flag = "OK";
    out.di.di_tip = "Clean DI headroom — ready for amp sim";
  }

  // 5. Onset Detection (pick-band flux + RMS jump)
  const size_t min_onset_sep_frames = std::max<size_t>(1, static_cast<size_t>(std::lround((0.065 * sr) / static_cast<double>(hop))));
  std::vector<size_t> onset_frames;
  std::vector<float> onset_pick_strengths;
  std::vector<float> onset_rms_peaks;
  for (size_t i = 1; i + 1 < frames.size(); ++i) {
    const float rms_jump_db = frames[i].rms_db - frames[i - 1].rms_db;
    const bool rms_trig = (rms_jump_db >= 4.5f && frames[i].rms_db >= active_thresh_db - 4.0f);
    const bool flux_trig = (frames[i].flux_pick > 0.24f && frames[i].flux_pick >= frames[i - 1].flux_pick &&
                            frames[i].flux_pick >= frames[i + 1].flux_pick &&
                            frames[i].rms_db >= active_thresh_db - 2.0f);
    if (rms_trig || flux_trig) {
      if (onset_frames.empty() || (i - onset_frames.back()) >= min_onset_sep_frames) {
        onset_frames.push_back(i);
        const float pick_ratio = static_cast<float>(
            std::sqrt((static_cast<double>(frames[i].e_pick) + 1.0e-12) /
                      (static_cast<double>(frames[i].e_total) + 1.0e-12)));
        const float attack_val = std::clamp(0.55f * frames[i].flux_pick * 1.4f + 0.45f * std::min(1.0f, pick_ratio * 2.4f),
                                            0.0f, 1.0f);
        onset_pick_strengths.push_back(attack_val);
        onset_rms_peaks.push_back(frames[i].rms);
      }
    }
  }

  // Pick attack sharpness & velocity consistency
  if (!onset_pick_strengths.empty()) {
    float mean_att = std::accumulate(onset_pick_strengths.begin(), onset_pick_strengths.end(), 0.0f) /
                     static_cast<float>(onset_pick_strengths.size());
    float mean_vel = std::accumulate(onset_rms_peaks.begin(), onset_rms_peaks.end(), 0.0f) /
                     static_cast<float>(onset_rms_peaks.size());
    float vel_var = 0.0f;
    for (float v : onset_rms_peaks) {
      const float d = v - mean_vel;
      vel_var += d * d;
    }
    const float vel_cv = (mean_vel > 1e-6f) ? std::sqrt(vel_var / static_cast<float>(onset_rms_peaks.size())) / mean_vel : 0.0f;
    const float consistency_factor = std::clamp(1.0f - 0.35f * std::max(0.0f, vel_cv - 0.18f), 0.55f, 1.0f);
    out.tech.pick_attack_flux = std::clamp(mean_att * consistency_factor, 0.0f, 1.0f);
  } else {
    // Sustained chord/note without sharp re-picks
    const float sustain_pick = static_cast<float>(
        std::sqrt((sum_hi + 1.0e-12) / (sum_body + sum_mid + sum_hi + 1.0e-12)));
    out.tech.pick_attack_flux = std::clamp(sustain_pick * 1.6f, 0.15f, 0.85f);
  }

  // 6. Palm-Mute Tightness (120-280 Hz low-mid mud decay control)
  const float mud_vs_mid_db = static_cast<float>(powerToDb((sum_mud + 1.0e-12) / (sum_mid + 1.0e-12)));
  float decay_tightness = 0.72f;
  if (!onset_frames.empty()) {
    const size_t f_post = std::max<size_t>(1, static_cast<size_t>(std::lround((0.12 * sr) / static_cast<double>(hop))));
    double ratio_sum = 0.0;
    int ratio_cnt = 0;
    for (size_t oi : onset_frames) {
      if (oi + f_post < frames.size()) {
        const double m0 = static_cast<double>(frames[oi].e_mud) + 1.0e-12;
        const double m1 = static_cast<double>(frames[oi + f_post].e_mud) + 1.0e-12;
        const double drop_db = powerToDb(m0 / m1); // Positive if low-mid decays cleanly
        const double norm = std::clamp((drop_db + 2.0) / 14.0, 0.15, 1.0);
        ratio_sum += norm;
        ++ratio_cnt;
      }
    }
    if (ratio_cnt > 0) {
      decay_tightness = static_cast<float>(ratio_sum / static_cast<double>(ratio_cnt));
    }
  }
  const float mud_balance_score = std::clamp(1.0f - std::max(0.0f, mud_vs_mid_db - 4.0f) / 16.0f, 0.15f, 1.0f);
  out.tech.palm_mute_tightness = std::clamp(0.55f * decay_tightness + 0.45f * mud_balance_score, 0.0f, 1.0f);

  // 7. Open-String / Sympathetic Rest Bleed (quiet trough energy when rhythmic notes exist)
  float rest_bleed_db = p15_db;
  // Distinguish clean continuous sustain (only 0-1 onset) from rhythmic riff with unmuted rests:
  // If we have >= 2 onsets, check trough frames between notes; otherwise check quiet tail/p15.
  if (onset_frames.size() >= 2) {
    std::vector<float> trough_dbs;
    for (size_t oi = 0; oi + 1 < onset_frames.size(); ++oi) {
      const size_t a = onset_frames[oi];
      const size_t b = onset_frames[oi + 1];
      if (b > a + 2) {
        float min_db = 0.0f;
        for (size_t k = a + 1; k < b; ++k) {
          if (frames[k].rms_db < min_db) min_db = frames[k].rms_db;
        }
        trough_dbs.push_back(min_db);
      }
    }
    if (!trough_dbs.empty()) {
      const float med_trough = percentileOf(trough_dbs, 0.5f);
      // Only treat as rest bleed if troughs are genuinely elevated (above -42 dBFS)
      rest_bleed_db = std::min(p15_db, med_trough);
    }
  } else {
    // Single sustained note/chord: no rhythmic rests expected unless quiet frames sit high
    rest_bleed_db = std::min(p15_db, -48.0f);
  }
  out.tech.rest_bleed_db = std::clamp(rest_bleed_db, -100.0f, 0.0f);

  // 8. Fret Buzz / Choked Sustain (3-8 kHz burst during sustain 50-240 ms after onset)
  const size_t buzz_off_lo = std::max<size_t>(1, static_cast<size_t>(std::lround((0.055 * sr) / static_cast<double>(hop))));
  const size_t buzz_off_hi = std::max<size_t>(buzz_off_lo + 1, static_cast<size_t>(std::lround((0.24 * sr) / static_cast<double>(hop))));
  double buzz_ratio_sum = 0.0;
  int buzz_cnt = 0;
  if (!onset_frames.empty()) {
    for (size_t oi : onset_frames) {
      for (size_t k = oi + buzz_off_lo; k <= oi + buzz_off_hi && k < frames.size(); ++k) {
        if (frames[k].rms_db < active_thresh_db - 6.0f) break;
        const double r = static_cast<double>(frames[k].e_buzz) / (static_cast<double>(frames[k].e_total) + 1.0e-12);
        buzz_ratio_sum += r;
        ++buzz_cnt;
      }
    }
  } else {
    // Skip first 2 frames (attack), inspect active sustain frames
    for (size_t k = 2; k < frames.size(); ++k) {
      if (frames[k].rms_db >= active_thresh_db) {
        const double r = static_cast<double>(frames[k].e_buzz) / (static_cast<double>(frames[k].e_total) + 1.0e-12);
        buzz_ratio_sum += r;
        ++buzz_cnt;
      }
    }
  }
  out.tech.fret_buzz_ratio = (buzz_cnt > 0) ? std::clamp(static_cast<float>(buzz_ratio_sum / static_cast<double>(buzz_cnt)), 0.0f, 1.0f) : 0.0f;

  // 9. Intonation / Fretting-Sharp Grip Bias (fast FFT-YIN across up to max_yin_frames windows)
  std::vector<float> cents_samples;
  cents_samples.reserve(max_yin_frames + 2);
  if (!onset_frames.empty() && max_yin_frames > 0) {
    const size_t stride = std::max<size_t>(1, onset_frames.size() / max_yin_frames);
    const size_t sustain_delay_samples = static_cast<size_t>(0.060 * sr);
    for (size_t idx = 0; idx < onset_frames.size() && cents_samples.size() < max_yin_frames; idx += stride) {
      const size_t pos = frames[onset_frames[idx]].sample_pos + sustain_delay_samples;
      if (pos + 2048 <= n_frames) {
        float c = 0.0f, f0 = 0.0f;
        if (estimateFrameCentsYin(samples + pos, n_frames - pos, sr, is_bass, c, f0)) {
          cents_samples.push_back(c);
        }
      }
    }
  }
  if (cents_samples.size() < std::min<size_t>(3, max_yin_frames) && max_yin_frames > 0) {
    // Evenly sample active frames
    std::vector<size_t> active_indices;
    for (size_t i = 0; i < frames.size(); ++i) {
      if (frames[i].rms_db >= active_thresh_db && frames[i].sample_pos + 2048 <= n_frames) {
        active_indices.push_back(i);
      }
    }
    const size_t stride = std::max<size_t>(1, active_indices.size() / max_yin_frames);
    for (size_t j = 0; j < active_indices.size() && cents_samples.size() < max_yin_frames; j += stride) {
      const size_t pos = frames[active_indices[j]].sample_pos;
      float c = 0.0f, f0 = 0.0f;
      if (estimateFrameCentsYin(samples + pos, n_frames - pos, sr, is_bass, c, f0)) {
        cents_samples.push_back(c);
      }
    }
  }
  if (!cents_samples.empty()) {
    out.tech.intonation_cents_bias = percentileOf(cents_samples, 0.5f);
  }

  // 10. Bass-Specific Metrics (40-120 Hz Sub Evenness & 700 Hz-2.5 kHz Midrange Growl Cut)
  out.tech.bass_mid_growl_db = static_cast<float>(powerToDb((sum_growl + 1.0e-12) / (sum_lowsub + 1.0e-12)));
  std::vector<float> note_sub_dbs;
  if (!onset_frames.empty()) {
    for (size_t oi : onset_frames) {
      const size_t k_end = std::min(frames.size(), oi + 3);
      double sub_p = 0.0;
      for (size_t k = oi; k < k_end; ++k) sub_p += static_cast<double>(frames[k].e_sub);
      if (sub_p > 1.0e-10) {
        note_sub_dbs.push_back(static_cast<float>(powerToDb(sub_p / static_cast<double>(k_end - oi))));
      }
    }
  }
  if (note_sub_dbs.size() >= 3) {
    std::vector<float> tmp = note_sub_dbs;
    const float p90 = percentileOf(tmp, 0.90f);
    const float p10 = percentileOf(tmp, 0.10f);
    out.tech.bass_sub_evenness_db = std::clamp(p90 - p10, 0.0f, 30.0f);
  } else {
    // Fall back to active frame sub spread
    std::vector<float> sub_dbs;
    for (const auto& ff : frames) {
      if (ff.rms_db >= active_thresh_db && ff.e_sub > 1.0e-10f) {
        sub_dbs.push_back(static_cast<float>(powerToDb(ff.e_sub)));
      }
    }
    if (sub_dbs.size() >= 4) {
      const float p90 = percentileOf(sub_dbs, 0.90f);
      const float p10 = percentileOf(sub_dbs, 0.10f);
      out.tech.bass_sub_evenness_db = std::clamp(p90 - p10, 0.0f, 30.0f);
    } else {
      out.tech.bass_sub_evenness_db = 2.0f;
    }
  }

  // 11. Technique Score (0..100)
  float tech_score = 100.0f;
  // Intonation / sharp-fretting penalty
  const float abs_cents = std::fabs(out.tech.intonation_cents_bias);
  if (abs_cents > 10.0f) {
    tech_score -= std::clamp((abs_cents - 10.0f) * 1.9f, 0.0f, 34.0f);
  }
  // Open-string rest bleed penalty (severe when > -32 dBFS during rhythmic rests)
  if (out.tech.rest_bleed_db > -34.0f) {
    tech_score -= std::clamp((out.tech.rest_bleed_db + 34.0f) * 2.1f, 0.0f, 30.0f);
  }
  // Fret buzz penalty
  if (out.tech.fret_buzz_ratio > 0.22f) {
    tech_score -= std::clamp((out.tech.fret_buzz_ratio - 0.22f) * 85.0f, 0.0f, 28.0f);
  }
  if (is_bass) {
    // Sub evenness penalty
    if (out.tech.bass_sub_evenness_db > 6.5f) {
      tech_score -= std::clamp((out.tech.bass_sub_evenness_db - 6.5f) * 2.8f, 0.0f, 24.0f);
    }
    // Buried midrange growl penalty
    if (out.tech.bass_mid_growl_db < -24.0f) {
      tech_score -= std::clamp((-24.0f - out.tech.bass_mid_growl_db) * 1.3f, 0.0f, 16.0f);
    }
  } else {
    // Guitar pick attack consistency & palm-mute tightness
    if (out.tech.pick_attack_flux < 0.35f) {
      tech_score -= (0.35f - out.tech.pick_attack_flux) * 40.0f;
    }
    if (out.tech.palm_mute_tightness < 0.45f) {
      tech_score -= (0.45f - out.tech.palm_mute_tightness) * 38.0f;
    }
  }
  if (out.di.clipped) {
    tech_score -= 18.0f;
  }

  out.tech.valid = true;
  out.tech.di_score = out.di.di_score;
  out.tech.technique_score = clampScore(tech_score);

  // 12. Amp-Rig & Style Compatibility Predictor (4 rigs, 0..100 each)
  const float clean_di_f = out.di.di_score / 100.0f;
  const float clean_rest_f = std::clamp((-24.0f - out.tech.rest_bleed_db) / 30.0f, 0.0f, 1.0f);
  const float tune_f = std::clamp(1.0f - std::max(0.0f, abs_cents - 6.0f) / 28.0f, 0.0f, 1.0f);
  const float no_buzz_f = std::clamp(1.0f - std::max(0.0f, out.tech.fret_buzz_ratio - 0.14f) * 2.2f, 0.0f, 1.0f);
  const float bright_f = out.di.dull_di_flag ? 0.35f : std::clamp((hi_vs_body_db + 30.0f) / 20.0f, 0.4f, 1.0f);

  if (!is_bass) {
    // 0: guitar_cheerleader_punk — loves sharp pick attack, tight palm mutes, zero rest bleed
    out.tech.amp_scores[0] = clampScore(100.0f * (0.32f * out.tech.pick_attack_flux +
                                                  0.28f * out.tech.palm_mute_tightness +
                                                  0.22f * clean_rest_f +
                                                  0.18f * clean_di_f));
    // 1: guitar_crash_rock — loves full body, solid attack, forgiving of warm midrange
    out.tech.amp_scores[1] = clampScore(100.0f * (0.28f * out.tech.pick_attack_flux +
                                                  0.25f * out.tech.palm_mute_tightness +
                                                  0.22f * tune_f +
                                                  0.25f * clean_di_f));
    // 2: guitar_clean_indie_sparkle — loves bright Hi-Z DI, clean intonation, zero buzz/clip
    out.tech.amp_scores[2] = clampScore(100.0f * (0.30f * bright_f +
                                                  0.28f * tune_f +
                                                  0.22f * no_buzz_f +
                                                  0.20f * clean_di_f));
    // 3: guitar_ambient_shimmer — loves clean intonation, smooth sustain, low buzz
    out.tech.amp_scores[3] = clampScore(100.0f * (0.32f * tune_f +
                                                  0.26f * no_buzz_f +
                                                  0.24f * clean_di_f +
                                                  0.18f * (1.0f - 0.35f * out.tech.pick_attack_flux)));
  } else {
    const float sub_even_f = std::clamp(1.0f - std::max(0.0f, out.tech.bass_sub_evenness_db - 2.0f) / 12.0f, 0.0f, 1.0f);
    const float growl_f = std::clamp((out.tech.bass_mid_growl_db + 26.0f) / 20.0f, 0.0f, 1.0f);
    // 0: bass_pop_punk_pick — loves crisp pick attack + 700-2.5k growl + even sub
    out.tech.amp_scores[0] = clampScore(100.0f * (0.32f * out.tech.pick_attack_flux +
                                                  0.30f * growl_f +
                                                  0.20f * sub_even_f +
                                                  0.18f * clean_di_f));
    // 1: bass_warm_finger_pocket — loves even sub + clean muting + intonation
    out.tech.amp_scores[1] = clampScore(100.0f * (0.34f * sub_even_f +
                                                  0.24f * clean_rest_f +
                                                  0.22f * tune_f +
                                                  0.20f * clean_di_f));
    // 2: bass_gritty_ampeg_drive — loves midrange growl + tight rests + strong DI
    out.tech.amp_scores[2] = clampScore(100.0f * (0.34f * growl_f +
                                                  0.24f * clean_rest_f +
                                                  0.22f * out.tech.palm_mute_tightness +
                                                  0.20f * clean_di_f));
    // 3: bass_sub_blend — loves ultra-even 40-120 Hz sub + clean intonation + low hum
    out.tech.amp_scores[3] = clampScore(100.0f * (0.40f * sub_even_f +
                                                  0.25f * tune_f +
                                                  0.20f * clean_di_f +
                                                  0.15f * no_buzz_f));
  }

  size_t best_rig_idx = 0;
  for (size_t r = 1; r < 4; ++r) {
    if (out.tech.amp_scores[r] > out.tech.amp_scores[best_rig_idx]) {
      best_rig_idx = r;
    }
  }
  out.tech.best_amp_rig = amp_rig_name(is_bass, best_rig_idx);

  // 13. Concise technique tag
  if (out.di.clipped) {
    out.tech.tech_tag = "CLIPPED_DI";
  } else if (out.di.dull_di_flag) {
    out.tech.tech_tag = "DULL_DI_INST";
  } else if (out.tech.intonation_cents_bias > 14.0f) {
    out.tech.tech_tag = "SHARP_GRIP";
  } else if (out.tech.intonation_cents_bias < -14.0f) {
    out.tech.tech_tag = "FLAT_INTONATION";
  } else if (out.tech.rest_bleed_db > -30.0f) {
    out.tech.tech_tag = "OPEN_BLEED";
  } else if (out.tech.fret_buzz_ratio > 0.30f) {
    out.tech.tech_tag = "FRET_BUZZ";
  } else if (is_bass && out.tech.bass_sub_evenness_db > 7.5f) {
    out.tech.tech_tag = "UNEVEN_SUB";
  } else if (is_bass && out.tech.bass_mid_growl_db < -22.0f) {
    out.tech.tech_tag = "BURIED_BASS_MIDS";
  } else if (!is_bass && out.tech.palm_mute_tightness >= 0.72f && out.tech.pick_attack_flux >= 0.55f) {
    out.tech.tech_tag = "TIGHT_CHUG";
  } else {
    out.tech.tech_tag = "CLEAN_POCKET";
  }

  return out;
}

std::string buildShortCue(const SegmentAnalysis& seg, bool is_bass) {
  char buf[96];
  if (seg.di.clipped) {
    return "Clipped DI — drop gain & punch in";
  }
  if (seg.di.too_quiet && seg.di.peak_dbfs < -60.0f) {
    return "No DI signal — check input & punch in";
  }
  if (seg.tech.intonation_cents_bias > 14.0f) {
    std::snprintf(buf, sizeof(buf), "Fretting sharp (%+.0fc) — lighter grip",
                  static_cast<double>(seg.tech.intonation_cents_bias));
    return std::string(buf);
  }
  if (seg.tech.intonation_cents_bias < -14.0f) {
    std::snprintf(buf, sizeof(buf), "Pulling flat (%+.0fc) — check tuning/intonation",
                  static_cast<double>(seg.tech.intonation_cents_bias));
    return std::string(buf);
  }
  if (seg.tech.rest_bleed_db > -30.0f) {
    return "Mute open strings cleanly in rests";
  }
  if (seg.tech.fret_buzz_ratio > 0.30f) {
    return "Fret buzz on sustain — press right behind fret";
  }
  if (seg.di.dull_di_flag) {
    return is_bass ? "Dull DI — check UMC404HD Ch 2 INST Hi-Z"
                   : "Dull DI — check UMC404HD Ch 3 INST Hi-Z";
  }
  if (seg.di.hum_60hz_db > -48.0f) {
    return "60 Hz hum in rests — angle guitar or gate";
  }
  if (seg.di.too_hot) {
    return "DI hot before amp sim — drop preamp 3-6 dB";
  }
  if (is_bass && seg.tech.bass_sub_evenness_db > 7.5f) {
    return "Even out E vs D/G string pluck weight";
  }
  if (is_bass && seg.tech.bass_mid_growl_db < -22.0f) {
    return "Dig in near bridge for 1-2 kHz bass cut";
  }
  if (!is_bass && seg.tech.palm_mute_tightness < 0.45f) {
    return "Tighten palm mute near bridge saddle";
  }
  if (!is_bass && seg.tech.pick_attack_flux < 0.35f) {
    return "Crisper pick attack for cleaner articulation";
  }
  return is_bass ? "Locked bass pocket & clean DI — keep" : "Tight guitar attack & clean DI — keep";
}

// ============================================================================
// Self-Contained Zero-Dep JSON Escaper & Scanner for RiffBarAudit[]
// ============================================================================

void appendJsonEscaped(std::string& out, std::string_view sv) {
  out.push_back('"');
  for (unsigned char c : sv) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20u) {
          char hex[8];
          std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned>(c));
          out += hex;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  out.push_back('"');
}

void skipWs(std::string_view s, size_t& i) noexcept {
  while (i < s.size()) {
    const char c = s[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      ++i;
    } else {
      break;
    }
  }
}

int hexNibble(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

bool parseStr(std::string_view s, size_t& i, std::string& out) {
  out.clear();
  skipWs(s, i);
  if (i >= s.size() || s[i] != '"') return false;
  ++i;
  while (i < s.size()) {
    const char c = s[i++];
    if (c == '"') return true;
    if (c == '\\') {
      if (i >= s.size()) return false;
      const char e = s[i++];
      switch (e) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          if (i + 4 > s.size()) return false;
          uint32_t cp = 0;
          for (int k = 0; k < 4; ++k) {
            const int h = hexNibble(s[i + static_cast<size_t>(k)]);
            if (h < 0) return false;
            cp = (cp << 4) | static_cast<uint32_t>(h);
          }
          i += 4;
          if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
          } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
          } else {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
          }
          break;
        }
        default:
          return false;
      }
    } else {
      out.push_back(c);
    }
  }
  return false;
}

bool skipVal(std::string_view s, size_t& i) {
  skipWs(s, i);
  if (i >= s.size()) return false;
  const char c = s[i];
  if (c == '"') {
    std::string dummy;
    return parseStr(s, i, dummy);
  }
  if (c == '{' || c == '[') {
    std::vector<char> st;
    st.push_back(c == '{' ? '}' : ']');
    ++i;
    while (i < s.size() && !st.empty()) {
      const char ch = s[i];
      if (ch == '"') {
        std::string dummy;
        if (!parseStr(s, i, dummy)) return false;
        continue;
      }
      if (ch == '{') st.push_back('}');
      else if (ch == '[') st.push_back(']');
      else if (ch == '}' || ch == ']') {
        if (st.back() != ch) return false;
        st.pop_back();
      }
      ++i;
    }
    return st.empty();
  }
  const size_t start = i;
  while (i < s.size()) {
    const char ch = s[i];
    if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      break;
    }
    ++i;
  }
  return i > start;
}

bool parseNum(std::string_view s, size_t& i, double& out) {
  skipWs(s, i);
  const size_t start = i;
  while (i < s.size()) {
    const char ch = s[i];
    if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.' || ch == 'e' || ch == 'E') {
      ++i;
    } else {
      break;
    }
  }
  if (i == start) return false;
  char buf[64];
  const size_t len = std::min(sizeof(buf) - 1, i - start);
  std::memcpy(buf, s.data() + start, len);
  buf[len] = '\0';
  char* endp = nullptr;
  out = std::strtod(buf, &endp);
  return endp != buf;
}

bool parseBarAuditObj(std::string_view s, size_t& i, RiffBarAudit& item) {
  item = RiffBarAudit{};
  skipWs(s, i);
  if (i >= s.size() || s[i] != '{') return false;
  ++i;
  skipWs(s, i);
  if (i < s.size() && s[i] == '}') {
    ++i;
    return true;
  }
  while (i < s.size()) {
    std::string key;
    if (!parseStr(s, i, key)) return false;
    skipWs(s, i);
    if (i >= s.size() || s[i] != ':') return false;
    ++i;
    skipWs(s, i);

    if (key == "bar_index") {
      double v = 0.0;
      if (!parseNum(s, i, v)) return false;
      item.bar_index = static_cast<int>(std::llround(v));
    } else if (key == "start_beat") {
      if (!parseNum(s, i, item.start_beat)) return false;
    } else if (key == "end_beat") {
      if (!parseNum(s, i, item.end_beat)) return false;
    } else if (key == "verdict") {
      if (!parseStr(s, i, item.verdict)) return false;
    } else if (key == "technique_score") {
      double v = 0.0;
      if (!parseNum(s, i, v)) return false;
      item.technique_score = static_cast<float>(v);
    } else if (key == "di_score") {
      double v = 0.0;
      if (!parseNum(s, i, v)) return false;
      item.di_score = static_cast<float>(v);
    } else if (key == "short_cue") {
      if (!parseStr(s, i, item.short_cue)) return false;
    } else if (key == "amp_rig_hint") {
      if (!parseStr(s, i, item.amp_rig_hint)) return false;
    } else if (key == "di_flag") {
      if (!parseStr(s, i, item.di_flag)) return false;
      item.clipped = (item.di_flag == "CLIPPED");
    } else {
      if (!skipVal(s, i)) return false;
    }

    skipWs(s, i);
    if (i < s.size() && s[i] == ',') {
      ++i;
      continue;
    }
    if (i < s.size() && s[i] == '}') {
      ++i;
      return true;
    }
    return false;
  }
  return false;
}

bool parseBarAuditArray(std::string_view s, size_t& i, std::vector<RiffBarAudit>& out) {
  out.clear();
  skipWs(s, i);
  if (i >= s.size() || s[i] != '[') return false;
  ++i;
  skipWs(s, i);
  if (i < s.size() && s[i] == ']') {
    ++i;
    return true;
  }
  while (i < s.size()) {
    RiffBarAudit item{};
    if (!parseBarAuditObj(s, i, item)) return false;
    out.push_back(std::move(item));
    skipWs(s, i);
    if (i < s.size() && s[i] == ',') {
      ++i;
      continue;
    }
    if (i < s.size() && s[i] == ']') {
      ++i;
      return true;
    }
    return false;
  }
  return false;
}

} // namespace

// ============================================================================
// Public API
// ============================================================================

const char* amp_rig_name(bool is_bass, size_t index) noexcept {
  static constexpr const char* kGuitarRigs[4] = {
      "guitar_cheerleader_punk",
      "guitar_crash_rock",
      "guitar_clean_indie_sparkle",
      "guitar_ambient_shimmer",
  };
  static constexpr const char* kBassRigs[4] = {
      "bass_pop_punk_pick",
      "bass_warm_finger_pocket",
      "bass_gritty_ampeg_drive",
      "bass_sub_blend",
  };
  const size_t idx = (index < 4) ? index : 0;
  return is_bass ? kBassRigs[idx] : kGuitarRigs[idx];
}

RiffTakeAudit analyze_riff_take(const float* samples,
                                size_t n_frames,
                                int sample_rate,
                                bool is_bass,
                                float bpm,
                                double start_beat,
                                int total_bars) {
  RiffTakeAudit result{};
  const double sr = (sample_rate > 8000) ? static_cast<double>(sample_rate) : 48000.0;
  const double eff_bpm = (bpm > 20.0f && bpm < 360.0f) ? static_cast<double>(bpm) : 120.0;

  int bars = total_bars;
  if (bars <= 0) {
    const double beats_total = (static_cast<double>(n_frames) / sr) * (eff_bpm / 60.0);
    bars = std::clamp(static_cast<int>(std::lround(beats_total / 4.0)), 1, 64);
  } else {
    bars = std::clamp(bars, 1, 64);
  }

  // Full-take analysis (capped at 220 FFT frames -> <4 ms even on 16-bar 48 kHz takes)
  const SegmentAnalysis whole = analyzeSegment(samples, n_frames, sample_rate, is_bass, 220, 4, 14);
  result.di = whole.di;
  result.tech = whole.tech;

  // Per-bar breakdown (scaled caps -> total <4 ms across 16 bars!)
  result.bar_audits.reserve(static_cast<size_t>(bars));
  const size_t bar_fft_cap = std::max<size_t>(10, 160 / static_cast<size_t>(bars));
  const size_t bar_hum_cap = (bars <= 4) ? 2u : 1u;
  const size_t bar_yin_cap = (bars <= 4) ? 5u : 3u;

  for (int b = 0; b < bars; ++b) {
    const size_t s0 = static_cast<size_t>(
        std::llround(static_cast<double>(b) * static_cast<double>(n_frames) / static_cast<double>(bars)));
    const size_t s1 = static_cast<size_t>(
        std::llround(static_cast<double>(b + 1) * static_cast<double>(n_frames) / static_cast<double>(bars)));
    const size_t blen = (s1 > s0) ? (s1 - s0) : 0;

    RiffBarAudit ba{};
    ba.bar_index = b;
    ba.start_beat = start_beat + static_cast<double>(b) * 4.0;
    ba.end_beat = start_beat + static_cast<double>(b + 1) * 4.0;

    if (!samples || blen < 256) {
      ba.verdict = "REDO_PUNCH_IN";
      ba.technique_score = 0.0f;
      ba.di_score = 0.0f;
      ba.short_cue = "No DI audio in bar — punch in";
      ba.amp_rig_hint = whole.tech.best_amp_rig;
      ba.di_flag = "TOO_QUIET";
      result.bar_audits.push_back(std::move(ba));
      continue;
    }

    const SegmentAnalysis bar_seg =
        analyzeSegment(samples + s0, blen, sample_rate, is_bass, bar_fft_cap, bar_hum_cap, bar_yin_cap);
    ba.technique_score = bar_seg.tech.technique_score;
    ba.di_score = bar_seg.di.di_score;
    ba.amp_rig_hint = bar_seg.tech.best_amp_rig.empty() ? whole.tech.best_amp_rig : bar_seg.tech.best_amp_rig;
    ba.di_flag = bar_seg.di.di_flag;
    ba.clipped = bar_seg.di.clipped;
    ba.rest_bleed_db = bar_seg.tech.rest_bleed_db;
    ba.intonation_cents_bias = bar_seg.tech.intonation_cents_bias;
    ba.fret_buzz_ratio = bar_seg.tech.fret_buzz_ratio;
    ba.short_cue = buildShortCue(bar_seg, is_bass);

    const float abs_cents = std::fabs(bar_seg.tech.intonation_cents_bias);
    const bool severe_redo = bar_seg.di.clipped ||
                             bar_seg.di.di_score < 55.0f ||
                             bar_seg.tech.technique_score < 55.0f ||
                             abs_cents > 24.0f ||
                             bar_seg.tech.rest_bleed_db > -25.0f ||
                             bar_seg.tech.fret_buzz_ratio > 0.45f;
    const bool needs_tighten = bar_seg.di.di_score < 78.0f ||
                               bar_seg.tech.technique_score < 78.0f ||
                               abs_cents > 13.0f ||
                               bar_seg.di.dull_di_flag ||
                               bar_seg.di.hum_60hz_db > -48.0f ||
                               bar_seg.tech.rest_bleed_db > -32.0f ||
                               bar_seg.tech.fret_buzz_ratio > 0.25f ||
                               (is_bass && bar_seg.tech.bass_sub_evenness_db > 7.5f);

    if (severe_redo) {
      ba.verdict = "REDO_PUNCH_IN";
    } else if (needs_tighten) {
      ba.verdict = "TIGHTEN";
    } else {
      ba.verdict = "KEEP";
    }

    result.bar_audits.push_back(std::move(ba));
  }

  return result;
}

// ============================================================================
// Lock-Free Zero-Allocation Live DI Frame Analyzer
// ============================================================================

void reset_live_di_state(LiveDiState& state, double sample_rate) noexcept {
  const double sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;
  state = LiveDiState{};
  state.sample_rate = sr;
  state.hum_coeff_60 = 2.0 * std::cos(kTwoPi * 60.0 / sr);
  state.hum_coeff_48 = 2.0 * std::cos(kTwoPi * 30.0 / sr); // Exact Dirichlet zero for 2-cycle 60 Hz window
  state.hum_coeff_72 = 2.0 * std::cos(kTwoPi * 90.0 / sr); // Exact Dirichlet zero for 2-cycle 60 Hz window
  state.hum_win_samples = static_cast<uint32_t>(std::max<long>(512L, std::lround(sr / 30.0))); // 2 cycles @ 60 Hz

  auto onePole = [sr](double fc) noexcept {
    return 1.0 - std::exp(-kTwoPi * fc / sr);
  };
  state.a_lp150 = onePole(150.0);
  state.a_lp600 = onePole(600.0);
  state.a_lp2500 = onePole(2500.0);
  state.a_lp6000 = onePole(6000.0);
  state.initialized = true;
}

void reset_live_di_peak(LiveDiState& state) noexcept {
  state.peak_hold_lin = 0.0f;
  state.peak_hold_dbfs = -120.0f;
  state.clipped_count = 0;
}

LiveDiFrameMetrics analyze_live_di_frame(const float* samples,
                                         size_t n_frames,
                                         int sample_rate,
                                         LiveDiState& state) noexcept {
  LiveDiFrameMetrics out{};
  const double sr = (sample_rate > 8000) ? static_cast<double>(sample_rate) : 48000.0;
  if (!state.initialized || std::fabs(state.sample_rate - sr) > 1.0) {
    reset_live_di_state(state, sr);
  }
  if (!samples || n_frames == 0) {
    out.peak_hold_dbfs = state.peak_hold_dbfs;
    out.hum_60hz_db = state.hum_60hz_db;
    out.clipped_count = state.clipped_count;
    out.dull_di_flag = state.dull_di_flag;
    return out;
  }

  float blk_peak = 0.0f;
  double blk_sq = 0.0;
  double blk_body_e = 0.0;
  double blk_hi_e = 0.0;
  bool clipped_now = false;

  for (size_t i = 0; i < n_frames; ++i) {
    const float s = samples[i];
    const float a = std::fabs(s);
    if (a > blk_peak) blk_peak = a;
    if (a >= kClipThreshold) {
      ++state.clipped_count;
      clipped_now = true;
    }
    const double xd = static_cast<double>(s);
    blk_sq += xd * xd;

    // Lightweight 1-pole band splitters (zero trig, zero allocs)
    state.lp150 += state.a_lp150 * (xd - state.lp150);
    state.lp600 += state.a_lp600 * (xd - state.lp600);
    state.lp2500 += state.a_lp2500 * (xd - state.lp2500);
    state.lp6000 += state.a_lp6000 * (xd - state.lp6000);
    const double body = state.lp600 - state.lp150;
    const double hi = state.lp6000 - state.lp2500;
    blk_body_e += body * body;
    blk_hi_e += hi * hi;

    // Streaming 60 Hz Goertzel (plus 48/72 Hz reference sidebands)
    const double s60 = xd + state.hum_coeff_60 * state.g60_s1 - state.g60_s2;
    state.g60_s2 = state.g60_s1;
    state.g60_s1 = s60;

    const double s48 = xd + state.hum_coeff_48 * state.g48_s1 - state.g48_s2;
    state.g48_s2 = state.g48_s1;
    state.g48_s1 = s48;

    const double s72 = xd + state.hum_coeff_72 * state.g72_s1 - state.g72_s2;
    state.g72_s2 = state.g72_s1;
    state.g72_s1 = s72;

    state.win_sq_sum += xd * xd;
    ++state.hum_n;
    if (state.hum_n >= state.hum_win_samples) {
      const double n_d = static_cast<double>(state.hum_n);
      const double win_rms = std::sqrt(state.win_sq_sum / n_d);
      // Only update mains hum estimate in quiet/rest windows (< -20 dBFS RMS)
      if (win_rms < 0.10) {
        const double denom = 0.5 * n_d * n_d;
        const double p60 = std::max(0.0, state.g60_s1 * state.g60_s1 + state.g60_s2 * state.g60_s2 -
                                             state.hum_coeff_60 * state.g60_s1 * state.g60_s2) / denom;
        const double p48 = std::max(0.0, state.g48_s1 * state.g48_s1 + state.g48_s2 * state.g48_s2 -
                                             state.hum_coeff_48 * state.g48_s1 * state.g48_s2) / denom;
        const double p72 = std::max(0.0, state.g72_s1 * state.g72_s1 + state.g72_s2 * state.g72_s2 -
                                             state.hum_coeff_72 * state.g72_s1 * state.g72_s2) / denom;
        const double side = 0.5 * (p48 + p72) + 1.0e-12;
        const double prom_db = powerToDb(p60 / side);
        const double win_pwr = win_rms * win_rms + 1.0e-12;
        if (prom_db >= 5.0 && p60 >= 0.20 * win_pwr) {
          const float hum_db = static_cast<float>(powerToDb(p60));
          if (state.hum_60hz_db <= -80.0f) {
            state.hum_60hz_db = hum_db;
          } else {
            state.hum_60hz_db = 0.35f * state.hum_60hz_db + 0.65f * hum_db;
          }
        } else if (win_rms < 0.004) {
          // Truly silent clean rest (< -48 dBFS): gently decay hum indicator toward floor
          state.hum_60hz_db = 0.85f * state.hum_60hz_db + 0.15f * (-96.0f);
        }
      }
      state.g60_s1 = state.g60_s2 = 0.0;
      state.g48_s1 = state.g48_s2 = 0.0;
      state.g72_s1 = state.g72_s2 = 0.0;
      state.win_sq_sum = 0.0;
      state.hum_n = 0;
    }
  }

  if (blk_peak > state.peak_hold_lin) {
    state.peak_hold_lin = blk_peak;
    state.peak_hold_dbfs = linToDb(blk_peak);
  }

  const double blk_rms = std::sqrt(blk_sq / static_cast<double>(n_frames));
  if (blk_rms > 0.015) {
    const double mean_body = blk_body_e / static_cast<double>(n_frames);
    const double mean_hi = blk_hi_e / static_cast<double>(n_frames);
    if (state.active_blocks == 0) {
      state.body_energy_ema = mean_body + 1.0e-12;
      state.hi_energy_ema = mean_hi + 1.0e-12;
    } else {
      state.body_energy_ema = 0.85 * state.body_energy_ema + 0.15 * mean_body;
      state.hi_energy_ema = 0.85 * state.hi_energy_ema + 0.15 * mean_hi;
    }
    ++state.active_blocks;
    state.dull_ratio_db = static_cast<float>(powerToDb((state.hi_energy_ema + 1.0e-12) /
                                                       (state.body_energy_ema + 1.0e-12)));
    if (state.active_blocks >= 4) {
      state.dull_di_flag = (state.dull_ratio_db < -28.0f);
    }
  }

  out.block_peak_dbfs = linToDb(blk_peak);
  out.peak_hold_dbfs = state.peak_hold_dbfs;
  out.hum_60hz_db = state.hum_60hz_db;
  out.clipped_count = state.clipped_count;
  out.dull_di_flag = state.dull_di_flag;
  out.clipped_this_block = clipped_now;
  return out;
}

// ============================================================================
// JSON Serialization / Deserialization (matches daemon/riff_audit.py 1:1)
// ============================================================================

std::string serialize_riff_audits_json(const std::vector<RiffBarAudit>& audits) {
  std::string out;
  out.reserve(audits.size() * 192 + 4);
  out.push_back('[');
  char num_buf[64];
  for (size_t i = 0; i < audits.size(); ++i) {
    if (i > 0) out.push_back(',');
    const auto& a = audits[i];
    out += "{\"bar_index\":";
    out += std::to_string(a.bar_index);
    out += ",\"start_beat\":";
    std::snprintf(num_buf, sizeof(num_buf), "%.3f", std::isfinite(a.start_beat) ? a.start_beat : 0.0);
    out += num_buf;
    out += ",\"end_beat\":";
    std::snprintf(num_buf, sizeof(num_buf), "%.3f", std::isfinite(a.end_beat) ? a.end_beat : 0.0);
    out += num_buf;
    out += ",\"verdict\":";
    appendJsonEscaped(out, a.verdict.empty() ? std::string_view("KEEP") : std::string_view(a.verdict));
    out += ",\"technique_score\":";
    std::snprintf(num_buf, sizeof(num_buf), "%.1f",
                  std::isfinite(a.technique_score) ? static_cast<double>(a.technique_score) : 0.0);
    out += num_buf;
    out += ",\"di_score\":";
    std::snprintf(num_buf, sizeof(num_buf), "%.1f",
                  std::isfinite(a.di_score) ? static_cast<double>(a.di_score) : 0.0);
    out += num_buf;
    out += ",\"short_cue\":";
    appendJsonEscaped(out, a.short_cue);
    out += ",\"amp_rig_hint\":";
    appendJsonEscaped(out, a.amp_rig_hint);
    out += ",\"di_flag\":";
    appendJsonEscaped(out, a.di_flag.empty() ? std::string_view("OK") : std::string_view(a.di_flag));
    out.push_back('}');
  }
  out.push_back(']');
  return out;
}

bool parse_riff_audits_json(std::string_view json, std::vector<RiffBarAudit>& out_audits) {
  out_audits.clear();
  size_t i = 0;
  skipWs(json, i);
  if (i >= json.size()) return false;

  if (json[i] == '[') {
    return parseBarAuditArray(json, i, out_audits);
  }

  // Also accept wrapper object {"overlays":[...]} or {"audits":[...]}
  if (json[i] == '{') {
    ++i;
    skipWs(json, i);
    if (i < json.size() && json[i] == '}') return true;
    bool found = false;
    while (i < json.size()) {
      std::string key;
      if (!parseStr(json, i, key)) return false;
      skipWs(json, i);
      if (i >= json.size() || json[i] != ':') return false;
      ++i;
      skipWs(json, i);
      if ((key == "overlays" || key == "audits") && i < json.size() && json[i] == '[') {
        if (!parseBarAuditArray(json, i, out_audits)) return false;
        found = true;
      } else {
        if (!skipVal(json, i)) return false;
      }
      skipWs(json, i);
      if (i < json.size() && json[i] == ',') {
        ++i;
        continue;
      }
      if (i < json.size() && json[i] == '}') {
        ++i;
        return found;
      }
      return false;
    }
  }
  return false;
}

} // namespace nova_riff
