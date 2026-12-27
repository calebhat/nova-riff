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

#include "nova_riff_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace nova_riff {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

// In-place radix-2 FFT for fast O(N log N) 1-second cross-correlation
inline void fftRadix2(double* re, double* im, size_t n, bool inverse) noexcept {
  size_t j = 0;
  for (size_t i = 1; i < n; ++i) {
    size_t bit = n >> 1;
    while (j & bit) {
      j ^= bit;
      bit >>= 1;
    }
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }

  for (size_t len = 2; len <= n; len <<= 1) {
    const double ang = (inverse ? kTwoPi : -kTwoPi) / static_cast<double>(len);
    const double wlen_re = std::cos(ang);
    const double wlen_im = std::sin(ang);
    const size_t half = len >> 1;
    for (size_t i = 0; i < n; i += len) {
      double w_re = 1.0;
      double w_im = 0.0;
      for (size_t k = 0; k < half; ++k) {
        const size_t u = i + k;
        const size_t v = u + half;
        const double vr = re[v] * w_re - im[v] * w_im;
        const double vi = re[v] * w_im + im[v] * w_re;
        re[v] = re[u] - vr;
        im[v] = im[u] - vi;
        re[u] += vr;
        im[u] += vi;
        const double next_wre = w_re * wlen_re - w_im * wlen_im;
        w_im = w_re * wlen_im + w_im * wlen_re;
        w_re = next_wre;
      }
    }
  }

  if (inverse) {
    const double inv_n = 1.0 / static_cast<double>(n);
    for (size_t i = 0; i < n; ++i) {
      re[i] *= inv_n;
      im[i] *= inv_n;
    }
  }
}

} // namespace

struct LatencyCalibrator::Impl {
  double sample_rate = 48000.0;
  double max_latency_ms = 150.0;
  size_t total_frames = 48000;
  size_t cursor = 0;
  std::vector<float> probe_buf;
  std::vector<float> loopback_buf;
};

LatencyCalibrator::LatencyCalibrator() : impl_(std::make_unique<Impl>()) {
  init(48000.0, 150.0);
}

LatencyCalibrator::~LatencyCalibrator() = default;

void LatencyCalibrator::init(double sample_rate, double max_latency_ms) {
  impl_->sample_rate = (sample_rate > 8000.0) ? sample_rate : 48000.0;
  impl_->max_latency_ms = std::clamp(max_latency_ms, 5.0, 400.0);
  impl_->total_frames = static_cast<size_t>(std::lround(impl_->sample_rate)); // 1.0 second
  impl_->probe_buf.assign(impl_->total_frames, 0.0f);
  impl_->loopback_buf.assign(impl_->total_frames, 0.0f);
  generateProbeSignal(impl_->probe_buf.data(), impl_->total_frames, impl_->sample_rate);
  impl_->cursor = 0;
}

void LatencyCalibrator::reset() noexcept {
  impl_->cursor = 0;
  std::fill(impl_->loopback_buf.begin(), impl_->loopback_buf.end(), 0.0f);
}

void LatencyCalibrator::generateProbeSignal(float* out_samples,
                                            size_t num_samples,
                                            double sample_rate) noexcept {
  if (!out_samples || num_samples == 0) {
    return;
  }
  std::memset(out_samples, 0, num_samples * sizeof(float));
  const double sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;

  // 4 non-periodic Golomb-spaced band-limited chirped metronome clicks inside [0.06s .. 0.74s]
  // leaving 260 ms tail for round-trip loopback latency capture!
  constexpr std::array<double, 4> kOnsetSec{0.060, 0.270, 0.520, 0.710};
  constexpr std::array<double, 4> kPolarity{1.0, -1.0, 1.0, 1.0};
  const size_t burst_len = std::max<size_t>(32, static_cast<size_t>(std::lround(0.008 * sr))); // 8 ms

  for (size_t b = 0; b < kOnsetSec.size(); ++b) {
    const size_t start = static_cast<size_t>(std::lround(kOnsetSec[b] * sr));
    if (start >= num_samples) {
      break;
    }
    const size_t end = std::min(num_samples, start + burst_len);
    for (size_t i = start; i < end; ++i) {
      const double t = static_cast<double>(i - start) / static_cast<double>(burst_len);
      // Fast attack Hann-like envelope * 600 Hz -> 4200 Hz linear FM chirp for razor-sharp xcorr peak
      const double win = std::sin(kPi * t) * std::exp(-2.2 * t);
      const double f_inst = 600.0 + 3600.0 * t;
      const double phase = kTwoPi * (600.0 * t + 1800.0 * t * t) * (static_cast<double>(burst_len) / sr);
      (void)f_inst;
      out_samples[i] = static_cast<float>(0.85 * kPolarity[b] * win * std::sin(phase));
    }
  }
}

LatencyCalibrator::Result LatencyCalibrator::estimateOffset(const float* reference_samples,
                                                            const float* loopback_samples,
                                                            size_t num_samples,
                                                            double sample_rate,
                                                            double max_latency_ms) noexcept {
  Result res{};
  if (!reference_samples || !loopback_samples || num_samples < 64) {
    return res;
  }
  const double sr = (sample_rate > 8000.0) ? sample_rate : 48000.0;
  const size_t max_lag = std::min<size_t>(
      num_samples - 1,
      static_cast<size_t>(std::lround(std::clamp(max_latency_ms, 1.0, 500.0) * 0.001 * sr)));

  double e_ref = 0.0;
  double e_loop = 0.0;
  for (size_t i = 0; i < num_samples; ++i) {
    const double r = static_cast<double>(reference_samples[i]);
    const double l = static_cast<double>(loopback_samples[i]);
    e_ref += r * r;
    e_loop += l * l;
  }
  if (e_ref <= 1e-12 || e_loop <= 1e-12) {
    return res;
  }

  // Next power of two >= 2 * num_samples for zero-padded linear cross-correlation
  size_t fft_n = 1;
  while (fft_n < 2 * num_samples) {
    fft_n <<= 1;
  }

  std::vector<double> a_re(fft_n, 0.0), a_im(fft_n, 0.0);
  std::vector<double> b_re(fft_n, 0.0), b_im(fft_n, 0.0);
  for (size_t i = 0; i < num_samples; ++i) {
    a_re[i] = static_cast<double>(loopback_samples[i]);
    b_re[i] = static_cast<double>(reference_samples[i]);
  }

  fftRadix2(a_re.data(), a_im.data(), fft_n, false);
  fftRadix2(b_re.data(), b_im.data(), fft_n, false);

  // R_ba[lag] = sum_n loopback[n + lag] * reference[n] -> IFFT(FFT(loopback) * conj(FFT(reference)))
  for (size_t k = 0; k < fft_n; ++k) {
    const double ar = a_re[k], ai = a_im[k];
    const double br = b_re[k], bi = -b_im[k]; // conjugate
    a_re[k] = ar * br - ai * bi;
    a_im[k] = ar * bi + ai * br;
  }
  fftRadix2(a_re.data(), a_im.data(), fft_n, true);

  const double norm_denom = std::sqrt(e_ref * e_loop);
  size_t best_lag = 0;
  double best_abs_corr = -1.0;
  double sum_bg_sq = 0.0;
  size_t bg_count = 0;

  for (size_t lag = 0; lag <= max_lag; ++lag) {
    const double c = std::fabs(a_re[lag]) / norm_denom;
    if (c > best_abs_corr) {
      best_abs_corr = c;
      best_lag = lag;
    }
  }

  // Compute background correlation RMS away from the main peak (+-64 samples) for SNR verification
  for (size_t lag = 0; lag <= max_lag; ++lag) {
    if (std::llabs(static_cast<int64_t>(lag) - static_cast<int64_t>(best_lag)) > 64) {
      const double c = a_re[lag] / norm_denom;
      sum_bg_sq += c * c;
      ++bg_count;
    }
  }
  const double bg_rms = (bg_count > 0) ? std::sqrt(sum_bg_sq / static_cast<double>(bg_count)) : 1e-6;
  const double snr_db = 20.0 * std::log10(std::max(best_abs_corr, 1e-9) / std::max(bg_rms, 1e-9));

  // Parabolic sub-sample refinement around best_lag
  double refined_lag = static_cast<double>(best_lag);
  if (best_lag > 0 && best_lag < max_lag) {
    const double y_m1 = std::fabs(a_re[best_lag - 1]);
    const double y_0 = std::fabs(a_re[best_lag]);
    const double y_p1 = std::fabs(a_re[best_lag + 1]);
    const double denom = 2.0 * (y_m1 - 2.0 * y_0 + y_p1);
    if (std::fabs(denom) > 1e-12 && y_0 >= y_m1 && y_0 >= y_p1) {
      refined_lag += std::clamp((y_m1 - y_p1) / denom, -0.5, 0.5);
    }
  }

  res.valid = (best_abs_corr >= 0.12 && snr_db >= 9.0);
  res.calib_offset_samples = static_cast<int64_t>(std::llround(refined_lag));
  res.calib_offset_ms = refined_lag * 1000.0 / sr;
  res.correlation_peak = static_cast<float>(best_abs_corr);
  res.snr_db = static_cast<float>(snr_db);
  return res;
}

void LatencyCalibrator::generateBlockAndCapture(float* out_probe,
                                                const float* in_loopback,
                                                size_t num_samples) noexcept {
  for (size_t i = 0; i < num_samples; ++i) {
    if (impl_->cursor < impl_->total_frames) {
      if (out_probe) {
        out_probe[i] = impl_->probe_buf[impl_->cursor];
      }
      if (in_loopback) {
        impl_->loopback_buf[impl_->cursor] = in_loopback[i];
      }
      ++impl_->cursor;
    } else if (out_probe) {
      out_probe[i] = 0.0f;
    }
  }
}

bool LatencyCalibrator::isCaptureComplete() const noexcept {
  return impl_->cursor >= impl_->total_frames;
}

LatencyCalibrator::Result LatencyCalibrator::computeStreamingResult() const noexcept {
  return estimateOffset(impl_->probe_buf.data(),
                        impl_->loopback_buf.data(),
                        impl_->total_frames,
                        impl_->sample_rate,
                        impl_->max_latency_ms);
}

} // namespace nova_riff
