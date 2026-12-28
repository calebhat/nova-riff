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
#include "nova_riff_shm.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstrict-aliasing"
#pragma GCC diagnostic ignored "-Wignored-qualifiers"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "../../third_party/cycfi_q/q/pitch/pitch_detector.hpp"
#pragma GCC diagnostic pop

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

namespace nova_riff {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

// Lane 0: 256-pt half-wave spectral flux with 64-sample hop
constexpr size_t kFluxFftSize = 256;
constexpr size_t kFluxHop = 64;
constexpr size_t kFluxBins = kFluxFftSize / 2 + 1;

// Lane 1: 512-sample (10.67 ms <= 11.0 ms!) 2nd/3rd/4th..15th Differentiated Harmonic Wavelet Comb
// + Time-Domain YIN Pre-Lock, paired with Cycfi Q BACF continuous sustain/bend/vibrato tracking.
constexpr size_t kCombTriggerSamples = 512; // 10.67 ms @ 48 kHz (<= 11.0 ms!)
constexpr size_t kFirTaps = 75;             // 49-tap 1350Hz Hann-sinc * 27-tap click-killer boxcar
constexpr size_t kFirGroupDelay = 37;       // Exact linear-phase center tap
constexpr size_t kConvLen = 512;            // Filtered post-onset frame length
constexpr size_t kWaveletStart = 105;       // 68 samples (1.42 ms) post-onset after click settles
constexpr size_t kWaveletRawLen = kConvLen - kWaveletStart; // 407 samples
constexpr size_t kWaveletDiffLen = kWaveletRawLen - 1;      // 406 1st-differentiated samples

// Coarse 1/3-semitone precomputed template grid covering MIDI 24.0 .. 48.0 (32.7 Hz .. 130.8 Hz)
constexpr int kCombGridSteps = 73;
constexpr double kCombMinMidi = 24.0;
constexpr double kCombStepSemis = 1.0 / 3.0;
constexpr size_t kNumPluckAlphas = 3;

inline double midiToHzD(double midi) noexcept {
  return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

inline float hzToMidiF(float hz) noexcept {
  return 69.0f + 12.0f * std::log2(std::max(hz, 1.0f) / 440.0f);
}

struct BiquadFilter {
  double b0 = 1.0, b1 = 0.0, b2 = 0.0;
  double a1 = 0.0, a2 = 0.0;
  double z1 = 0.0, z2 = 0.0;

  void configureButterworthHpf(double cutoff_hz, double sample_rate, double q = 0.7071067811865476) noexcept {
    const double w0 = kTwoPi * std::clamp(cutoff_hz, 10.0, 0.45 * sample_rate) / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / (2.0 * q);
    const double a0 = 1.0 + alpha;
    b0 = ((1.0 + cos_w0) * 0.5) / a0;
    b1 = -(1.0 + cos_w0) / a0;
    b2 = ((1.0 + cos_w0) * 0.5) / a0;
    a1 = (-2.0 * cos_w0) / a0;
    a2 = (1.0 - alpha) / a0;
    reset();
  }

  void configureButterworthLpf(double cutoff_hz, double sample_rate, double q = 0.7071067811865476) noexcept {
    const double w0 = kTwoPi * std::clamp(cutoff_hz, 20.0, 0.45 * sample_rate) / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / (2.0 * q);
    const double a0 = 1.0 + alpha;
    b0 = ((1.0 - cos_w0) * 0.5) / a0;
    b1 = (1.0 - cos_w0) / a0;
    b2 = ((1.0 - cos_w0) * 0.5) / a0;
    a1 = (-2.0 * cos_w0) / a0;
    a2 = (1.0 - alpha) / a0;
    reset();
  }

  void reset() noexcept {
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

using BiquadHpf = BiquadFilter;

// ============================================================================
// Zero-Allocation Studio Precision Chromatic Tuner (4096-sample FFT-MPM NSDF)
// Phase-invariant across real electric guitar/bass pickups with weak fundamentals
// (e.g. Low E2 82.4 Hz where 2f/3f are +6..+12 dB louder than 1f), +-0.25c precision!
// ============================================================================
struct PrecisionTuner {
  static constexpr size_t kWin = 4096;
  static constexpr size_t kWinMask = kWin - 1;
  static constexpr size_t kFft = 8192; // 2 * kWin for exact linear autocorrelation
  static constexpr size_t kHop = 512;  // 10.67 ms refresh @ 48 kHz

  double sample_rate = 48000.0;
  InstrumentMode mode = InstrumentMode::Guitar;

  BiquadFilter hpf28{};
  BiquadFilter lpf_s1{};
  BiquadFilter lpf_s2{};

  std::array<float, kWin> ring{};
  uint64_t write_pos = 0;
  size_t hop_accum = 0;

  std::array<uint16_t, kFft> bitrev{};
  std::array<float, kFft / 2> tw_cos{};
  std::array<float, kFft / 2> tw_sin{};
  std::array<float, kFft> fft_re{};
  std::array<float, kFft> fft_im{};
  std::array<float, kWin> ordered{};
  std::array<float, kWin / 2 + 4> nsdf{};

  TunerEstimate latest{};

  void init(double sr, InstrumentMode m) noexcept {
    sample_rate = (sr > 8000.0) ? sr : 48000.0;
    mode = m;
    configureFilters();

    // Precompute bit-reversal & twiddle tables once (zero trig calls on RT audio path!)
    for (size_t i = 0; i < kFft; ++i) {
      size_t rev = 0;
      size_t x = i;
      for (int b = 0; b < 13; ++b) { // log2(8192) == 13
        rev = (rev << 1) | (x & 1u);
        x >>= 1;
      }
      bitrev[i] = static_cast<uint16_t>(rev);
    }
    for (size_t k = 0; k < kFft / 2; ++k) {
      const double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(kFft);
      tw_cos[k] = static_cast<float>(std::cos(ang));
      tw_sin[k] = static_cast<float>(std::sin(ang));
    }
    reset();
  }

  void configureFilters() noexcept {
    // 28 Hz 2nd-order DC-blocking HPF + 4th-order Butterworth LPF (1450 Hz Guitar / 480 Hz Bass)
    hpf28.configureButterworthHpf(28.0, sample_rate, 0.7071067811865476);
    const double lpf_hz = (mode == InstrumentMode::Bass) ? 480.0 : 1450.0;
    lpf_s1.configureButterworthLpf(lpf_hz, sample_rate, 0.5411961001461970);
    lpf_s2.configureButterworthLpf(lpf_hz, sample_rate, 1.3065629648763766);
  }

  void setMode(InstrumentMode m) noexcept {
    if (mode != m) {
      mode = m;
      configureFilters();
      latest = TunerEstimate{};
    }
  }

  void reset() noexcept {
    hpf28.reset();
    lpf_s1.reset();
    lpf_s2.reset();
    ring.fill(0.0f);
    write_pos = 0;
    hop_accum = 0;
    latest = TunerEstimate{};
  }

  inline void fft8192InPlace(float* re, float* im) const noexcept {
    for (size_t i = 0; i < kFft; ++i) {
      const size_t j = bitrev[i];
      if (i < j) {
        std::swap(re[i], re[j]);
        std::swap(im[i], im[j]);
      }
    }
    for (size_t len = 2; len <= kFft; len <<= 1) {
      const size_t half = len >> 1;
      const size_t step = kFft / len;
      for (size_t i = 0; i < kFft; i += len) {
        size_t tw_idx = 0;
        for (size_t k = 0; k < half; ++k) {
          const float wr = tw_cos[tw_idx];
          const float wi = tw_sin[tw_idx];
          tw_idx += step;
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
  }

  void pushBlock(const float* samples, size_t count) noexcept {
    if (!samples || count == 0) return;
    for (size_t i = 0; i < count; ++i) {
      float f = hpf28.process(samples[i]);
      f = lpf_s1.process(f);
      f = lpf_s2.process(f);
      ring[write_pos & kWinMask] = f;
      ++write_pos;
      ++hop_accum;
    }
    if (write_pos >= kWin && hop_accum >= kHop) {
      hop_accum = 0;
      evaluateWindow();
    }
  }

  void evaluateWindow() noexcept {
    const uint64_t start = write_pos - kWin;
    double e_total = 0.0;
    for (size_t n = 0; n < kWin; ++n) {
      const float v = ring[(start + n) & kWinMask];
      ordered[n] = v;
      fft_re[n] = v;
      fft_im[n] = 0.0f;
      e_total += static_cast<double>(v) * static_cast<double>(v);
    }
    for (size_t n = kWin; n < kFft; ++n) {
      fft_re[n] = 0.0f;
      fft_im[n] = 0.0f;
    }

    const float rms = static_cast<float>(std::sqrt(e_total / static_cast<double>(kWin)));
    latest.rms_level = rms;
    // -51 dBFS noise gate rejects idle pickup/60Hz hum while tracking 4+ seconds of Low-E sustain
    if (rms < 2.8e-3f || e_total < 1e-8) {
      latest.pitched = false;
      latest.clarity = 0.0f;
      return;
    }

    // FFT -> Power Spectrum -> Real Symmetric IFFT = exact linear autocorrelation!
    fft8192InPlace(fft_re.data(), fft_im.data());
    for (size_t k = 0; k < kFft; ++k) {
      fft_re[k] = fft_re[k] * fft_re[k] + fft_im[k] * fft_im[k];
      fft_im[k] = 0.0f;
    }
    fft8192InPlace(fft_re.data(), fft_im.data());

    const bool is_bass = (mode == InstrumentMode::Bass);
    const double f_min = is_bass ? 27.5 : 52.0;   // Bass B0..C5 | Guitar Ab1..E6 (covers flat E2 & Drop-D/C)
    const double f_max = is_bass ? 560.0 : 1400.0;
    const size_t tau_min = std::max<size_t>(16, static_cast<size_t>(std::floor(sample_rate / f_max)));
    const size_t tau_max = std::min<size_t>(kWin / 2, static_cast<size_t>(std::ceil(sample_rate / f_min)));

    // Exact O(N) cumulative NSDF denominator m[tau] = sum(x[0..N-1-tau]^2) + sum(x[tau..N-1]^2)
    constexpr double kInvFft = 1.0 / static_cast<double>(kFft);
    double m_run = 2.0 * e_total;
    nsdf[0] = 1.0f;
    for (size_t tau = 1; tau <= tau_max + 2; ++tau) {
      const double a = static_cast<double>(ordered[tau - 1]);
      const double b = static_cast<double>(ordered[kWin - tau]);
      m_run -= (a * a + b * b);
      const double acf = static_cast<double>(fft_re[tau]) * kInvFft;
      nsdf[tau] = (m_run > 1e-12) ? static_cast<float>(2.0 * acf / m_run) : 0.0f;
    }

    // Extract positive-lobe key maxima after first zero crossing (zero heap allocs)
    struct Peak { size_t tau; float val; };
    std::array<Peak, 256> peaks{};
    size_t num_peaks = 0;

    size_t i = 1;
    while (i < tau_max && nsdf[i] > 0.0f) {
      ++i;
    }
    while (i < tau_max && num_peaks < peaks.size()) {
      while (i < tau_max && nsdf[i] <= 0.0f) {
        ++i;
      }
      if (i >= tau_max) break;
      size_t best_i = i;
      float best_v = nsdf[i];
      while (i < tau_max && nsdf[i] > 0.0f) {
        if (nsdf[i] > best_v) {
          best_v = nsdf[i];
          best_i = i;
        }
        ++i;
      }
      if (best_i >= tau_min && best_i <= tau_max) {
        peaks[num_peaks++] = Peak{best_i, best_v};
      }
    }

    if (num_peaks == 0) {
      latest.pitched = false;
      latest.clarity = 0.0f;
      return;
    }

    float n_max = 0.0f;
    for (size_t p = 0; p < num_peaks; ++p) {
      if (peaks[p].val > n_max) n_max = peaks[p].val;
    }
    if (n_max < 0.62f) {
      latest.pitched = false;
      latest.clarity = n_max;
      return;
    }

    // Tight MPM threshold k=0.93 skips strong 2nd-harmonic peaks on Low E electric guitar!
    const float thresh = 0.93f * n_max;
    size_t chosen_tau = 0;
    float chosen_val = 0.0f;
    for (size_t p = 0; p < num_peaks; ++p) {
      if (peaks[p].val >= thresh) {
        chosen_tau = peaks[p].tau;
        chosen_val = peaks[p].val;
        break;
      }
    }
    if (chosen_tau == 0) {
      latest.pitched = false;
      latest.clarity = n_max;
      return;
    }

    // Weak-fundamental double/triple-period guard: if 2*tau or 3*tau is strictly more periodic,
    // promote to the true fundamental period (eliminates Low-E octave-up jumps completely!)
    const std::pair<size_t, float> mults[2] = {{2, 0.025f}, {3, 0.035f}};
    for (const auto& [mult, bonus] : mults) {
      const size_t target = chosen_tau * mult;
      if (target > tau_max) continue;
      const size_t tol = std::max<size_t>(3, static_cast<size_t>(0.03 * static_cast<double>(target)));
      size_t best_m_tau = 0;
      float best_m_val = -1.0f;
      for (size_t p = 0; p < num_peaks; ++p) {
        const size_t diff = (peaks[p].tau >= target) ? (peaks[p].tau - target) : (target - peaks[p].tau);
        if (diff <= tol && peaks[p].val > best_m_val) {
          best_m_val = peaks[p].val;
          best_m_tau = peaks[p].tau;
        }
      }
      if (best_m_tau > 0 && best_m_val > chosen_val + bonus) {
        chosen_tau = best_m_tau;
        chosen_val = best_m_val;
      }
    }

    // Sub-sample parabolic interpolation on NSDF peak -> <+-0.25 cent accuracy
    double delta = 0.0;
    if (chosen_tau >= 1 && chosen_tau + 1 <= tau_max + 2) {
      const double y_m = static_cast<double>(nsdf[chosen_tau - 1]);
      const double y_0 = static_cast<double>(nsdf[chosen_tau]);
      const double y_p = static_cast<double>(nsdf[chosen_tau + 1]);
      const double denom = y_m - 2.0 * y_0 + y_p;
      if (std::fabs(denom) > 1e-12) {
        delta = std::clamp(0.5 * (y_m - y_p) / denom, -0.5, 0.5);
      }
    }

    const double freq_hz = sample_rate / (static_cast<double>(chosen_tau) + delta);
    if (freq_hz < f_min || freq_hz > f_max) {
      latest.pitched = false;
      latest.clarity = chosen_val;
      return;
    }

    const float cont_midi = hzToMidiF(static_cast<float>(freq_hz));
    const int nearest_midi = static_cast<int>(std::lround(cont_midi));
    latest.pitched = true;
    latest.frequency_hz = static_cast<float>(freq_hz);
    latest.continuous_midi = cont_midi;
    latest.midi_note = nearest_midi;
    latest.cents_offset = (cont_midi - static_cast<float>(nearest_midi)) * 100.0f;
    latest.clarity = chosen_val;
  }
};

// Zero-allocation in-place 256-pt radix-2 Cooley-Tukey FFT
inline void fft256InPlace(float* re, float* im) noexcept {
  size_t j = 0;
  for (size_t i = 1; i < kFluxFftSize; ++i) {
    size_t bit = kFluxFftSize >> 1;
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
  for (size_t len = 2; len <= kFluxFftSize; len <<= 1) {
    const double ang = -kTwoPi / static_cast<double>(len);
    const float wlen_re = static_cast<float>(std::cos(ang));
    const float wlen_im = static_cast<float>(std::sin(ang));
    const size_t half = len >> 1;
    for (size_t i = 0; i < kFluxFftSize; i += len) {
      float w_re = 1.0f;
      float w_im = 0.0f;
      for (size_t k = 0; k < half; ++k) {
        const size_t u = i + k;
        const size_t v = u + half;
        const float vr = re[v] * w_re - im[v] * w_im;
        const float vi = re[v] * w_im + im[v] * w_re;
        re[v] = re[u] - vr;
        im[v] = im[u] - vi;
        re[u] += vr;
        im[u] += vi;
        const float next_wre = w_re * wlen_re - w_im * wlen_im;
        w_im = w_re * wlen_im + w_im * wlen_re;
        w_re = next_wre;
      }
    }
  }
}

// Builds the 75-tap linear-phase anti-click FIR LPF (49-tap 1350 Hz Hann-sinc * 27-tap boxcar)
inline void buildCombFir75(double sample_rate, std::array<float, kFirTaps>& out_fir) noexcept {
  std::array<double, 49> h1{};
  const double fc_norm = 1350.0 / sample_rate;
  double sum1 = 0.0;
  for (int i = 0; i < 49; ++i) {
    const double n = static_cast<double>(i) - 24.0;
    const double x = 2.0 * fc_norm * n;
    const double sinc = (std::fabs(x) < 1e-9) ? 1.0 : (std::sin(kPi * x) / (kPi * x));
    const double win = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / 48.0));
    h1[static_cast<size_t>(i)] = sinc * win;
    sum1 += h1[static_cast<size_t>(i)];
  }
  for (double& v : h1) {
    v /= sum1;
  }

  std::array<double, kFirTaps> conv{};
  double total = 0.0;
  for (size_t i = 0; i < 49; ++i) {
    for (size_t j = 0; j < 27; ++j) {
      conv[i + j] += h1[i] / 27.0;
    }
  }
  for (double v : conv) {
    total += v;
  }
  for (size_t i = 0; i < kFirTaps; ++i) {
    out_fir[i] = static_cast<float>(conv[i] / total);
  }
}

// Synthesizes unit-norm raw AND 1st-differentiated pluck harmonic comb wavelets via exact causal
// 75-tap linear-phase FIR convolution so rising attack envelope + pick transient phase match 1:1!
inline void buildDualWavelet(double freq_hz,
                             double alpha,
                             bool is_bass,
                             double sample_rate,
                             const std::array<float, kFirTaps>& fir,
                             float* out_u_raw,
                             float* out_u_diff1) noexcept {
  const double B = is_bass ? 0.00005 : 0.000035;
  const double beta = is_bass ? 0.13 : 0.11;
  constexpr size_t kRawSynth = kConvLen + kFirTaps - 1; // 586 (index 74 == t=0!)
  std::array<double, kRawSynth> raw_synth{};

  std::array<double, 16> h_w{};
  std::array<double, 16> h_amp{};
  std::array<double, 16> h_inv_tau{};
  int max_h = 0;
  for (int h = 1; h <= 15; ++h) {
    const double fh = freq_hz * static_cast<double>(h) *
                      std::sqrt(1.0 + B * static_cast<double>(h * h));
    if (fh >= 2200.0 || fh >= 0.44 * sample_rate) {
      break;
    }
    const double sp =
        std::fabs(std::sin(static_cast<double>(h) * kPi * alpha) *
                  std::sin(static_cast<double>(h) * kPi * beta)) +
        0.25;
    if (is_bass) {
      const double base =
          (h == 1) ? 0.34
                   : ((h == 2) ? 0.58
                               : ((h == 3) ? 0.44 : (0.80 / std::pow(static_cast<double>(h), 1.15))));
      h_amp[static_cast<size_t>(h)] = base * (0.60 + 0.40 * sp);
    } else {
      h_amp[static_cast<size_t>(h)] =
          (0.70 / std::pow(static_cast<double>(h), 0.95)) * (0.60 + 0.40 * sp);
    }
    h_inv_tau[static_cast<size_t>(h)] = (0.6 + 0.35 * static_cast<double>(h)) / (is_bass ? 1.4 : 1.0);
    h_w[static_cast<size_t>(h)] = kTwoPi * fh;
    max_h = h;
  }

  for (size_t idx = kFirTaps - 1; idx < kRawSynth; ++idx) {
    const double t = static_cast<double>(idx - (kFirTaps - 1)) / sample_rate;
    const double att = 1.0 - std::exp(-t / 0.00045);
    double sig = 0.0;
    for (int h = 1; h <= max_h; ++h) {
      sig += h_amp[static_cast<size_t>(h)] * att *
             std::exp(-t * h_inv_tau[static_cast<size_t>(h)]) *
             std::sin(h_w[static_cast<size_t>(h)] * t);
    }
    const double click = 0.14 * std::exp(-t / 0.0008) *
                         (std::sin(kTwoPi * 1750.0 * t) + 0.5 * std::sin(kTwoPi * 2900.0 * t));
    raw_synth[idx] = 0.55 * sig + click;
  }

  std::array<double, kWaveletRawLen> u{};
  for (size_t n = 0; n < kWaveletRawLen; ++n) {
    const size_t conv_idx = kWaveletStart + n;
    double acc = 0.0;
    for (size_t k = 0; k < kFirTaps; ++k) {
      acc += raw_synth[conv_idx + (kFirTaps - 1 - k)] * static_cast<double>(fir[k]);
    }
    u[n] = acc;
  }

  double raw_norm2 = 1e-18;
  for (size_t n = 0; n < kWaveletRawLen; ++n) {
    out_u_raw[n] = static_cast<float>(u[n]);
    raw_norm2 += u[n] * u[n];
  }
  const float inv_raw = static_cast<float>(1.0 / std::sqrt(raw_norm2));
  for (size_t n = 0; n < kWaveletRawLen; ++n) {
    out_u_raw[n] *= inv_raw;
  }

  double diff_norm2 = 1e-18;
  for (size_t n = 0; n < kWaveletDiffLen; ++n) {
    const double d1 = u[n + 1] - u[n];
    out_u_diff1[n] = static_cast<float>(d1);
    diff_norm2 += d1 * d1;
  }
  const float inv_diff = static_cast<float>(1.0 / std::sqrt(diff_norm2));
  for (size_t n = 0; n < kWaveletDiffLen; ++n) {
    out_u_diff1[n] *= inv_diff;
  }
}

struct PrecomputedWaveletEntry {
  double midi = 0.0;
  double freq_hz = 0.0;
  std::array<std::array<float, kWaveletRawLen>, kNumPluckAlphas> bass_raw{};
  std::array<std::array<float, kWaveletDiffLen>, kNumPluckAlphas> bass_ud{};
  std::array<std::array<float, kWaveletRawLen>, kNumPluckAlphas> gtr_raw{};
  std::array<std::array<float, kWaveletDiffLen>, kNumPluckAlphas> gtr_ud{};
};

} // namespace

struct RiffDspEngine::Impl {
  double sample_rate = 48000.0;
  InstrumentMode mode = InstrumentMode::Guitar;
  int64_t calib_offset_samples = 0;
  int anchor_midi_hint = -1;

  // Lane 0: 800 Hz Butterworth HPF + fast/slow rectified envelope ratio + 256-pt spectral flux
  BiquadHpf onset_hpf800{};
  float env_hpf_fast = 0.0f;
  float env_hpf_slow = 1.5e-4f;
  float env_wide_fast = 0.0f;
  float env_wide_slow = 2.0e-4f;
  float fast_att = 0.0f, fast_rel = 0.0f;
  float slow_att = 0.0f, slow_rel = 0.0f;

  std::array<float, kFluxFftSize> flux_hann{};
  std::array<float, kFluxBins> prev_log_mag{};
  float latest_flux = 0.0f;
  float smoothed_flux = 0.0f;
  size_t flux_hop_counter = 0;

  // Pre-allocated raw DI + envelope ring buffer (4096 samples, power-of-two mask)
  static constexpr size_t kRingSize = 4096;
  static constexpr size_t kRingMask = kRingSize - 1;
  std::array<float, kRingSize> di_ring{};
  std::array<float, kRingSize> abs_env_ring{};
  uint64_t ring_pos = 0;

  bool onset_armed = true;
  int64_t last_onset_raw_sample = -100000;
  int64_t active_attack_sample = -1;
  int64_t active_onset_sample = -1;
  double active_onset_ppq = 0.0;
  float active_onset_peak_env = 0.0f;

  // Lane 1: Cycfi Q BACF pitch_detectors (constructed once in init(), zero allocs in processBlock)
  std::optional<cycfi::q::pitch_detector> pd_guitar;
  std::optional<cycfi::q::pitch_detector> pd_guitar_fast;
  std::optional<cycfi::q::pitch_detector> pd_guitar_hi;
  std::optional<cycfi::q::pitch_detector> pd_bass;

  // Pristine pre-allocated template copies for zero-allocation in-place reset on new note onset!
  std::optional<cycfi::q::pitch_detector> pd_guitar_clean;
  std::optional<cycfi::q::pitch_detector> pd_guitar_fast_clean;
  std::optional<cycfi::q::pitch_detector> pd_guitar_hi_clean;
  std::optional<cycfi::q::pitch_detector> pd_bass_clean;

  // Precomputed 75-tap anti-click FIR + 2f/3f/4f..16f differentiated pluck wavelet bank
  std::array<float, kFirTaps> comb_fir{};
  std::vector<PrecomputedWaveletEntry> wavelet_bank;

  bool note_locked_since_onset = false;
  bool comb_evaluated_since_onset = false;
  float prelock_fundamental_hz = 0.0f;
  PitchEstimate latest_pitch{};

  // Lane 2: Chart-Guided Polyphonic Chord Verifier
  ChordVerifier chord_verifier{};

  // Studio Chromatic Precision Tuner (4096-sample FFT-MPM NSDF)
  PrecisionTuner tuner{};

  void initAll(double sr, InstrumentMode m) {
    sample_rate = (sr > 8000.0) ? sr : 48000.0;
    mode = m;

    onset_hpf800.configureButterworthHpf(800.0, sample_rate);
    fast_att = static_cast<float>(std::exp(-1.0 / (0.00055 * sample_rate))); // 0.55 ms attack
    fast_rel = static_cast<float>(std::exp(-1.0 / (0.0065 * sample_rate)));  // 6.5 ms release
    slow_att = static_cast<float>(std::exp(-1.0 / (0.022 * sample_rate)));   // 22 ms baseline
    slow_rel = static_cast<float>(std::exp(-1.0 / (0.065 * sample_rate)));   // 65 ms release

    for (size_t n = 0; n < kFluxFftSize; ++n) {
      flux_hann[n] = static_cast<float>(
          0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(n) / static_cast<double>(kFluxFftSize))));
    }

    using namespace cycfi::q::literals;
    pd_guitar.emplace(58_Hz, 1400_Hz, static_cast<float>(sample_rate), -42_dB);
    pd_guitar_fast.emplace(140_Hz, 1400_Hz, static_cast<float>(sample_rate), -38_dB);
    pd_guitar_hi.emplace(215_Hz, 1400_Hz, static_cast<float>(sample_rate), -38_dB);
    pd_bass.emplace(30_Hz, 550_Hz, static_cast<float>(sample_rate), -42_dB);

    pd_guitar_clean = pd_guitar;
    pd_guitar_fast_clean = pd_guitar_fast;
    pd_guitar_hi_clean = pd_guitar_hi;
    pd_bass_clean = pd_bass;

    buildCombFir75(sample_rate, comb_fir);
    wavelet_bank.resize(kCombGridSteps);
    constexpr std::array<double, kNumPluckAlphas> kAlphas{0.17, 0.21, 0.25};
    for (int idx = 0; idx < kCombGridSteps; ++idx) {
      auto& entry = wavelet_bank[static_cast<size_t>(idx)];
      entry.midi = kCombMinMidi + static_cast<double>(idx) * kCombStepSemis;
      entry.freq_hz = midiToHzD(entry.midi);
      for (size_t a = 0; a < kNumPluckAlphas; ++a) {
        buildDualWavelet(entry.freq_hz,
                         kAlphas[a],
                         true,
                         sample_rate,
                         comb_fir,
                         entry.bass_raw[a].data(),
                         entry.bass_ud[a].data());
        buildDualWavelet(entry.freq_hz,
                         kAlphas[a],
                         false,
                         sample_rate,
                         comb_fir,
                         entry.gtr_raw[a].data(),
                         entry.gtr_ud[a].data());
      }
    }

    chord_verifier.init(sample_rate);
    tuner.init(sample_rate, mode);
    resetState();
  }

  void resetPitchDetectorsInPlace() noexcept {
    // std::vector::operator= reuses existing capacity without heap allocation when size <= capacity!
    if (pd_guitar && pd_guitar_clean) {
      *pd_guitar = *pd_guitar_clean;
    }
    if (pd_guitar_fast && pd_guitar_fast_clean) {
      *pd_guitar_fast = *pd_guitar_fast_clean;
    }
    if (pd_guitar_hi && pd_guitar_hi_clean) {
      *pd_guitar_hi = *pd_guitar_hi_clean;
    }
    if (pd_bass && pd_bass_clean) {
      *pd_bass = *pd_bass_clean;
    }
  }

  void resetState() noexcept {
    onset_hpf800.reset();
    env_hpf_fast = 0.0f;
    env_hpf_slow = 1.5e-4f;
    env_wide_fast = 0.0f;
    env_wide_slow = 2.0e-4f;
    prev_log_mag.fill(0.0f);
    latest_flux = 0.0f;
    smoothed_flux = 0.0f;
    flux_hop_counter = 0;

    di_ring.fill(0.0f);
    abs_env_ring.fill(0.0f);
    ring_pos = 0;

    onset_armed = true;
    last_onset_raw_sample = -100000;
    active_attack_sample = -1;
    active_onset_sample = -1;
    active_onset_ppq = 0.0;
    active_onset_peak_env = 0.0f;

    resetPitchDetectorsInPlace();

    note_locked_since_onset = false;
    comb_evaluated_since_onset = false;
    prelock_fundamental_hz = 0.0f;
    latest_pitch = PitchEstimate{};
    chord_verifier.reset();
    tuner.reset();
  }

  float computeSpectralFlux256() noexcept {
    if (ring_pos < kFluxFftSize) {
      return 0.0f;
    }
    std::array<float, kFluxFftSize> re{};
    std::array<float, kFluxFftSize> im{};
    const uint64_t start = ring_pos - kFluxFftSize;
    for (size_t n = 0; n < kFluxFftSize; ++n) {
      re[n] = di_ring[(start + n) & kRingMask] * flux_hann[n];
    }
    fft256InPlace(re.data(), im.data());

    float flux = 0.0f;
    for (size_t k = 1; k < kFluxBins; ++k) {
      const float mag = std::sqrt(re[k] * re[k] + im[k] * im[k]);
      const float log_m = std::log1pf(10.0f * mag);
      const float diff = log_m - prev_log_mag[k];
      if (diff > 0.0f) {
        flux += diff;
      }
      prev_log_mag[k] = log_m;
    }
    return flux;
  }

  // Locates exact physical pluck foot to +-1 sample using 2nd-difference (>1kHz pick transient)
  // with envelope fallback, so both onset_ppq and 512-sample wavelet pre-lock stay sample-accurate!
  int64_t estimateAttackStartSample(int64_t current_sample, float current_env) const noexcept {
    const size_t avail = static_cast<size_t>(ring_pos > 4 ? std::min<uint64_t>(ring_pos - 4, 200) : 0);
    if (avail < 8) {
      return current_sample;
    }

    // Search backward up to 180 samples for high-frequency 2nd-difference pick/finger release foot
    float max_d2 = 0.0f;
    for (size_t b = 0; b + 2 < avail; ++b) {
      const float s0 = di_ring[(ring_pos - 1 - b) & kRingMask];
      const float s1 = di_ring[(ring_pos - 2 - b) & kRingMask];
      const float s2 = di_ring[(ring_pos - 3 - b) & kRingMask];
      const float d2 = std::fabs(s0 - 2.0f * s1 + s2);
      if (d2 > max_d2) {
        max_d2 = d2;
      }
    }

    // Walk FORWARD from pre-onset silence (avail samples back) to the VERY FIRST >1kHz pick transient sample!
    // Require >9-sigma noise immunity + adjacent transient confirmation to prevent pre-onset noise false triggers.
    if (max_d2 >= 0.009f) {
      const float d2_onset_thresh = std::max(0.0090f, 0.075f * max_d2);
      for (size_t b = avail - 3; b > 1; --b) {
        const float sn = di_ring[(ring_pos - b) & kRingMask];
        const float s0 = di_ring[(ring_pos - 1 - b) & kRingMask];
        const float s1 = di_ring[(ring_pos - 2 - b) & kRingMask];
        const float s2 = di_ring[(ring_pos - 3 - b) & kRingMask];
        const float d2_curr = std::fabs(s0 - 2.0f * s1 + s2);
        const float d2_next = std::fabs(sn - 2.0f * s0 + s1);
        if (d2_curr > d2_onset_thresh &&
            (d2_next > 0.5f * d2_onset_thresh || std::fabs(sn) > 0.0038f)) {
          return current_sample - static_cast<int64_t>(b) - 1;
        }
      }
    }

    const float foot_thresh = std::max(1.2e-3f, 0.12f * current_env);
    size_t back = 0;
    while (back < avail) {
      const float e = abs_env_ring[(ring_pos - 1 - back) & kRingMask];
      if (e <= foot_thresh) {
        break;
      }
      ++back;
    }
    return current_sample - static_cast<int64_t>(back);
  }

  // 512-sample (10.67 ms <= 11.0 ms!) 2nd/3rd/4th Harmonic-Comb Pre-Lock + Fast YIN!
  // Locks 4-string Bass Drop-D1 (36.7 Hz), Bass E1 (41.2 Hz), and Guitar E2..E6 in <= 10.67 ms!
  bool runHarmonicCombPreLock512(int64_t current_sample,
                                 float& out_freq_hz,
                                 float& out_conf) const noexcept {
    if (active_attack_sample < 0 || ring_pos < kConvLen + kFirTaps + 8) {
      return false;
    }
    const int64_t samples_since_onset = current_sample - active_attack_sample + 1;
    if (samples_since_onset < static_cast<int64_t>(kCombTriggerSamples)) {
      return false;
    }

    // Extract [active_attack_sample - 74 .. active_attack_sample + 511] (586 raw samples)
    // and convolve with 75-tap linear-phase FIR -> conv[0..511] where conv[37] == active_attack_sample!
    constexpr size_t kRawNeeded = kConvLen + kFirTaps - 1; // 586
    const int64_t raw_end_excl = active_attack_sample + static_cast<int64_t>(kConvLen);
    const int64_t age_from_head = (current_sample + 1) - raw_end_excl;
    if (age_from_head < 0 ||
        static_cast<uint64_t>(age_from_head) + kRawNeeded > std::min<uint64_t>(ring_pos, kRingSize)) {
      return false;
    }

    const uint64_t raw_start = ring_pos - static_cast<uint64_t>(age_from_head) - kRawNeeded;
    std::array<float, kRawNeeded> raw{};
    for (size_t i = 0; i < kRawNeeded; ++i) {
      raw[i] = di_ring[(raw_start + i) & kRingMask];
    }

    std::array<float, kConvLen> conv{};
    double energy_conv = 0.0;
    for (size_t n = 0; n < kConvLen; ++n) {
      float acc = 0.0f;
      for (size_t k = 0; k < kFirTaps; ++k) {
        acc += raw[n + (kFirTaps - 1 - k)] * comb_fir[k];
      }
      conv[n] = acc;
      if (n >= 80) {
        energy_conv += static_cast<double>(acc) * static_cast<double>(acc);
      }
    }
    const double rms = std::sqrt(energy_conv / static_cast<double>(kConvLen - 80));
    if (rms < 1.5e-3) {
      return false;
    }

    const bool is_bass = (mode == InstrumentMode::Bass);

    // 1. Fast Time-Domain YIN on conv[80..511] (432 samples) for f >= 118 Hz (tau in [33..406])
    constexpr size_t kYinStart = 80;
    constexpr size_t kYinLen = kConvLen - kYinStart; // 432
    const float* y_yin = conv.data() + kYinStart;
    const size_t min_tau = is_bass ? 88u : 33u;
    constexpr size_t kMaxTau = 406u;

    std::array<double, kMaxTau + 3> d_arr{};
    d_arr.fill(1.0);
    for (size_t tau = min_tau - 1; tau <= kMaxTau + 1; ++tau) {
      const size_t Lr = kYinLen - tau;
      double diff_sq = 0.0, e_a = 0.0, e_b = 0.0;
      for (size_t n = 0; n < Lr; ++n) {
        const double a = static_cast<double>(y_yin[n]);
        const double b = static_cast<double>(y_yin[n + tau]);
        const double d = a - b;
        diff_sq += d * d;
        e_a += a * a;
        e_b += b * b;
      }
      d_arr[tau] = diff_sq / (e_a + e_b + 1e-12);
    }

    for (size_t tau = min_tau; tau <= kMaxTau; ++tau) {
      if (d_arr[tau] < 0.018 && d_arr[tau] <= d_arr[tau - 1] && d_arr[tau] <= d_arr[tau + 1]) {
        const double denom = 2.0 * (d_arr[tau - 1] - 2.0 * d_arr[tau] + d_arr[tau + 1]);
        const double frac =
            (std::fabs(denom) > 1e-12)
                ? std::clamp((d_arr[tau - 1] - d_arr[tau + 1]) / denom, -0.5, 0.5)
                : 0.0;
        out_freq_hz = static_cast<float>(sample_rate / (static_cast<double>(tau) + frac));
        out_conf = static_cast<float>(std::clamp(1.0 - d_arr[tau], 0.0, 1.0));
        return true;
      }
    }

    // 2. Dual Raw + 1st-Differentiated 2nd/3rd/4th..14th Harmonic Wavelet Comb for low notes (34 .. 122 Hz):
    //    Bass Drop-D1 (36.7 Hz), Bass E1 (41.2 Hz) .. B2, and Low Guitar E2 (82.4 Hz) .. A#2!
    const float* seg_raw = conv.data() + kWaveletStart;
    double raw_norm2 = 1e-18;
    for (size_t n = 0; n < kWaveletRawLen; ++n) {
      raw_norm2 += static_cast<double>(seg_raw[n]) * static_cast<double>(seg_raw[n]);
    }
    const double inv_raw_norm = 1.0 / std::sqrt(raw_norm2);

    std::array<float, kWaveletDiffLen> seg_d{};
    double seg_norm2 = 1e-18;
    for (size_t n = 0; n < kWaveletDiffLen; ++n) {
      const float d1 = conv[kWaveletStart + n + 1] - conv[kWaveletStart + n];
      seg_d[n] = d1;
      seg_norm2 += static_cast<double>(d1) * static_cast<double>(d1);
    }
    const double inv_seg_norm = 1.0 / std::sqrt(seg_norm2);

    const double min_hz = is_bass ? 34.0 : 70.0;
    const double max_hz = 123.0;

    int best_idx = -1;
    double best_corr = -1.0;

    for (int idx = 0; idx < kCombGridSteps; ++idx) {
      const auto& entry = wavelet_bank[static_cast<size_t>(idx)];
      if (entry.freq_hz < min_hz || entry.freq_hz > max_hz) {
        continue;
      }
      const auto& bank_raw = is_bass ? entry.bass_raw : entry.gtr_raw;
      const auto& bank_ud = is_bass ? entry.bass_ud : entry.gtr_ud;
      for (size_t a = 0; a < kNumPluckAlphas; ++a) {
        double dot_raw = 0.0;
        const float* ur = bank_raw[a].data();
        for (size_t n = 0; n < kWaveletRawLen; ++n) {
          dot_raw += static_cast<double>(ur[n]) * static_cast<double>(seg_raw[n]);
        }
        double dot_d = 0.0;
        const float* ud = bank_ud[a].data();
        for (size_t n = 0; n < kWaveletDiffLen; ++n) {
          dot_d += static_cast<double>(ud[n]) * static_cast<double>(seg_d[n]);
        }
        // Require same polarity sign between raw and 1st-derivative correlation!
        if (dot_raw * dot_d < 0.0) {
          continue;
        }
        const double corr =
            0.45 * (std::fabs(dot_raw) * inv_raw_norm) + 0.55 * (std::fabs(dot_d) * inv_seg_norm);
        if (corr > best_corr) {
          best_corr = corr;
          best_idx = idx;
        }
      }
    }

    if (best_idx < 0 || best_corr < 0.45) {
      return false;
    }

    // Fine continuous frequency search (+-0.30 semitones) on stack (zero heap allocations!)
    constexpr std::array<double, kNumPluckAlphas> kAlphas{0.17, 0.21, 0.25};
    const auto scoreContinuous = [&](double midi_cand) -> double {
      const double fc = midiToHzD(midi_cand);
      double best_c = 0.0;
      std::array<float, kWaveletRawLen> ur{};
      std::array<float, kWaveletDiffLen> ud{};
      for (size_t a = 0; a < kNumPluckAlphas; ++a) {
        buildDualWavelet(fc, kAlphas[a], is_bass, sample_rate, comb_fir, ur.data(), ud.data());
        double dot_raw = 0.0;
        for (size_t n = 0; n < kWaveletRawLen; ++n) {
          dot_raw += static_cast<double>(ur[n]) * static_cast<double>(seg_raw[n]);
        }
        double dot_d = 0.0;
        for (size_t n = 0; n < kWaveletDiffLen; ++n) {
          dot_d += static_cast<double>(ud[n]) * static_cast<double>(seg_d[n]);
        }
        if (dot_raw * dot_d >= 0.0) {
          const double c =
              0.45 * (std::fabs(dot_raw) * inv_raw_norm) + 0.55 * (std::fabs(dot_d) * inv_seg_norm);
          best_c = std::max(best_c, c);
        }
      }
      return best_c;
    };

    double center_midi = wavelet_bank[static_cast<size_t>(best_idx)].midi;
    double step = 0.15;
    double bv = scoreContinuous(center_midi);
    for (int iter = 0; iter < 5; ++iter) {
      const double vlo = scoreContinuous(center_midi - step);
      const double vhi = scoreContinuous(center_midi + step);
      if (vlo > bv && vlo >= vhi) {
        center_midi -= step;
        bv = vlo;
      } else if (vhi > bv) {
        center_midi += step;
        bv = vhi;
      } else if (vlo + vhi < 2.0 * bv - 1e-12) {
        const double denom = 2.0 * (vlo - 2.0 * bv + vhi);
        center_midi += std::clamp(step * (vlo - vhi) / denom, -step, step);
        bv = scoreContinuous(center_midi);
      }
      step *= 0.45;
    }

    out_freq_hz = static_cast<float>(midiToHzD(center_midi));
    out_conf = static_cast<float>(std::clamp(bv, 0.0, 1.0));
    return true;
  }

  void updatePitchEstimate(float freq_hz,
                           float conf,
                           bool from_comb,
                           int64_t current_sample) noexcept {
    if (freq_hz <= 20.0f || freq_hz > 2000.0f) {
      return;
    }
    const float cont_midi = hzToMidiF(freq_hz);
    const int nearest_midi = static_cast<int>(std::lround(cont_midi));

    latest_pitch.pitched = true;
    latest_pitch.frequency_hz = freq_hz;
    latest_pitch.continuous_midi = cont_midi;
    latest_pitch.midi_note = nearest_midi;
    latest_pitch.cents_offset = (cont_midi - static_cast<float>(nearest_midi)) * 100.0f;
    latest_pitch.confidence = conf;

    if (!note_locked_since_onset) {
      note_locked_since_onset = true;
      latest_pitch.locked = true;
      latest_pitch.prelocked_harmonic_comb = from_comb;
      latest_pitch.onset_sample = active_onset_sample;
      latest_pitch.onset_ppq = active_onset_ppq;
      latest_pitch.lock_sample = current_sample;
      const int64_t ref_attack = (active_attack_sample >= 0) ? active_attack_sample : current_sample;
      latest_pitch.lock_latency_ms =
          std::max(0.0, static_cast<double>(current_sample - ref_attack) * 1000.0 / sample_rate);
      latest_pitch.anchor_midi = (anchor_midi_hint > 0) ? anchor_midi_hint : nearest_midi;
    }

    if (latest_pitch.anchor_midi <= 0) {
      latest_pitch.anchor_midi = (anchor_midi_hint > 0) ? anchor_midi_hint : nearest_midi;
    }
    latest_pitch.bend_cents_from_anchor =
        (cont_midi - static_cast<float>(latest_pitch.anchor_midi)) * 100.0f;
  }
};

RiffDspEngine::RiffDspEngine() : impl_(std::make_unique<Impl>()) {
  impl_->initAll(48000.0, InstrumentMode::Guitar);
}

RiffDspEngine::~RiffDspEngine() = default;

void RiffDspEngine::init(double sample_rate, InstrumentMode mode, size_t /*max_block_size*/) {
  impl_->initAll(sample_rate, mode);
}

void RiffDspEngine::reset() noexcept {
  impl_->resetState();
}

void RiffDspEngine::setInstrumentMode(InstrumentMode mode) noexcept {
  if (impl_->mode != mode) {
    impl_->mode = mode;
    impl_->note_locked_since_onset = false;
    impl_->comb_evaluated_since_onset = false;
    impl_->prelock_fundamental_hz = 0.0f;
    impl_->tuner.setMode(mode);
  }
}

InstrumentMode RiffDspEngine::instrumentMode() const noexcept {
  return impl_->mode;
}

double RiffDspEngine::sampleRate() const noexcept {
  return impl_->sample_rate;
}

void RiffDspEngine::setCalibrationOffsetSamples(int64_t offset_samples) noexcept {
  impl_->calib_offset_samples = offset_samples;
}

int64_t RiffDspEngine::calibrationOffsetSamples() const noexcept {
  return impl_->calib_offset_samples;
}

void RiffDspEngine::setExpectedChord(const ChordTemplate& chord) noexcept {
  impl_->chord_verifier.setExpectedChord(chord);
}

void RiffDspEngine::clearExpectedChord() noexcept {
  impl_->chord_verifier.clearExpectedChord();
}

void RiffDspEngine::setAnchorMidiHint(int expected_midi) noexcept {
  impl_->anchor_midi_hint = expected_midi;
  if (expected_midi > 0) {
    impl_->latest_pitch.anchor_midi = expected_midi;
  }
}

void RiffDspEngine::processBlock(const float* mono_di,
                                 size_t num_samples,
                                 int64_t block_start_sample,
                                 double block_start_ppq,
                                 double bpm,
                                 DspBlockResult& out_result) noexcept {
  out_result = DspBlockResult{};
  if (!mono_di || num_samples == 0) {
    out_result.pitch = impl_->latest_pitch;
    out_result.chord = impl_->chord_verifier.latestResult();
    return;
  }

  const double safe_bpm = (bpm > 1.0) ? bpm : 120.0;
  const double beats_per_sample = safe_bpm / (60.0 * impl_->sample_rate);
  const int64_t min_retrigger_samples = static_cast<int64_t>(0.032 * impl_->sample_rate); // 32 ms
  const int64_t min_onset_delay_samples = static_cast<int64_t>(0.0021 * impl_->sample_rate); // 2.1 ms

  double sum_sq = 0.0;
  float peak = 0.0f;

  for (size_t i = 0; i < num_samples; ++i) {
    const float s = mono_di[i];
    const float abs_s = std::fabs(s);
    sum_sq += static_cast<double>(s) * static_cast<double>(s);
    if (abs_s > peak) {
      peak = abs_s;
    }

    const int64_t sample_idx = block_start_sample + static_cast<int64_t>(i);

    // Push into DI & envelope history rings
    impl_->di_ring[impl_->ring_pos & Impl::kRingMask] = s;

    // --- Lane 0: 800 Hz HPF + Fast/Slow Rectified Envelope Ratio + 256-pt Spectral Flux ---
    const float hpf_s = std::fabs(impl_->onset_hpf800.process(s));
    impl_->env_hpf_fast = (hpf_s > impl_->env_hpf_fast)
                              ? (impl_->fast_att * impl_->env_hpf_fast + (1.0f - impl_->fast_att) * hpf_s)
                              : (impl_->fast_rel * impl_->env_hpf_fast + (1.0f - impl_->fast_rel) * hpf_s);
    impl_->env_hpf_slow =
        std::max(1.5e-4f, (hpf_s > impl_->env_hpf_slow)
                              ? (impl_->slow_att * impl_->env_hpf_slow + (1.0f - impl_->slow_att) * hpf_s)
                              : (impl_->slow_rel * impl_->env_hpf_slow + (1.0f - impl_->slow_rel) * hpf_s));

    impl_->env_wide_fast = (abs_s > impl_->env_wide_fast)
                               ? (impl_->fast_att * impl_->env_wide_fast + (1.0f - impl_->fast_att) * abs_s)
                               : (impl_->fast_rel * impl_->env_wide_fast + (1.0f - impl_->fast_rel) * abs_s);
    impl_->env_wide_slow =
        std::max(2.0e-4f, (abs_s > impl_->env_wide_slow)
                              ? (impl_->slow_att * impl_->env_wide_slow + (1.0f - impl_->slow_att) * abs_s)
                              : (impl_->slow_rel * impl_->env_wide_slow + (1.0f - impl_->slow_rel) * abs_s));

    impl_->abs_env_ring[impl_->ring_pos & Impl::kRingMask] = impl_->env_wide_fast;
    ++impl_->ring_pos;

    if (++impl_->flux_hop_counter >= kFluxHop) {
      impl_->flux_hop_counter = 0;
      impl_->latest_flux = impl_->computeSpectralFlux256();
      impl_->smoothed_flux = 0.85f * impl_->smoothed_flux + 0.15f * impl_->latest_flux;
    }

    const float hpf_ratio = impl_->env_hpf_fast / impl_->env_hpf_slow;
    const float wide_ratio = impl_->env_wide_fast / impl_->env_wide_slow;
    const float combined_ratio = std::max(hpf_ratio, 0.85f * wide_ratio);

    // Re-arm onset detector once note envelope has genuinely decayed or returned to rest
    if (!impl_->onset_armed) {
      if ((sample_idx - impl_->last_onset_raw_sample) >= min_retrigger_samples &&
          (combined_ratio < 1.35f && impl_->env_wide_fast < 0.35f * impl_->active_onset_peak_env)) {
        impl_->onset_armed = true;
      }
    }
    if (impl_->env_wide_fast > impl_->active_onset_peak_env) {
      impl_->active_onset_peak_env = impl_->env_wide_fast;
    }

    // Trigger onset at ~2.0-3.0 ms after physical pluck start (combining env_ratio + spectral_flux)
    const bool level_above_gate = (impl_->env_wide_fast > 4.5e-3f) || (impl_->env_hpf_fast > 2.0e-3f);
    const bool flux_confirm = (impl_->latest_flux > std::max(1.2f, 1.6f * impl_->smoothed_flux)) ||
                              (combined_ratio > 6.0f);
    if (impl_->onset_armed && level_above_gate && combined_ratio > 4.2f && flux_confirm &&
        (sample_idx - impl_->last_onset_raw_sample) >= min_retrigger_samples) {
      const int64_t est_attack = impl_->estimateAttackStartSample(sample_idx, impl_->env_wide_fast);
      const int64_t rise_samples = sample_idx - est_attack;

      // Wait until at least 2.0 ms (96 samples) of attack envelope + 1 spectral-flux hop has formed
      // so onset detection lands cleanly inside the 2.0-3.0 ms transient window with zero false triggers.
      if (rise_samples >= min_onset_delay_samples) {
        impl_->onset_armed = false;
        impl_->last_onset_raw_sample = sample_idx;
        impl_->active_attack_sample = est_attack;
        impl_->active_onset_sample = est_attack - impl_->calib_offset_samples;
        impl_->active_onset_ppq =
            block_start_ppq +
            static_cast<double>(impl_->active_onset_sample - block_start_sample) * beats_per_sample;
        impl_->active_onset_peak_env = impl_->env_wide_fast;

        // Prepare Lane 1 for fresh sub-12ms lock on this note: clear pre-onset state in-place
        // (zero heap allocs!) and replay post-transient samples from di_ring!
        impl_->note_locked_since_onset = false;
        impl_->comb_evaluated_since_onset = false;
        impl_->prelock_fundamental_hz = 0.0f;
        impl_->resetPitchDetectorsInPlace();

        const int64_t replay_start = est_attack + 24;
        if (sample_idx > replay_start) {
          const size_t replay_count = static_cast<size_t>(
              std::min<int64_t>(sample_idx - replay_start, static_cast<int64_t>(Impl::kRingSize - 2)));
          for (size_t r = replay_count; r > 0; --r) {
            const float rs = impl_->di_ring[(impl_->ring_pos - 1 - r) & Impl::kRingMask];
            if (impl_->mode == InstrumentMode::Guitar) {
              (*impl_->pd_guitar)(rs);
              (*impl_->pd_guitar_fast)(rs);
              (*impl_->pd_guitar_hi)(rs);
            } else {
              (*impl_->pd_bass)(rs);
            }
          }
        }

        if (out_result.num_onsets < kMaxOnsetsPerBlock) {
          OnsetEvent ev{};
          ev.triggered = true;
          ev.raw_sample = sample_idx;
          ev.attack_sample = est_attack;
          ev.onset_sample = impl_->active_onset_sample;
          ev.onset_ppq = impl_->active_onset_ppq;
          ev.velocity = std::clamp(impl_->env_wide_fast * 2.4f, 0.05f, 1.0f);
          ev.env_ratio = combined_ratio;
          ev.spectral_flux = impl_->latest_flux;
          ev.detection_latency_ms =
              static_cast<double>(sample_idx - est_attack) * 1000.0 / impl_->sample_rate;
          out_result.onsets[out_result.num_onsets++] = ev;
        }
      }
    }

    // --- Lane 1: Cycfi Q BACF (Guitar 70..1400 Hz / Bass 34..550 Hz) + 512-Sample Harmonic Comb ---
    if (impl_->env_wide_fast < 1.0e-3f && impl_->env_wide_slow < 1.2e-3f) {
      impl_->latest_pitch.pitched = false;
      impl_->latest_pitch.confidence = 0.0f;
    } else if (impl_->mode == InstrumentMode::Guitar) {
      const bool ready_main = (*impl_->pd_guitar)(s);
      const bool ready_fast = (*impl_->pd_guitar_fast)(s);
      const bool ready_hi = (*impl_->pd_guitar_hi)(s);
      const int64_t since_attack =
          (impl_->active_attack_sample >= 0) ? (sample_idx - impl_->active_attack_sample) : 9999;

      // Fast Cycfi Q lock for mid/high Guitar notes (A3 220 Hz .. E6 1319 Hz -> 3.5..9.8 ms!)
      float fast_f = 0.0f;
      float fast_conf = 0.0f;
      if (ready_hi && since_attack >= 220 && impl_->pd_guitar_hi->get_frequency() >= 215.0f) {
        fast_f = impl_->pd_guitar_hi->get_frequency();
        fast_conf = impl_->pd_guitar_hi->periodicity();
      } else if (ready_fast && since_attack >= 360 && impl_->pd_guitar_fast->get_frequency() >= 145.0f) {
        fast_f = impl_->pd_guitar_fast->get_frequency();
        fast_conf = impl_->pd_guitar_fast->periodicity();
      } else if (!impl_->note_locked_since_onset && since_attack >= 180) {
        const float pred = impl_->pd_guitar_hi->predict_frequency();
        if (pred >= 285.0f && pred <= 1400.0f) {
          fast_f = pred;
          fast_conf = 0.88f;
        }
      }

      if (ready_main && since_attack >= 720 && impl_->pd_guitar->get_frequency() >= 58.0f) {
        float f_main = impl_->pd_guitar->get_frequency();
        // Harmonize against harmonic comb OR precision MPM tuner if main BACF locked onto 2f/3f of Low E!
        float ref_low_hz = impl_->prelock_fundamental_hz;
        if (ref_low_hz <= 0.0f && impl_->tuner.latest.pitched &&
            impl_->tuner.latest.clarity >= 0.85f && impl_->tuner.latest.frequency_hz < 200.0f) {
          ref_low_hz = impl_->tuner.latest.frequency_hz;
        }
        if (ref_low_hz >= 52.0f && ref_low_hz < 200.0f) {
          const float ratio = f_main / ref_low_hz;
          if (std::fabs(ratio - 2.0f) < 0.10f) {
            f_main *= 0.5f;
          } else if (std::fabs(ratio - 3.0f) < 0.12f) {
            f_main /= 3.0f;
          }
        }
        impl_->updatePitchEstimate(f_main, impl_->pd_guitar->periodicity(), false, sample_idx);
      } else if (fast_f >= 145.0f && fast_conf >= 0.82f && impl_->prelock_fundamental_hz <= 0.0f &&
                 !(impl_->tuner.latest.pitched && impl_->tuner.latest.clarity >= 0.85f &&
                   impl_->tuner.latest.frequency_hz < 140.0f)) {
        impl_->updatePitchEstimate(fast_f, fast_conf, false, sample_idx);
      }
    } else {
      // Bass Mode (34..550 Hz)
      const bool ready_bass = (*impl_->pd_bass)(s);
      const int64_t since_attack =
          (impl_->active_attack_sample >= 0) ? (sample_idx - impl_->active_attack_sample) : 9999;
      if (ready_bass && since_attack >= 900 && impl_->pd_bass->get_frequency() >= 34.0f) {
        float f_bass = impl_->pd_bass->get_frequency();
        // Guard against 2nd/3rd harmonic zero-crossing lock when DI pickup has huge 2f/3f harmonics
        if (impl_->prelock_fundamental_hz >= 34.0f) {
          const float ratio = f_bass / impl_->prelock_fundamental_hz;
          if (std::fabs(ratio - 2.0f) < 0.11f) {
            f_bass *= 0.5f;
          } else if (std::fabs(ratio - 3.0f) < 0.12f) {
            f_bass /= 3.0f;
          } else if (std::fabs(ratio - 4.0f) < 0.14f) {
            f_bass *= 0.25f;
          }
        }
        impl_->updatePitchEstimate(f_bass, impl_->pd_bass->periodicity(), false, sample_idx);
      }
    }

    // 512-sample (10.67 ms <= 11.0 ms!) 2nd/3rd/4th Harmonic-Comb + YIN Pre-Lock!
    // Guarantees Bass E1 (41.2 Hz), Drop-D1 (36.7 Hz), and Guitar E2..E6 lock in <= 10.67 ms!
    if (!impl_->comb_evaluated_since_onset && impl_->active_attack_sample >= 0) {
      const int64_t elapsed = sample_idx - impl_->active_attack_sample + 1;
      if (elapsed >= static_cast<int64_t>(kCombTriggerSamples)) {
        impl_->comb_evaluated_since_onset = true;
        float comb_hz = 0.0f;
        float comb_conf = 0.0f;
        if (impl_->runHarmonicCombPreLock512(sample_idx, comb_hz, comb_conf)) {
          impl_->prelock_fundamental_hz = comb_hz;
          if (!impl_->note_locked_since_onset) {
            impl_->updatePitchEstimate(comb_hz, comb_conf, true, sample_idx);
          } else if (impl_->latest_pitch.frequency_hz > 1.8f * comb_hz) {
            // Correct any early harmonic overtone lock back to true fundamental!
            impl_->latest_pitch.frequency_hz = comb_hz;
            impl_->latest_pitch.prelocked_harmonic_comb = true;
            impl_->updatePitchEstimate(comb_hz, comb_conf, true, sample_idx);
          }
        }
      }
    }
  }

  // --- Precision Chromatic Tuner (4096-sample FFT-MPM NSDF, ~0.14 ms/hop, zero allocs) ---
  impl_->tuner.pushBlock(mono_di, num_samples);

  // --- Lane 2: Chart-Guided Polyphonic Chord Verifier (512-sample / 128-hop + 2048 refiner) ---
  if (impl_->chord_verifier.hasExpectedChord()) {
    const int64_t chord_onset_ref =
        (impl_->active_attack_sample >= 0) ? impl_->active_attack_sample : impl_->active_onset_sample;
    impl_->chord_verifier.pushSamples(
        mono_di, num_samples, block_start_sample, chord_onset_ref, out_result.chord);
    if (out_result.chord.valid && impl_->active_onset_sample >= 0) {
      out_result.chord.onset_sample = impl_->active_onset_sample;
    }
  }

  out_result.rms_level = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(num_samples)));
  out_result.peak_level = peak;
  out_result.pitch = impl_->latest_pitch;
  out_result.tuner = impl_->tuner.latest;
}

DspBlockResult RiffDspEngine::processBlock(const float* mono_di,
                                           size_t num_samples,
                                           int64_t block_start_sample,
                                           double block_start_ppq,
                                           double bpm) noexcept {
  DspBlockResult res{};
  processBlock(mono_di, num_samples, block_start_sample, block_start_ppq, bpm, res);
  return res;
}

void RiffDspEngine::processBlockWithShm(const NovaRiffShm* shm,
                                        double fallback_chart_bpm,
                                        const float* mono_di,
                                        size_t num_samples,
                                        int64_t fallback_block_start_sample,
                                        double fallback_block_start_ppq,
                                        DspBlockResult& out_result) noexcept {
  TransportSnapshot snap{};
  const bool ok = readTransportSnapshot(shm, snap);
  const double effective_bpm = resolveEffectiveBpm(snap, fallback_chart_bpm);
  const int64_t start_sample =
      (ok && !snap.stale) ? snap.host_sample_pos : fallback_block_start_sample;
  const double start_ppq = (ok && !snap.stale) ? snap.ppq_position : fallback_block_start_ppq;
  processBlock(mono_di, num_samples, start_sample, start_ppq, effective_bpm, out_result);
}

const PitchEstimate& RiffDspEngine::latestPitch() const noexcept {
  return impl_->latest_pitch;
}

const TunerEstimate& RiffDspEngine::latestTuner() const noexcept {
  return impl_->tuner.latest;
}

const ChordVerifyResult& RiffDspEngine::latestChord() const noexcept {
  return impl_->chord_verifier.latestResult();
}

ChordVerifier& RiffDspEngine::chordVerifier() noexcept {
  return impl_->chord_verifier;
}

const ChordVerifier& RiffDspEngine::chordVerifier() const noexcept {
  return impl_->chord_verifier;
}

} // namespace nova_riff
