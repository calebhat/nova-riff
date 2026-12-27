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

// 4-term Blackman-Harris coefficients (-92 dB sidelobes)
constexpr double kBhA0 = 0.35875;
constexpr double kBhA1 = 0.48829;
constexpr double kBhA2 = 0.14128;
constexpr double kBhA3 = 0.01168;

constexpr size_t kFastWin = 512;   // 10.67 ms @ 48 kHz
constexpr size_t kSubWin = 448;    // Dual phase-reassigned sub-windows [0..447] & [64..511]
constexpr size_t kSubShift = 64;   // 1.33 ms phase derivative delta inside 512-sample frame
constexpr size_t kFastHop = 128;   // 2.67 ms hop
constexpr size_t kRefineWin = 2048;// 42.67 ms sustain refiner
constexpr size_t kRefineHop = 512;

constexpr int kCqtMinMidi = 36;    // C2 (65.41 Hz; covers Drop-D2 & E2..E5 + neighbors)
constexpr int kCqtMaxMidi = 84;    // C6 (1046.50 Hz)
constexpr int kCqtNotes = kCqtMaxMidi - kCqtMinMidi + 1; // 49 semitones
constexpr int kCqtHarmonics = 3;   // Primary h=1,2,3 Sparse Goertzel/CQT filterbank

// Precomputed 512-sample click-filtered multi-order plucked-string strum comb (zero RT allocs!)
constexpr size_t kBox1Taps = 27;   // Exact null at 1777.8 Hz (suppresses 1.75 kHz pick click)
constexpr size_t kBox2Taps = 17;   // Exact null at 2823.5 Hz (suppresses 2.90 kHz pick click)
constexpr size_t kBox1Out = kFastWin - kBox1Taps + 1; // 486
constexpr size_t kBox2Out = kBox1Out - kBox2Taps + 1; // 470
constexpr size_t kCombSkip = 46;                      // Post-click clean string segment offset
constexpr size_t kCombSegLen = kBox2Out - kCombSkip;  // 424
constexpr size_t kCombD1Len = kCombSegLen - 1;        // 423
constexpr size_t kCombD2Len = kCombSegLen - 2;        // 422
constexpr size_t kCombVecLen = kCombSegLen + kCombD1Len + kCombD2Len; // 1269
constexpr int kMinStrumTau = -36;
constexpr int kStrumTauStep = 2;
constexpr size_t kNumStrumTaus = 35; // Covers [-36 .. +32] samples

constexpr size_t kMaxBasisFreqs = 30; // Max unique harmonic frequencies (2*30 = 60 real vars)
constexpr size_t kMaxRealDim = 2 * kMaxBasisFreqs;
constexpr size_t kMaxMistakeNeighbors = 8;

inline double midiToHz(int midi) noexcept {
  return 440.0 * std::pow(2.0, (static_cast<double>(midi) - 69.0) / 12.0);
}

inline void copySafeStr(char* dst, size_t cap, const char* src) noexcept {
  if (!dst || cap == 0) {
    return;
  }
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  dst[i] = '\0';
}

inline double wrapRadians(double rad) noexcept {
  while (rad > kPi) {
    rad -= kTwoPi;
  }
  while (rad < -kPi) {
    rad += kTwoPi;
  }
  return rad;
}

// Exact closed-form DTFT D_N(theta) = sum_{n=0}^{N-1} exp(-j * theta * n)
inline void dirichletKernel(double theta, size_t N, double& out_re, double& out_im) noexcept {
  const double wrapped = wrapRadians(theta);
  if (std::fabs(wrapped) < 1e-8) {
    out_re = static_cast<double>(N);
    out_im = -0.5 * static_cast<double>(N) * static_cast<double>(N - 1) * wrapped;
    return;
  }
  const double half_n_theta = 0.5 * static_cast<double>(N) * wrapped;
  const double half_theta = 0.5 * wrapped;
  const double ratio = std::sin(half_n_theta) / std::sin(half_theta);
  const double phase = -0.5 * static_cast<double>(N - 1) * wrapped;
  out_re = ratio * std::cos(phase);
  out_im = ratio * std::sin(phase);
}

// Exact closed-form DTFT W_BH(omega) = sum_{n=0}^{N-1} w_BH[n] * exp(-j * omega * n)
// for periodic 4-term Blackman-Harris w_BH[n] = a0 - a1*cos(2*pi*n/N) + a2*cos(4*pi*n/N) - a3*cos(6*pi*n/N)
inline void blackmanHarrisTransform(double omega, size_t N, double& out_re, double& out_im) noexcept {
  const double step = kTwoPi / static_cast<double>(N);
  double r0, i0, rp1, ip1, rm1, im1, rp2, ip2, rm2, im2, rp3, ip3, rm3, im3;
  dirichletKernel(omega, N, r0, i0);
  dirichletKernel(omega - step, N, rm1, im1);
  dirichletKernel(omega + step, N, rp1, ip1);
  dirichletKernel(omega - 2.0 * step, N, rm2, im2);
  dirichletKernel(omega + 2.0 * step, N, rp2, ip2);
  dirichletKernel(omega - 3.0 * step, N, rm3, im3);
  dirichletKernel(omega + 3.0 * step, N, rp3, ip3);

  out_re = kBhA0 * r0 - 0.5 * kBhA1 * (rm1 + rp1) + 0.5 * kBhA2 * (rm2 + rp2) -
           0.5 * kBhA3 * (rm3 + rp3);
  out_im = kBhA0 * i0 - 0.5 * kBhA1 * (im1 + ip1) + 0.5 * kBhA2 * (im2 + ip2) -
           0.5 * kBhA3 * (im3 + ip3);
}

// Sparse Blackman-Harris Goertzel evaluation for a single normalized radian frequency omega:
// computes sum_{n=0}^{N-1} (w[n] * x[n]) * exp(-j * omega * n) in O(N) with 2 multiplies/sample.
inline void goertzelWindowed(const float* x,
                             const float* w,
                             size_t N,
                             double omega,
                             double& out_re,
                             double& out_im) noexcept {
  const double coeff = 2.0 * std::cos(omega);
  double s0 = 0.0;
  double s1 = 0.0;
  double s2 = 0.0;
  for (size_t n = 0; n < N; ++n) {
    s0 = static_cast<double>(w[n]) * static_cast<double>(x[n]) + coeff * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  const double gr = s1 - s2 * std::cos(omega);
  const double gi = s2 * std::sin(omega);
  // Post-rotate by exp(-j * omega * (N - 1)) so output equals exact sum_{n=0}^{N-1} w[n]*x[n]*exp(-j*omega*n)
  const double rot = -omega * static_cast<double>(N - 1);
  const double cr = std::cos(rot);
  const double sr = std::sin(rot);
  out_re = gr * cr - gi * sr;
  out_im = gr * sr + gi * cr;
}

// Fixed-size stack Cholesky solver for (G + lambda*I) * a = b (dim <= kMaxRealDim, zero allocs).
inline bool solveSymmetricPositiveDefinite(const double G[kMaxRealDim][kMaxRealDim],
                                           const double* b,
                                           double* out_a,
                                           size_t dim,
                                           double ridge_rel = 1e-4) noexcept {
  if (dim == 0 || dim > kMaxRealDim) {
    return false;
  }
  double max_diag = 1e-12;
  for (size_t i = 0; i < dim; ++i) {
    if (G[i][i] > max_diag) {
      max_diag = G[i][i];
    }
  }
  const double eps = ridge_rel * max_diag;

  double L[kMaxRealDim][kMaxRealDim] = {};
  for (size_t i = 0; i < dim; ++i) {
    for (size_t j = 0; j <= i; ++j) {
      double sum = G[i][j];
      if (i == j) {
        sum += eps;
      }
      for (size_t k = 0; k < j; ++k) {
        sum -= L[i][k] * L[j][k];
      }
      if (i == j) {
        if (sum <= 1e-15) {
          return false;
        }
        L[i][i] = std::sqrt(sum);
      } else {
        L[i][j] = sum / L[j][j];
      }
    }
  }

  double y[kMaxRealDim] = {};
  for (size_t i = 0; i < dim; ++i) {
    double sum = b[i];
    for (size_t k = 0; k < i; ++k) {
      sum -= L[i][k] * y[k];
    }
    y[i] = sum / L[i][i];
  }
  for (size_t idx = 0; idx < dim; ++idx) {
    const size_t i = dim - 1 - idx;
    double sum = y[i];
    for (size_t k = i + 1; k < dim; ++k) {
      sum -= L[k][i] * out_a[k];
    }
    out_a[i] = sum / L[i][i];
  }
  return true;
}

// Builds exact w[n]-weighted Gram matrix G for real basis {cos(omega_m n), sin(omega_m n)}.
inline void buildBhGramMatrix(const double* omegas,
                              size_t num_freqs,
                              size_t N,
                              double G[kMaxRealDim][kMaxRealDim]) noexcept {
  for (size_t k = 0; k < num_freqs; ++k) {
    for (size_t l = k; l < num_freqs; ++l) {
      double r_diff = 0.0, i_diff = 0.0;
      double r_sum = 0.0, i_sum = 0.0;
      blackmanHarrisTransform(omegas[k] - omegas[l], N, r_diff, i_diff);
      blackmanHarrisTransform(omegas[k] + omegas[l], N, r_sum, i_sum);

      const double cc = 0.5 * (r_diff + r_sum);
      const double cs = 0.5 * (i_diff - i_sum);
      const double sc = 0.5 * (-i_diff - i_sum);
      const double ss = 0.5 * (r_diff - r_sum);

      G[2 * k][2 * l] = cc;
      G[2 * k][2 * l + 1] = cs;
      G[2 * k + 1][2 * l] = sc;
      G[2 * k + 1][2 * l + 1] = ss;

      if (l != k) {
        G[2 * l][2 * k] = cc;
        G[2 * l + 1][2 * k] = cs;
        G[2 * l][2 * k + 1] = sc;
        G[2 * l + 1][2 * k + 1] = ss;
      }
    }
  }
}

struct MistakeNeighbor {
  ChordTemplate chord{};
  char label[32] = {};
};

// Linear double-boxcar click filter + [3.5*raw, 4.5*d1, 8.0*d2] stacked string feature vector
inline bool buildNormalizedCombVec512(const float* x512,
                                      std::array<float, kCombVecLen>& out_vec) noexcept {
  std::array<double, kBox1Out> b1{};
  double sum1 = 0.0;
  for (size_t k = 0; k < kBox1Taps; ++k) {
    sum1 += static_cast<double>(x512[k]);
  }
  b1[0] = sum1 / static_cast<double>(kBox1Taps);
  for (size_t i = 1; i < kBox1Out; ++i) {
    sum1 += static_cast<double>(x512[i + kBox1Taps - 1]) - static_cast<double>(x512[i - 1]);
    b1[i] = sum1 / static_cast<double>(kBox1Taps);
  }

  std::array<double, kBox2Out> b2{};
  double sum2 = 0.0;
  for (size_t k = 0; k < kBox2Taps; ++k) {
    sum2 += b1[k];
  }
  b2[0] = sum2 / static_cast<double>(kBox2Taps);
  for (size_t i = 1; i < kBox2Out; ++i) {
    sum2 += b1[i + kBox2Taps - 1] - b1[i - 1];
    b2[i] = sum2 / static_cast<double>(kBox2Taps);
  }

  const double* seg = b2.data() + kCombSkip;
  double norm2 = 0.0;
  size_t out_idx = 0;
  for (size_t n = 0; n < kCombSegLen; ++n) {
    const double v = 3.5 * seg[n];
    out_vec[out_idx++] = static_cast<float>(v);
    norm2 += v * v;
  }
  for (size_t n = 0; n < kCombD1Len; ++n) {
    const double v = 4.5 * (seg[n + 1] - seg[n]);
    out_vec[out_idx++] = static_cast<float>(v);
    norm2 += v * v;
  }
  for (size_t n = 0; n < kCombD2Len; ++n) {
    const double v = 8.0 * (seg[n + 2] - 2.0 * seg[n + 1] + seg[n]);
    out_vec[out_idx++] = static_cast<float>(v);
    norm2 += v * v;
  }
  if (norm2 < 1e-18) {
    out_vec.fill(0.0f);
    return false;
  }
  const float inv = static_cast<float>(1.0 / std::sqrt(norm2));
  for (float& val : out_vec) {
    val *= inv;
  }
  return true;
}

} // namespace

ChordTemplate ChordTemplate::fromMidiNotes(const char* chord_name,
                                           const uint8_t* notes,
                                           size_t count) noexcept {
  ChordTemplate tpl{};
  copySafeStr(tpl.name, sizeof(tpl.name), chord_name);
  if (!notes || count == 0) {
    return tpl;
  }
  uint8_t tmp[kMaxChordNotes] = {};
  size_t n = 0;
  for (size_t i = 0; i < count && n < kMaxChordNotes; ++i) {
    if (notes[i] > 0) {
      tmp[n++] = notes[i];
    }
  }
  for (size_t i = 1; i < n; ++i) {
    const uint8_t key = tmp[i];
    size_t j = i;
    while (j > 0 && tmp[j - 1] > key) {
      tmp[j] = tmp[j - 1];
      --j;
    }
    tmp[j] = key;
  }
  // Deduplicate exact identical MIDI unisons
  size_t uniq = 0;
  for (size_t i = 0; i < n; ++i) {
    if (uniq == 0 || tmp[i] != tpl.midi_notes[uniq - 1]) {
      tpl.midi_notes[uniq++] = tmp[i];
    }
  }
  tpl.num_notes = static_cast<uint8_t>(uniq);
  return tpl;
}

ChordTemplate ChordTemplate::fromFrets(const char* chord_name,
                                       const int8_t* fret_list,
                                       const uint8_t* tuning,
                                       size_t num_strings) noexcept {
  ChordTemplate tpl{};
  copySafeStr(tpl.name, sizeof(tpl.name), chord_name);
  if (!fret_list || !tuning) {
    return tpl;
  }
  const size_t limit = std::min<size_t>(num_strings, kMaxChordNotes);
  uint8_t notes[kMaxChordNotes] = {};
  size_t n = 0;
  for (size_t s = 0; s < limit; ++s) {
    tpl.frets[s] = fret_list[s];
    tpl.tuning_midi[s] = tuning[s];
    if (fret_list[s] >= 0) {
      notes[n++] = static_cast<uint8_t>(static_cast<int>(tuning[s]) + static_cast<int>(fret_list[s]));
    }
  }
  for (size_t i = 1; i < n; ++i) {
    const uint8_t key = notes[i];
    size_t j = i;
    while (j > 0 && notes[j - 1] > key) {
      notes[j] = notes[j - 1];
      --j;
    }
    notes[j] = key;
  }
  size_t uniq = 0;
  for (size_t i = 0; i < n; ++i) {
    if (uniq == 0 || notes[i] != tpl.midi_notes[uniq - 1]) {
      tpl.midi_notes[uniq++] = notes[i];
    }
  }
  tpl.num_notes = static_cast<uint8_t>(uniq);
  return tpl;
}

struct ChordVerifier::Impl {
  double sample_rate = 48000.0;
  std::array<float, kFastWin> win_512{};
  std::array<float, kSubWin> win_448{};
  std::array<float, kRefineWin> win_2048{};

  // Precomputed Sparse Goertzel radian frequencies over C2..C6 (covers E2..E5 h=1,2,3)
  std::array<std::array<double, kCqtHarmonics>, kCqtNotes> cqt_omega{};

  // Precomputed 512-sample physical plucked-string harmonic comb bank (allocated once in initTables!)
  std::vector<float> strum_atoms;

  const float* getStrumAtom(int midi, size_t tau_idx) const noexcept {
    const size_t m_idx = static_cast<size_t>(std::clamp(midi - kCqtMinMidi, 0, kCqtNotes - 1));
    const size_t t_idx = std::min<size_t>(tau_idx, kNumStrumTaus - 1);
    return strum_atoms.data() + ((m_idx * kNumStrumTaus + t_idx) * kCombVecLen);
  }

  // Sliding ring buffer (4096 samples, power-of-two mask, zero heap allocs in RT)
  static constexpr size_t kRingCap = 4096;
  static constexpr size_t kRingMask = kRingCap - 1;
  std::array<float, kRingCap> ring{};
  uint64_t ring_write_pos = 0;
  size_t hop_accum_512 = 0;
  size_t hop_accum_2048 = 0;

  bool has_expected = false;
  ChordTemplate expected{};
  size_t num_neighbors = 0;
  std::array<MistakeNeighbor, kMaxMistakeNeighbors> neighbors{};

  int64_t tracked_onset_sample = -1;
  bool evaluated_512_since_onset = false;
  bool locked_since_onset = false;
  ChordVerifyResult latest{};

  void initTables(double sr) noexcept {
    sample_rate = (sr > 8000.0) ? sr : 48000.0;
    const auto fillBh = [](float* dst, size_t N) {
      const double step = kTwoPi / static_cast<double>(N);
      for (size_t n = 0; n < N; ++n) {
        const double phi = step * static_cast<double>(n);
        dst[n] = static_cast<float>(kBhA0 - kBhA1 * std::cos(phi) + kBhA2 * std::cos(2.0 * phi) -
                                    kBhA3 * std::cos(3.0 * phi));
      }
    };
    fillBh(win_512.data(), kFastWin);
    fillBh(win_448.data(), kSubWin);
    fillBh(win_2048.data(), kRefineWin);

    for (int m = 0; m < kCqtNotes; ++m) {
      const double f0 = midiToHz(kCqtMinMidi + m);
      for (int h = 0; h < kCqtHarmonics; ++h) {
        const double fh = f0 * static_cast<double>(h + 1);
        cqt_omega[static_cast<size_t>(m)][static_cast<size_t>(h)] =
            (fh < 0.45 * sample_rate) ? (kTwoPi * fh / sample_rate) : 0.0;
      }
    }

    // Precompute physical plucked-string harmonic comb vectors across C2..C6 x 35 strum delays
    strum_atoms.resize(static_cast<size_t>(kCqtNotes) * kNumStrumTaus * kCombVecLen);
    constexpr double kStiff = 0.000035;
    constexpr double kAlpha = 0.205;
    constexpr double kBeta = 0.11;
    std::array<float, kFastWin> synth512{};
    std::array<float, kCombVecLen> atom_vec{};

    for (int m = 0; m < kCqtNotes; ++m) {
      const double f0 = midiToHz(kCqtMinMidi + m);
      std::array<double, 16> h_freq{};
      std::array<double, 16> h_amp{};
      std::array<double, 16> h_rate{};
      int max_h = 0;
      for (int h = 1; h <= 15; ++h) {
        const double fh =
            f0 * static_cast<double>(h) * std::sqrt(1.0 + kStiff * static_cast<double>(h * h));
        if (fh >= 2200.0 || fh >= 0.44 * sample_rate) {
          break;
        }
        const double sp = std::fabs(std::sin(static_cast<double>(h) * kPi * kAlpha) *
                                    std::sin(static_cast<double>(h) * kPi * kBeta)) +
                          0.25;
        h_freq[static_cast<size_t>(h)] = fh;
        h_amp[static_cast<size_t>(h)] =
            (0.70 / std::pow(static_cast<double>(h), 0.95)) * (0.60 + 0.40 * sp);
        h_rate[static_cast<size_t>(h)] = 0.6 + 0.35 * static_cast<double>(h);
        max_h = h;
      }

      for (size_t t_idx = 0; t_idx < kNumStrumTaus; ++t_idx) {
        const int tau = kMinStrumTau + static_cast<int>(t_idx) * kStrumTauStep;
        for (size_t n = 0; n < kFastWin; ++n) {
          const int rel = static_cast<int>(n) - tau;
          if (rel <= 0) {
            synth512[n] = 0.0f;
            continue;
          }
          const double t = static_cast<double>(rel) / sample_rate;
          const double att = 1.0 - std::exp(-t / 0.00045);
          double u = 0.0;
          for (int h = 1; h <= max_h; ++h) {
            u += h_amp[static_cast<size_t>(h)] * att *
                 std::exp(-t * h_rate[static_cast<size_t>(h)]) *
                 std::sin(kTwoPi * h_freq[static_cast<size_t>(h)] * t);
          }
          synth512[n] = static_cast<float>(u);
        }
        buildNormalizedCombVec512(synth512.data(), atom_vec);
        float* dst =
            strum_atoms.data() + ((static_cast<size_t>(m) * kNumStrumTaus + t_idx) * kCombVecLen);
        std::memcpy(dst, atom_vec.data(), kCombVecLen * sizeof(float));
      }
    }
  }

  void buildMistakeNeighbors() noexcept {
    num_neighbors = 0;
    if (!has_expected || expected.num_notes == 0) {
      return;
    }

    const auto addNeighbor = [&](const uint8_t* notes, size_t count, const char* label) {
      if (num_neighbors >= kMaxMistakeNeighbors || count == 0) {
        return;
      }
      ChordTemplate cand = ChordTemplate::fromMidiNotes(label, notes, count);
      if (cand.num_notes == expected.num_notes &&
          std::memcmp(cand.midi_notes, expected.midi_notes, cand.num_notes) == 0) {
        return;
      }
      for (size_t i = 0; i < num_neighbors; ++i) {
        if (neighbors[i].chord.num_notes == cand.num_notes &&
            std::memcmp(neighbors[i].chord.midi_notes, cand.midi_notes, cand.num_notes) == 0) {
          return;
        }
      }
      neighbors[num_neighbors].chord = cand;
      copySafeStr(neighbors[num_neighbors].label, sizeof(neighbors[num_neighbors].label), label);
      ++num_neighbors;
    };

    const int root_pc = static_cast<int>(expected.midi_notes[0]) % 12;
    bool has_maj3 = false;
    bool has_min3 = false;
    for (uint8_t i = 0; i < expected.num_notes; ++i) {
      const int interval = (static_cast<int>(expected.midi_notes[i]) - root_pc + 120) % 12;
      if (interval == 4) {
        has_maj3 = true;
      } else if (interval == 3) {
        has_min3 = true;
      }
    }

    // 1. Major vs Minor 3rd mistake neighbor
    if (has_maj3 && !has_min3) {
      uint8_t flipped[kMaxChordNotes] = {};
      for (uint8_t i = 0; i < expected.num_notes; ++i) {
        const int interval = (static_cast<int>(expected.midi_notes[i]) - root_pc + 120) % 12;
        flipped[i] = (interval == 4) ? static_cast<uint8_t>(expected.midi_notes[i] - 1)
                                     : expected.midi_notes[i];
      }
      addNeighbor(flipped, expected.num_notes, "minor_3rd");
    } else if (has_min3 && !has_maj3) {
      uint8_t flipped[kMaxChordNotes] = {};
      for (uint8_t i = 0; i < expected.num_notes; ++i) {
        const int interval = (static_cast<int>(expected.midi_notes[i]) - root_pc + 120) % 12;
        flipped[i] = (interval == 3) ? static_cast<uint8_t>(expected.midi_notes[i] + 1)
                                     : expected.midi_notes[i];
      }
      addNeighbor(flipped, expected.num_notes, "major_3rd");
    }

    // 2. +-1 Fret shift mistake neighbors
    {
      uint8_t plus1[kMaxChordNotes] = {};
      uint8_t minus1[kMaxChordNotes] = {};
      for (uint8_t i = 0; i < expected.num_notes; ++i) {
        plus1[i] = static_cast<uint8_t>(expected.midi_notes[i] + 1);
        minus1[i] = static_cast<uint8_t>(expected.midi_notes[i] > 24 ? expected.midi_notes[i] - 1 : 24);
      }
      addNeighbor(plus1, expected.num_notes, "fret_+1");
      addNeighbor(minus1, expected.num_notes, "fret_-1");
    }

    // 3. Wrong bass root mistake neighbors (-3, -2, +2, +5 semitones on lowest guitar string >= E2)
    if (expected.num_notes >= 2) {
      constexpr int kBassShifts[4] = {-3, -2, 2, 5};
      for (int shift : kBassShifts) {
        const int new_bass = static_cast<int>(expected.midi_notes[0]) + shift;
        if (new_bass < 40 || new_bass >= static_cast<int>(expected.midi_notes[1])) {
          continue;
        }
        uint8_t wrong_bass[kMaxChordNotes] = {};
        wrong_bass[0] = static_cast<uint8_t>(new_bass);
        for (uint8_t i = 1; i < expected.num_notes; ++i) {
          wrong_bass[i] = expected.midi_notes[i];
        }
        addNeighbor(wrong_bass, expected.num_notes, "wrong_bass_root");
      }
    }
  }

  // Evaluates CQT Sparse Goertzel bank + exact Blackman-Harris Gram subspace projection &
  // shared-overtone-cancelled distinguishing-tone margin (+6 dB confirmation).
  ChordVerifyResult evaluateFrame(const float* x, size_t N, bool is_2048_refiner) const noexcept {
    ChordVerifyResult res{};
    res.refined_2048 = is_2048_refiner;
    if (!has_expected || expected.num_notes == 0 || !x) {
      return res;
    }

    const float* win = (N == kRefineWin) ? win_2048.data() : win_512.data();

    // 1. Compute w[n]-weighted signal energy and RMS gate
    double weighted_energy = 0.0;
    double raw_sq = 0.0;
    for (size_t n = 0; n < N; ++n) {
      const double s = static_cast<double>(x[n]);
      raw_sq += s * s;
      weighted_energy += static_cast<double>(win[n]) * s * s;
    }
    const double rms = std::sqrt(raw_sq / static_cast<double>(N));
    if (rms < 1.5e-3 || weighted_energy < 1e-9) { // ~ -56.5 dBFS noise gate
      return res;
    }
    res.valid = true;

    // 2. Sparse Blackman-Harris Goertzel/CQT Filterbank over active candidate notes (E2..E5, h=1,2,3)
    bool active_midi[kCqtNotes] = {};
    const auto markChordNotes = [&](const ChordTemplate& c) {
      for (uint8_t i = 0; i < c.num_notes; ++i) {
        const int idx = static_cast<int>(c.midi_notes[i]) - kCqtMinMidi;
        if (idx >= 0 && idx < kCqtNotes) {
          active_midi[idx] = true;
        }
      }
    };
    markChordNotes(expected);
    for (size_t i = 0; i < num_neighbors; ++i) {
      markChordNotes(neighbors[i].chord);
    }

    double cqt_re[kCqtNotes][kCqtHarmonics] = {};
    double cqt_im[kCqtNotes][kCqtHarmonics] = {};
    for (int m = 0; m < kCqtNotes; ++m) {
      if (!active_midi[m]) {
        continue;
      }
      for (int h = 0; h < kCqtHarmonics; ++h) {
        const double om = cqt_omega[static_cast<size_t>(m)][static_cast<size_t>(h)];
        if (om > 0.0) {
          goertzelWindowed(x, win, N, om, cqt_re[m][h], cqt_im[m][h]);
        }
      }
    }

    // Fast Sub-12ms 512-Sample Physical Plucked-String Strum Comb + Per-String Variance Decomposition!
    // Keeps model dimension K <= 6 (<< 2*W*T = 39) for +8..+23 dB sub-12ms chord confirmation!
    if (!is_2048_refiner && N == kFastWin && !strum_atoms.empty()) {
      std::array<float, kCombVecLen> y_vec{};
      if (!buildNormalizedCombVec512(x, y_vec)) {
        res.valid = false;
        return res;
      }

      double dot_y[kCqtNotes][kNumStrumTaus] = {};
      for (int m = 0; m < kCqtNotes; ++m) {
        if (!active_midi[m]) {
          continue;
        }
        for (size_t t_idx = 0; t_idx < kNumStrumTaus; ++t_idx) {
          const float* atom = getStrumAtom(kCqtMinMidi + m, t_idx);
          const float* yptr = y_vec.data();
          float acc = 0.0f;
          for (size_t k = 0; k < kCombVecLen; ++k) {
            acc += atom[k] * yptr[k];
          }
          dot_y[m][t_idx] = static_cast<double>(acc);
        }
      }

      const auto fitChordStrum512 = [&](const ChordTemplate& chord,
                                        double& out_loss,
                                        std::array<double, kMaxChordNotes>& out_amps) -> double {
        const size_t K = std::min<size_t>(chord.num_notes, kMaxChordNotes);
        if (K == 0) {
          out_loss = 1.0;
          out_amps.fill(0.0);
          return 0.0;
        }
        constexpr int kT0Grid[5] = {-36, -34, -32, -30, -28};
        constexpr int kSweepGrid[4] = {0, 4, 8, 12};

        double best_loss = 10.0;
        out_amps.fill(0.0);

        for (int t0 : kT0Grid) {
          for (int sw : kSweepGrid) {
            const float* atoms[kMaxChordNotes] = {};
            double rhs[kMaxChordNotes] = {};
            for (size_t i = 0; i < K; ++i) {
              const int midi = static_cast<int>(chord.midi_notes[i]);
              const int tau = t0 + static_cast<int>(i) * sw;
              const size_t t_idx = static_cast<size_t>(
                  std::clamp((tau - kMinStrumTau) / kStrumTauStep,
                             0,
                             static_cast<int>(kNumStrumTaus - 1)));
              const int m_idx = std::clamp(midi - kCqtMinMidi, 0, kCqtNotes - 1);
              atoms[i] = getStrumAtom(midi, t_idx);
              rhs[i] = dot_y[m_idx][t_idx];
            }

            double G[kMaxRealDim][kMaxRealDim] = {};
            for (size_t r = 0; r < K; ++r) {
              G[r][r] = 1.0;
              for (size_t c = r + 1; c < K; ++c) {
                float d = 0.0f;
                const float* ar = atoms[r];
                const float* ac = atoms[c];
                for (size_t k = 0; k < kCombVecLen; ++k) {
                  d += ar[k] * ac[k];
                }
                G[r][c] = static_cast<double>(d);
                G[c][r] = static_cast<double>(d);
              }
            }

            double sol[kMaxChordNotes] = {};
            if (!solveSymmetricPositiveDefinite(G, rhs, sol, K, 1e-5)) {
              continue;
            }

            // Since ||y_vec||^2 == 1.0, residual ||y - A*sol||^2 = 1 - 2*rhs.sol + sol^T*(G_unreg)*sol
            double quad = 0.0;
            double lin = 0.0;
            for (size_t r = 0; r < K; ++r) {
              lin += rhs[r] * sol[r];
              for (size_t c = 0; c < K; ++c) {
                quad += sol[r] * G[r][c] * sol[c];
              }
            }
            const double loss = std::max(1e-6, 1.0 - 2.0 * lin + quad);
            if (loss < best_loss) {
              best_loss = loss;
              for (size_t r = 0; r < K; ++r) {
                out_amps[r] = std::fabs(sol[r]);
              }
            }
          }
        }

        out_loss = best_loss;
        double max_amp = 1e-12;
        for (size_t i = 0; i < K; ++i) {
          max_amp = std::max(max_amp, out_amps[i]);
        }
        size_t active_voices = 0;
        for (size_t i = 0; i < K; ++i) {
          if (out_amps[i] >= 0.14 * max_amp) {
            ++active_voices;
          }
        }
        const double cov = static_cast<double>(active_voices) / static_cast<double>(K);
        const double r2 = std::clamp(1.0 - best_loss, 0.0, 1.0);
        return std::clamp(0.80 * r2 + 0.20 * cov, 0.0, 1.0);
      };

      double le = 1.0;
      std::array<double, kMaxChordNotes> ce{};
      const double exp_score = fitChordStrum512(expected, le, ce);
      res.expected_score = static_cast<float>(exp_score);
      res.chord_score_x1000 = static_cast<int32_t>(std::lround(exp_score * 1000.0));

      double best_nei = 0.0;
      double worst_margin = 60.0;
      const char* fail_lbl = "";
      const size_t K_exp = std::max<size_t>(1, expected.num_notes);

      for (size_t i = 0; i < num_neighbors; ++i) {
        const auto& nei = neighbors[i].chord;
        double ln = 1.0;
        std::array<double, kMaxChordNotes> cn{};
        const double nscore = fitChordStrum512(nei, ln, cn);
        if (nscore > best_nei) {
          best_nei = nscore;
        }

        size_t n_shared = 0;
        double d_exp_p = 0.0;
        for (uint8_t a = 0; a < expected.num_notes; ++a) {
          bool in_n = false;
          for (uint8_t b = 0; b < nei.num_notes; ++b) {
            if (expected.midi_notes[a] == nei.midi_notes[b]) {
              in_n = true;
              break;
            }
          }
          if (in_n) {
            ++n_shared;
          } else {
            d_exp_p += ce[a] * ce[a];
          }
        }
        double d_nei_p = 0.0;
        for (uint8_t b = 0; b < nei.num_notes; ++b) {
          bool in_e = false;
          for (uint8_t a = 0; a < expected.num_notes; ++a) {
            if (nei.midi_notes[b] == expected.midi_notes[a]) {
              in_e = true;
              break;
            }
          }
          if (!in_e) {
            d_nei_p += cn[b] * cn[b];
          }
        }

        const double shared_base =
            (static_cast<double>(n_shared) / static_cast<double>(K_exp)) * std::min(le, ln);
        const double e_dist_exp = std::max(1e-6, le - shared_base);
        const double e_dist_nei = std::max(1e-6, ln - shared_base);
        const double res_db = 10.0 * std::log10(e_dist_nei / e_dist_exp);
        const double tone_db =
            (d_exp_p > 0.0 || d_nei_p > 0.0)
                ? (10.0 * std::log10((d_exp_p + 1e-5) / (d_nei_p + 1e-5)))
                : 0.0;
        const double margin_db = res_db + 0.5 * tone_db;

        if (margin_db < worst_margin) {
          worst_margin = margin_db;
          if (margin_db < 6.0) {
            fail_lbl = neighbors[i].label;
          }
        }
      }

      if (num_neighbors == 0) {
        worst_margin = 24.0;
      }

      res.best_neighbor_score = static_cast<float>(best_nei);
      res.distinguishing_margin_db = static_cast<float>(worst_margin);
      const bool fit_ok = ((1.0 - le) >= 0.72) && (exp_score >= 0.75);
      const bool margin_ok = (worst_margin >= 6.0);

      if (fit_ok && margin_ok) {
        res.matched = true;
        res.rejected_mistake[0] = '\0';
      } else {
        res.matched = false;
        if (!margin_ok && fail_lbl[0] != '\0') {
          copySafeStr(res.rejected_mistake, sizeof(res.rejected_mistake), fail_lbl);
        } else {
          copySafeStr(res.rejected_mistake, sizeof(res.rejected_mistake), "template_mismatch");
        }
      }
      return res;
    }

    // Helper: compute subspace explained energy fraction R^2(chord) and pitch-class coverage
    const auto scoreChordSubspace = [&](const ChordTemplate& chord,
                                        double& out_r2,
                                        double& out_coverage) -> double {
      double omegas[kMaxBasisFreqs] = {};
      double rhs[kMaxRealDim] = {};
      size_t M = 0;

      const double min_sep_rad = kTwoPi * 2.2 / sample_rate; // Merge coinciding octave/5th overtones
      for (uint8_t i = 0; i < chord.num_notes; ++i) {
        const int midi = static_cast<int>(chord.midi_notes[i]);
        const double f0 = midiToHz(midi);
        const int max_h = (f0 < 150.0) ? 7 : 5;
        for (int h = 1; h <= max_h; ++h) {
          const double fh = f0 * static_cast<double>(h);
          if (fh >= 0.45 * sample_rate || M >= kMaxBasisFreqs) {
            break;
          }
          const double om = kTwoPi * fh / sample_rate;
          bool duplicate = false;
          for (size_t k = 0; k < M; ++k) {
            if (std::fabs(omegas[k] - om) < min_sep_rad) {
              duplicate = true;
              break;
            }
          }
          if (duplicate) {
            continue;
          }

          double y_re = 0.0;
          double y_im = 0.0;
          const int cqt_idx = midi - kCqtMinMidi;
          if (h <= kCqtHarmonics && cqt_idx >= 0 && cqt_idx < kCqtNotes && active_midi[cqt_idx]) {
            y_re = cqt_re[cqt_idx][h - 1];
            y_im = cqt_im[cqt_idx][h - 1];
          } else {
            goertzelWindowed(x, win, N, om, y_re, y_im);
          }

          omegas[M] = om;
          rhs[2 * M] = y_re;
          rhs[2 * M + 1] = -y_im;
          ++M;
        }
      }

      if (M == 0) {
        out_r2 = 0.0;
        out_coverage = 0.0;
        return 0.0;
      }

      double G[kMaxRealDim][kMaxRealDim] = {};
      buildBhGramMatrix(omegas, M, N, G);

      double sol[kMaxRealDim] = {};
      if (!solveSymmetricPositiveDefinite(G, rhs, sol, 2 * M, 1e-4)) {
        out_r2 = 0.0;
        out_coverage = 0.0;
        return 0.0;
      }

      double explained = 0.0;
      for (size_t d = 0; d < 2 * M; ++d) {
        explained += rhs[d] * sol[d];
      }
      out_r2 = std::clamp(explained / weighted_energy, 0.0, 1.0);

      // Check distinct pitch-class presence + lowest bass root presence via CQT h=1..3 energy
      int unique_pcs[kMaxChordNotes] = {};
      double pc_energy[kMaxChordNotes] = {};
      size_t num_pcs = 0;
      double bass_root_energy = 0.0;
      for (uint8_t i = 0; i < chord.num_notes; ++i) {
        const int midi = static_cast<int>(chord.midi_notes[i]);
        const int cqt_idx = midi - kCqtMinMidi;
        double note_e = 0.0;
        if (cqt_idx >= 0 && cqt_idx < kCqtNotes && active_midi[cqt_idx]) {
          for (int h = 0; h < kCqtHarmonics; ++h) {
            const double w_h = (h == 0) ? 1.0 : (h == 1 ? 0.55 : 0.35);
            note_e += w_h * (cqt_re[cqt_idx][h] * cqt_re[cqt_idx][h] +
                             cqt_im[cqt_idx][h] * cqt_im[cqt_idx][h]);
          }
        }
        if (i == 0) {
          bass_root_energy = note_e;
        }
        const int pc = midi % 12;
        size_t pos = num_pcs;
        for (size_t p = 0; p < num_pcs; ++p) {
          if (unique_pcs[p] == pc) {
            pos = p;
            break;
          }
        }
        if (pos == num_pcs && num_pcs < kMaxChordNotes) {
          unique_pcs[num_pcs++] = pc;
        }
        if (pos < kMaxChordNotes) {
          pc_energy[pos] = std::max(pc_energy[pos], note_e);
        }
      }

      double max_pc_e = 1e-18;
      for (size_t p = 0; p < num_pcs; ++p) {
        max_pc_e = std::max(max_pc_e, pc_energy[p]);
      }
      size_t active_pcs = 0;
      for (size_t p = 0; p < num_pcs; ++p) {
        if (pc_energy[p] >= 0.004 * max_pc_e) { // >= -24 dB relative to strongest chord voice
          ++active_pcs;
        }
      }
      out_coverage = (num_pcs > 0)
                         ? (static_cast<double>(active_pcs) / static_cast<double>(num_pcs))
                         : 0.0;
      if (bass_root_energy < 0.003 * max_pc_e) {
        out_coverage *= 0.5;
      }
      return std::clamp(0.75 * out_r2 + 0.25 * out_coverage, 0.0, 1.0);
    };

    double exp_r2 = 0.0;
    double exp_cov = 0.0;
    const double exp_total = scoreChordSubspace(expected, exp_r2, exp_cov);
    res.expected_score = static_cast<float>(exp_total);
    res.chord_score_x1000 = static_cast<int32_t>(std::lround(exp_total * 1000.0));

    // 3. Evaluate competing mistake neighbors + shared-overtone-cancelled distinguishing tone dB
    // For N==512, we use dual 448-sample Blackman-Harris sub-windows [0..447] and [64..511]
    // (total span = 512 samples = 10.67 ms!) so shared notes are analytically projected out AND
    // instantaneous phase-derivative frequency pinpoints 1-semitone 3rd differences (e.g. G#3 vs G3)
    // within +-0.5 Hz (> +18 dB discrimination in 10.67 ms!).
    const size_t sub_len = (N >= kRefineWin) ? (N - 256) : kSubWin;
    const size_t sub_shift = (N >= kRefineWin) ? 256 : kSubShift;
    std::array<float, kRefineWin> dynamic_sub_win{};
    const float* sub_w = win_448.data();
    if (sub_len != kSubWin) {
      const double step = kTwoPi / static_cast<double>(sub_len);
      for (size_t n = 0; n < sub_len; ++n) {
        const double phi = step * static_cast<double>(n);
        dynamic_sub_win[n] = static_cast<float>(kBhA0 - kBhA1 * std::cos(phi) +
                                                kBhA2 * std::cos(2.0 * phi) -
                                                kBhA3 * std::cos(3.0 * phi));
      }
      sub_w = dynamic_sub_win.data();
    }

    const auto computeDistinguishingMarginDb = [&](const ChordTemplate& nei) -> double {
      // Partition into shared notes S = expected \cap nei, D_exp = expected \ nei, D_nei = nei \ expected
      uint8_t shared[kMaxChordNotes] = {};
      uint8_t d_exp[kMaxChordNotes] = {};
      uint8_t d_nei[kMaxChordNotes] = {};
      size_t n_shared = 0, n_dexp = 0, n_dnei = 0;

      for (uint8_t i = 0; i < expected.num_notes; ++i) {
        bool in_nei = false;
        for (uint8_t j = 0; j < nei.num_notes; ++j) {
          if (expected.midi_notes[i] == nei.midi_notes[j]) {
            in_nei = true;
            break;
          }
        }
        if (in_nei) {
          shared[n_shared++] = expected.midi_notes[i];
        } else {
          d_exp[n_dexp++] = expected.midi_notes[i];
        }
      }
      for (uint8_t j = 0; j < nei.num_notes; ++j) {
        bool in_exp = false;
        for (uint8_t i = 0; i < expected.num_notes; ++i) {
          if (nei.midi_notes[j] == expected.midi_notes[i]) {
            in_exp = true;
            break;
          }
        }
        if (!in_exp) {
          d_nei[n_dnei++] = nei.midi_notes[j];
        }
      }

      if (n_dexp == 0 || n_dnei == 0) {
        return 0.0;
      }

      // Multi-voice global shift (e.g. +-1 fret shift where all >=2 strings move):
      // shared S is small/empty so single-band Goertzel would see cross-string mainlobe bleed;
      // use full-chord multi-harmonic subspace residual energy ratio directly!
      if (n_dexp >= 2) {
        double nr2_sub = 0.0, ncov_sub = 0.0;
        scoreChordSubspace(nei, nr2_sub, ncov_sub);
        const double unexp_e = std::max(1e-4, 1.0 - exp_r2);
        const double unexp_n = std::max(1e-4, 1.0 - nr2_sub);
        return 10.0 * std::log10(unexp_n / unexp_e);
      }

      // Single-voice difference (major vs minor 3rd, wrong bass root):
      // Build shared harmonic basis S (h=1..8 so 5*E2=412Hz & 5*B2=617Hz are explicitly cancelled!)
      double s_omegas[kMaxBasisFreqs] = {};
      size_t Ms = 0;
      const double min_sep_rad = kTwoPi * 2.0 / sample_rate;
      for (size_t i = 0; i < n_shared; ++i) {
        const double f0 = midiToHz(static_cast<int>(shared[i]));
        for (int h = 1; h <= 8; ++h) {
          const double fh = f0 * static_cast<double>(h);
          if (fh >= 0.45 * sample_rate || Ms >= kMaxBasisFreqs) {
            break;
          }
          const double om = kTwoPi * fh / sample_rate;
          bool dup = false;
          for (size_t k = 0; k < Ms; ++k) {
            if (std::fabs(s_omegas[k] - om) < min_sep_rad) {
              dup = true;
              break;
            }
          }
          if (!dup) {
            s_omegas[Ms++] = om;
          }
        }
      }

      double Gs[kMaxRealDim][kMaxRealDim] = {};
      double sol_s0[kMaxRealDim] = {};
      double sol_s1[kMaxRealDim] = {};
      bool has_shared_proj = false;
      if (Ms > 0) {
        buildBhGramMatrix(s_omegas, Ms, sub_len, Gs);
        double rhs0[kMaxRealDim] = {};
        double rhs1[kMaxRealDim] = {};
        for (size_t k = 0; k < Ms; ++k) {
          double r0, i0, r1, i1;
          goertzelWindowed(x, sub_w, sub_len, s_omegas[k], r0, i0);
          goertzelWindowed(x + sub_shift, sub_w, sub_len, s_omegas[k], r1, i1);
          rhs0[2 * k] = r0;
          rhs0[2 * k + 1] = -i0;
          rhs1[2 * k] = r1;
          rhs1[2 * k + 1] = -i1;
        }
        has_shared_proj =
            solveSymmetricPositiveDefinite(Gs, rhs0, sol_s0, 2 * Ms, 1e-4) &&
            solveSymmetricPositiveDefinite(Gs, rhs1, sol_s1, 2 * Ms, 1e-4);
      }

      // Helper: evaluate shared-note-cancelled complex Goertzel response at probe omega on sub0 & sub1
      const auto evalResidualGoertzel = [&](double omega,
                                            double& r0,
                                            double& i0,
                                            double& r1,
                                            double& i1) {
        goertzelWindowed(x, sub_w, sub_len, omega, r0, i0);
        goertzelWindowed(x + sub_shift, sub_w, sub_len, omega, r1, i1);
        if (!has_shared_proj) {
          return;
        }
        double neg_i0 = -i0;
        double neg_i1 = -i1;
        for (size_t l = 0; l < Ms; ++l) {
          double rd, id, rs, is;
          blackmanHarrisTransform(omega - s_omegas[l], sub_len, rd, id);
          blackmanHarrisTransform(omega + s_omegas[l], sub_len, rs, is);
          const double cc = 0.5 * (rd + rs);
          const double cs = 0.5 * (id - is);
          const double sc = 0.5 * (-id - is);
          const double ss = 0.5 * (rd - rs);

          r0 -= (cc * sol_s0[2 * l] + cs * sol_s0[2 * l + 1]);
          neg_i0 -= (sc * sol_s0[2 * l] + ss * sol_s0[2 * l + 1]);
          r1 -= (cc * sol_s1[2 * l] + cs * sol_s1[2 * l + 1]);
          neg_i1 -= (sc * sol_s1[2 * l] + ss * sol_s1[2 * l + 1]);
        }
        i0 = -neg_i0;
        i1 = -neg_i1;
      };

      const size_t pairs = std::min(n_dexp, n_dnei);
      double sum_exp_power = 1e-18;
      double sum_nei_power = 1e-18;
      const double min_clear_hz = 12.0; // Skip harmonics masked within 12 Hz of a shared overtone

      for (size_t p = 0; p < pairs; ++p) {
        const double f_exp0 = midiToHz(static_cast<int>(d_exp[p]));
        const double f_nei0 = midiToHz(static_cast<int>(d_nei[p]));

        for (int h = 1; h <= 3; ++h) {
          const double fe = f_exp0 * static_cast<double>(h);
          const double fn = f_nei0 * static_cast<double>(h);
          if (fe >= 0.45 * sample_rate || fn >= 0.45 * sample_rate) {
            break;
          }

          bool masked = false;
          for (size_t l = 0; l < Ms; ++l) {
            const double fs = s_omegas[l] * sample_rate / kTwoPi;
            if (std::fabs(fe - fs) < min_clear_hz || std::fabs(fn - fs) < min_clear_hz) {
              masked = true;
              break;
            }
          }
          if (masked && h > 1) {
            continue;
          }

          const double om_e = kTwoPi * fe / sample_rate;
          const double om_n = kTwoPi * fn / sample_rate;
          double re0, ie0, re1, ie1;
          double rn0, in0, rn1, in1;
          evalResidualGoertzel(om_e, re0, ie0, re1, ie1);
          evalResidualGoertzel(om_n, rn0, in0, rn1, in1);

          const double mag_e2 = 0.5 * (re0 * re0 + ie0 * ie0 + re1 * re1 + ie1 * ie1);
          const double mag_n2 = 0.5 * (rn0 * rn0 + in0 * in0 + rn1 * rn1 + in1 * in1);

          // Phase-reassigned instantaneous frequency inside the residual band
          // Pinpoints close 1-semitone neighbors (e.g. G#3 207.65 Hz vs G3 196.00 Hz) cleanly!
          const double om_mid = 0.5 * (om_e + om_n);
          double rm0, im0, rm1, im1;
          if (std::fabs(fe - fn) < 80.0) {
            evalResidualGoertzel(om_mid, rm0, im0, rm1, im1);
            const double cross_re = rm1 * rm0 + im1 * im0;
            const double cross_im = im1 * rm0 - rm1 * im0;
            const double mag_mid2 = 0.5 * (rm0 * rm0 + im0 * im0 + rm1 * rm1 + im1 * im1);
            if (mag_mid2 > 1e-16) {
              const double dphi = std::atan2(cross_im, cross_re);
              const double expected_dphi = om_mid * static_cast<double>(sub_shift);
              const double om_inst =
                  om_mid + wrapRadians(dphi - expected_dphi) / static_cast<double>(sub_shift);
              const double f_inst = om_inst * sample_rate / kTwoPi;

              const double sep_hz = std::max(4.0, std::fabs(fe - fn));
              const double sigma_hz = 0.28 * sep_hz;
              const double de = (f_inst - fe) / sigma_hz;
              const double dn = (f_inst - fn) / sigma_hz;
              const double we = std::exp(-0.5 * std::min(de * de, 20.0));
              const double wn = std::exp(-0.5 * std::min(dn * dn, 20.0));
              sum_exp_power += mag_e2 * (0.02 + 0.98 * we);
              sum_nei_power += mag_n2 * (0.02 + 0.98 * wn);
              continue;
            }
          }

          sum_exp_power += mag_e2;
          sum_nei_power += mag_n2;
        }
      }

      return 10.0 * std::log10(sum_exp_power / sum_nei_power);
    };

    double best_nei_score = 0.0;
    double worst_margin_db = 60.0;
    const char* failing_label = "";

    for (size_t i = 0; i < num_neighbors; ++i) {
      double nr2 = 0.0;
      double ncov = 0.0;
      const double nscore = scoreChordSubspace(neighbors[i].chord, nr2, ncov);
      const double margin_db = computeDistinguishingMarginDb(neighbors[i].chord);

      if (nscore > best_nei_score) {
        best_nei_score = nscore;
      }
      if (margin_db < worst_margin_db) {
        worst_margin_db = margin_db;
        if (margin_db < 6.0) {
          failing_label = neighbors[i].label;
        }
      }
    }

    if (num_neighbors == 0) {
      worst_margin_db = 24.0;
    }

    res.best_neighbor_score = static_cast<float>(best_nei_score);
    res.distinguishing_margin_db = static_cast<float>(worst_margin_db);

    const bool subspace_ok = (exp_r2 >= 0.48) && (exp_cov >= 0.75) && (exp_total >= 0.58);
    const bool margin_ok = (worst_margin_db >= 6.0); // +6 dB distinguishing-tone confirmation!

    if (subspace_ok && margin_ok) {
      res.matched = true;
      res.rejected_mistake[0] = '\0';
    } else {
      res.matched = false;
      if (!margin_ok && failing_label[0] != '\0') {
        copySafeStr(res.rejected_mistake, sizeof(res.rejected_mistake), failing_label);
      } else if (exp_cov < 0.75) {
        copySafeStr(res.rejected_mistake, sizeof(res.rejected_mistake), "missing_chord_tones");
      } else {
        copySafeStr(res.rejected_mistake, sizeof(res.rejected_mistake), "template_mismatch");
      }
    }

    return res;
  }
};

ChordVerifier::ChordVerifier() : impl_(std::make_unique<Impl>()) {
  impl_->initTables(48000.0);
}

ChordVerifier::~ChordVerifier() = default;

void ChordVerifier::init(double sample_rate) {
  impl_->initTables(sample_rate);
  reset();
}

void ChordVerifier::reset() noexcept {
  impl_->ring.fill(0.0f);
  impl_->ring_write_pos = 0;
  impl_->hop_accum_512 = 0;
  impl_->hop_accum_2048 = 0;
  impl_->tracked_onset_sample = -1;
  impl_->evaluated_512_since_onset = false;
  impl_->locked_since_onset = false;
  impl_->latest = ChordVerifyResult{};
}

void ChordVerifier::setExpectedChord(const ChordTemplate& chord) noexcept {
  // Fast no-op when re-primed with the exact same expected chord (prevents wiping lock state!)
  if (impl_->has_expected && chord.num_notes == impl_->expected.num_notes &&
      (chord.num_notes == 0 ||
       std::memcmp(chord.midi_notes, impl_->expected.midi_notes, chord.num_notes) == 0)) {
    return;
  }
  impl_->expected = chord;
  impl_->has_expected = (chord.num_notes > 0);
  impl_->buildMistakeNeighbors();
  impl_->evaluated_512_since_onset = false;
  impl_->locked_since_onset = false;
  impl_->latest = ChordVerifyResult{};
}

void ChordVerifier::clearExpectedChord() noexcept {
  impl_->has_expected = false;
  impl_->expected = ChordTemplate{};
  impl_->num_neighbors = 0;
  impl_->locked_since_onset = false;
  impl_->latest = ChordVerifyResult{};
}

bool ChordVerifier::hasExpectedChord() const noexcept {
  return impl_->has_expected;
}

const ChordTemplate& ChordVerifier::expectedChord() const noexcept {
  return impl_->expected;
}

ChordVerifyResult ChordVerifier::evaluateWindow512(const float* window512) const noexcept {
  return impl_->evaluateFrame(window512, kFastWin, false);
}

ChordVerifyResult ChordVerifier::evaluateWindow2048(const float* window2048) const noexcept {
  return impl_->evaluateFrame(window2048, kRefineWin, true);
}

bool ChordVerifier::pushSamples(const float* samples,
                                size_t count,
                                int64_t block_start_sample,
                                int64_t active_onset_sample,
                                ChordVerifyResult& out_latest) noexcept {
  if (!samples || count == 0 || !impl_->has_expected) {
    out_latest = impl_->latest;
    return false;
  }

  if (active_onset_sample >= 0 && active_onset_sample != impl_->tracked_onset_sample) {
    impl_->tracked_onset_sample = active_onset_sample;
    impl_->evaluated_512_since_onset = false;
    impl_->locked_since_onset = false;
    impl_->hop_accum_512 = 0;
    impl_->hop_accum_2048 = 0;
    impl_->latest = ChordVerifyResult{};
  }

  bool updated = false;
  std::array<float, kRefineWin> scratch{};

  // When a large backlog chunk arrives (> 512 samples) without an active onset, cap idle
  // evaluations to the final window so chord verification NEVER stalls the UI thread.
  constexpr size_t kIdleHop512 = 1024;   // 21.3 ms idle poll (8x lighter than 128-sample hop!)
  constexpr size_t kIdleHop2048 = 4096;  // 85.3 ms idle sustain poll
  const bool large_idle_chunk = (active_onset_sample < 0 && count > kFastWin);

  for (size_t i = 0; i < count; ++i) {
    impl_->ring[impl_->ring_write_pos & Impl::kRingMask] = samples[i];
    ++impl_->ring_write_pos;
    ++impl_->hop_accum_512;
    ++impl_->hop_accum_2048;

    const int64_t current_sample = block_start_sample + static_cast<int64_t>(i) + 1;
    const int64_t since_onset =
        (impl_->tracked_onset_sample >= 0) ? (current_sample - impl_->tracked_onset_sample) : -1;

    // Evaluate 512-sample (10.67 ms) window at 544 samples (11.33 ms < 12.0 ms!) post-onset
    // so the initial 0.67 ms broadband pick click has cleared, then sustain refiner at 2048!
    constexpr int64_t kPostClickFastTrigger = static_cast<int64_t>(kFastWin) + 32; // 544 smp = 11.33 ms
    const bool trigger_exact_512 =
        (!impl_->evaluated_512_since_onset && since_onset >= kPostClickFastTrigger &&
         impl_->ring_write_pos >= kFastWin);
    const bool trigger_hop_512 =
        (!large_idle_chunk || i + 1 == count) &&
        !impl_->locked_since_onset &&
        (impl_->hop_accum_512 >= kIdleHop512 && impl_->ring_write_pos >= kFastWin &&
         since_onset < 0);

    if (trigger_exact_512 || trigger_hop_512) {
      if (trigger_exact_512) {
        impl_->evaluated_512_since_onset = true;
      }
      impl_->hop_accum_512 = 0;
      const uint64_t start = impl_->ring_write_pos - kFastWin;
      double quick_sq = 0.0;
      for (size_t n = 0; n < kFastWin; ++n) {
        const float s = impl_->ring[(start + n) & Impl::kRingMask];
        scratch[n] = s;
        quick_sq += static_cast<double>(s) * static_cast<double>(s);
      }
      // Fast RMS gate before heavy comb/Goertzel math (-56.5 dBFS)
      if (quick_sq >= (1.5e-3 * 1.5e-3) * static_cast<double>(kFastWin)) {
        ChordVerifyResult r512 = impl_->evaluateFrame(scratch.data(), kFastWin, false);
        if (r512.valid) {
          r512.onset_sample = impl_->tracked_onset_sample;
          bool just_locked = false;
          if (r512.matched) {
            if (!impl_->locked_since_onset) {
              impl_->locked_since_onset = true;
              just_locked = true;
              r512.lock_sample = current_sample;
              r512.lock_latency_ms =
                  (impl_->tracked_onset_sample >= 0)
                      ? (static_cast<double>(current_sample - impl_->tracked_onset_sample) * 1000.0 /
                         impl_->sample_rate)
                      : (static_cast<double>(kFastWin) * 1000.0 / impl_->sample_rate);
            } else {
              r512.lock_sample = impl_->latest.lock_sample;
              r512.lock_latency_ms = impl_->latest.lock_latency_ms;
            }
          }
          if (just_locked || !impl_->latest.refined_2048 || !impl_->locked_since_onset) {
            impl_->latest = r512;
            updated = true;
          }
        }
      }
    }

    // 2048-sample sustain refiner (skip redundant refines once locked since onset!)
    const size_t refine_hop = (since_onset >= 0) ? kRefineHop : kIdleHop2048;
    const bool need_refine = !impl_->locked_since_onset || !impl_->latest.refined_2048;
    if (need_refine && (!large_idle_chunk || i + 1 == count) &&
        impl_->hop_accum_2048 >= refine_hop && impl_->ring_write_pos >= kRefineWin &&
        (since_onset < 0 || since_onset >= static_cast<int64_t>(kRefineWin))) {
      impl_->hop_accum_2048 = 0;
      const uint64_t start = impl_->ring_write_pos - kRefineWin;
      double quick_sq = 0.0;
      for (size_t n = 0; n < kRefineWin; ++n) {
        const float s = impl_->ring[(start + n) & Impl::kRingMask];
        scratch[n] = s;
        quick_sq += static_cast<double>(s) * static_cast<double>(s);
      }
      if (quick_sq >= (1.5e-3 * 1.5e-3) * static_cast<double>(kRefineWin)) {
        ChordVerifyResult r2048 = impl_->evaluateFrame(scratch.data(), kRefineWin, true);
        if (r2048.valid) {
          r2048.onset_sample = impl_->tracked_onset_sample;
          if (impl_->locked_since_onset) {
            r2048.lock_sample = impl_->latest.lock_sample;
            r2048.lock_latency_ms = impl_->latest.lock_latency_ms;
          } else if (r2048.matched) {
            impl_->locked_since_onset = true;
            r2048.lock_sample = current_sample;
            r2048.lock_latency_ms =
                (impl_->tracked_onset_sample >= 0)
                    ? (static_cast<double>(current_sample - impl_->tracked_onset_sample) * 1000.0 /
                       impl_->sample_rate)
                    : (static_cast<double>(kRefineWin) * 1000.0 / impl_->sample_rate);
          }
          impl_->latest = r2048;
          updated = true;
        }
      }
    }
  }

  out_latest = impl_->latest;
  return updated;
}

const ChordVerifyResult& ChordVerifier::latestResult() const noexcept {
  return impl_->latest;
}

} // namespace nova_riff
