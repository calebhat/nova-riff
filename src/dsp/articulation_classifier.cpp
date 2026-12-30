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

#include "articulation_classifier.h"

#include <algorithm>
#include <cmath>

namespace nova_riff {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

inline float onePoleCoeff(double cutoff_hz, double sr) noexcept {
  const double safe_sr = (sr > 1000.0) ? sr : 48000.0;
  return static_cast<float>(1.0 - std::exp(-kTwoPi * cutoff_hz / safe_sr));
}

inline float hzToMidi(float hz) noexcept {
  return 69.0f + 12.0f * std::log2(std::max(hz, 1.0f) / 440.0f);
}

inline int16_t midiToKey(float cont_midi) noexcept {
  return static_cast<int16_t>(std::clamp(static_cast<int>(std::llround(cont_midi)), 12, 108));
}

} // namespace

ArticulationClassifier::ArticulationClassifier() noexcept {
  init(48000.0, true);
}

void ArticulationClassifier::init(double sample_rate, bool is_bass) noexcept {
  sample_rate_ = (sample_rate >= 8000.0 && sample_rate <= 192000.0) ? sample_rate : 48000.0;
  is_bass_ = is_bass;
  updateCoeffs();
  reset();
}

void ArticulationClassifier::updateCoeffs() noexcept {
  // Band splitters tuned for electric bass (and work sensibly for guitar)
  a_lp170_ = onePoleCoeff(is_bass_ ? 170.0 : 210.0, sample_rate_);
  a_lp1400_ = onePoleCoeff(1400.0, sample_rate_);
  a_env_fast_ = onePoleCoeff(110.0, sample_rate_); // ~1.4 ms rise
  a_env_slow_ = onePoleCoeff(4.5, sample_rate_);   // ~35 ms memory

  // 20-50 ms micro-window geometry: 0..14 ms early, 16..32 ms late
  early_end_samples_ = static_cast<uint32_t>(sample_rate_ * 0.014);
  late_start_samples_ = static_cast<uint32_t>(sample_rate_ * 0.016);
  window_end_samples_ = static_cast<uint32_t>(sample_rate_ * 0.032);
  refrac_samples_ = static_cast<uint32_t>(sample_rate_ * 0.055);
  min_hold_samples_ = static_cast<uint32_t>(sample_rate_ * 0.035);
  pitch_hop_samples_ = std::max<uint32_t>(64u, static_cast<uint32_t>(sample_rate_ * 0.004));
}

void ArticulationClassifier::reset() noexcept {
  ring_.fill(0.0f);
  ring_write_ = 0;
  total_written_ = 0;
  sample_clock_ = 0;

  lp170_ = 0.0f;
  lp1400_ = 0.0f;
  env_fast_ = 0.0f;
  env_slow_ = 0.0f;
  prev_sample_ = 0.0f;
  prev_env_fast_ = 0.0f;

  awaiting_classify_ = false;
  onset_age_samples_ = 0;
  onset_block_offset_ = 0;
  samples_since_pitch_ = 0;

  onset_start_env_ = 0.0f;
  attack_peak_env_ = 0.0f;
  attack_peak_age_ = 0.0f;
  transient_flux_peak_ = 0.0f;

  early_sq_sum_ = 0.0;
  early_sub_sq_ = 0.0;
  early_mid_sq_ = 0.0;
  early_hi_sq_ = 0.0;
  early_peak_ = 0.0f;
  early_zc_ = 0;
  early_n_ = 0;

  late_sq_sum_ = 0.0;
  late_sub_sq_ = 0.0;
  late_mid_sq_ = 0.0;
  late_hi_sq_ = 0.0;
  late_zc_ = 0;
  late_n_ = 0;
  win_prev_s_ = 0.0f;

  note_active_ = false;
  note_on_emitted_ = false;
  active_key_ = -1;
  anchor_cont_midi_ = 40.0f;
  last_hz_ = 0.0f;
  last_cont_midi_ = 40.0f;
  last_pitch_conf_ = 0.0f;
  smoothed_midi_ = 40.0f;
  smoothed_midi_init_ = false;
  hold_samples_ = 0;
  samples_since_onset_ = refrac_samples_ * 2u;
  slide_cooldown_samples_ = 0;
  slide_active_ = false;

  pitch_hist_midi_.fill(0.0f);
  pitch_hist_conf_.fill(0.0f);
  pitch_hist_pos_.fill(0);
  pitch_hist_write_ = 0;
  pitch_hist_count_ = 0;

  latest_art_ = Articulation::None;
  latest_features_ = ArticulationFeatures{};
}

void ArticulationClassifier::setInstrumentBass(bool is_bass) noexcept {
  if (is_bass_ != is_bass) {
    is_bass_ = is_bass;
    updateCoeffs();
  }
}

void ArticulationClassifier::setSensitivity(float sens_0_to_1) noexcept {
  sensitivity_ = std::clamp(sens_0_to_1, 0.0f, 1.0f);
}

void ArticulationClassifier::setBendRange(float semitones) noexcept {
  bend_range_ = std::clamp(semitones, 1.0f, 48.0f);
}

// Fast 2x-decimated coarse-to-fine Normalized Autocorrelation (NSDF/MPM style).
// Zero heap allocs, < 35 us worst-case @ 48 kHz; covers 35 Hz bass .. 1400 Hz harmonics.
ArticulationClassifier::PitchResult ArticulationClassifier::estimatePitchLocked() const noexcept {
  PitchResult res{};
  const uint32_t avail_raw = std::min<uint32_t>(total_written_, 2800u);
  if (avail_raw < 1400u) {
    return res;
  }

  // Extract 2x-decimated history (24 kHz @ 48 kHz input).
  // Supports early 32 ms lock (avail_raw ~ 1536) AND full 58.3 ms sustain window (2800).
  const uint32_t n = avail_raw / 2u;
  constexpr uint32_t kMaxN = 1400u;
  const uint32_t corr_win = (n >= 1200u) ? 480u : std::max<uint32_t>(160u, n / 4u);
  std::array<float, kMaxN> d{};
  const uint32_t start = (ring_write_ - (n * 2u)) & kRingMask;
  float mean = 0.0f;
  for (uint32_t i = 0; i < n; ++i) {
    const float s0 = ring_[(start + i * 2u) & kRingMask];
    const float s1 = ring_[(start + i * 2u + 1u) & kRingMask];
    const float v = 0.5f * (s0 + s1);
    d[i] = v;
    mean += v;
  }
  mean *= (1.0f / static_cast<float>(n));
  float e_check = 0.0f;
  for (uint32_t i = 0; i < n; ++i) {
    d[i] -= mean;
    e_check += d[i] * d[i];
  }
  if (e_check < 1.0e-4f) {
    return res;
  }

  const double dsr = sample_rate_ * 0.5;
  const float min_hz = is_bass_ ? 34.0f : 72.0f;
  const float max_hz = is_bass_ ? 1200.0f : 1600.0f;
  const uint32_t min_lag = std::max<uint32_t>(10u, static_cast<uint32_t>(std::floor(dsr / max_hz)));
  const uint32_t max_lag =
      std::min<uint32_t>(n - corr_win - 2u, static_cast<uint32_t>(std::ceil(dsr / min_hz)));
  if (max_lag <= min_lag + 4u) {
    return res;
  }

  // Evaluate NSDF from the most recent corr_win samples backwards for low latency
  const uint32_t base = n - corr_win;
  auto nsdfAt = [&](uint32_t lag, uint32_t stride) noexcept -> float {
    float num = 0.0f;
    float denom = 0.0f;
    for (uint32_t i = 0; i < corr_win; i += stride) {
      const float x = d[base + i];
      const float y = d[base + i - lag];
      num += x * y;
      denom += x * x + y * y;
    }
    return (denom > 1.0e-7f) ? (2.0f * num / denom) : 0.0f;
  };

  std::array<float, kMaxN> nsdf{};
  const uint32_t fine_split = std::min<uint32_t>(max_lag, 96u);
  for (uint32_t lag = min_lag; lag <= fine_split; ++lag) {
    nsdf[lag] = nsdfAt(lag, 2u);
  }
  for (uint32_t lag = fine_split + 1u; lag <= max_lag; lag += 2u) {
    const float v = nsdfAt(lag, 4u);
    nsdf[lag] = v;
    if (lag + 1u <= max_lag) nsdf[lag + 1u] = v;
  }

  // MPM critical rule: skip the initial lag=0 positive lobe until the first zero-crossing!
  // Otherwise low bass fundamentals (period >> min_lag) falsely lock onto min_lag.
  uint32_t search_start = min_lag;
  while (search_start <= max_lag && nsdf[search_start] > 0.0f) {
    ++search_start;
  }
  while (search_start <= max_lag && nsdf[search_start] <= 0.0f) {
    ++search_start;
  }
  if (search_start >= max_lag) {
    return res;
  }

  // Find global max positive lobe height strictly AFTER the initial lag=0 lobe
  float global_max = 0.0f;
  for (uint32_t lag = search_start; lag <= max_lag; ++lag) {
    if (nsdf[lag] > global_max) global_max = nsdf[lag];
  }
  if (global_max < 0.35f) {
    return res;
  }

  // McLeod Pitch Method first-key-maximum rule (prevents octave-down locking on harmonics!)
  const float key_thresh = global_max * 0.88f;
  bool in_lobe = false;
  uint32_t chosen_lag = 0;
  float lobe_peak = 0.0f;
  uint32_t lobe_lag = search_start;

  for (uint32_t lag = search_start; lag <= max_lag; ++lag) {
    const float v = nsdf[lag];
    if (v <= 0.0f) {
      if (in_lobe && lobe_peak >= key_thresh) {
        chosen_lag = lobe_lag;
        break;
      }
      in_lobe = false;
      lobe_peak = 0.0f;
    } else {
      if (!in_lobe) {
        in_lobe = true;
        lobe_peak = v;
        lobe_lag = lag;
      } else if (v > lobe_peak) {
        lobe_peak = v;
        lobe_lag = lag;
      }
    }
  }
  if (chosen_lag == 0u && in_lobe && lobe_peak >= key_thresh) {
    chosen_lag = lobe_lag;
  }
  if (chosen_lag == 0u) {
    return res;
  }

  // Refine chosen lag finely (stride=1) in +/- 4 neighborhood
  const uint32_t r0 = (chosen_lag > min_lag + 4u) ? (chosen_lag - 4u) : min_lag;
  const uint32_t r1 = std::min<uint32_t>(max_lag, chosen_lag + 4u);
  uint32_t best_lag = chosen_lag;
  float best_val = -2.0f;
  for (uint32_t lag = r0; lag <= r1; ++lag) {
    const float v = nsdfAt(lag, 1u);
    nsdf[lag] = v;
    if (v > best_val) {
      best_val = v;
      best_lag = lag;
    }
  }

  // Parabolic interpolation around best_lag for sub-cent precision
  float frac_lag = static_cast<float>(best_lag);
  if (best_lag > r0 && best_lag < r1) {
    const float ym = nsdf[best_lag - 1u];
    const float y0 = nsdf[best_lag];
    const float yp = nsdf[best_lag + 1u];
    const float denom = 2.0f * (ym - 2.0f * y0 + yp);
    if (std::fabs(denom) > 1.0e-6f) {
      frac_lag += std::clamp((ym - yp) / denom, -0.5f, 0.5f);
    }
  }

  const float hz = static_cast<float>(dsr) / std::max(frac_lag, 1.0f);
  if (hz >= min_hz * 0.95f && hz <= max_hz * 1.05f && best_val >= 0.35f) {
    res.valid = true;
    res.hz = hz;
    res.cont_midi = hzToMidi(hz);
    res.conf = std::clamp(best_val, 0.0f, 1.0f);
  }
  return res;
}

ArticulationFeatures ArticulationClassifier::computeWindowFeatures(float pitch_hz,
                                                                     float pitch_conf) const noexcept {
  ArticulationFeatures f{};
  const float ne = static_cast<float>(std::max<uint32_t>(1u, early_n_));
  const float nl = static_cast<float>(std::max<uint32_t>(1u, late_n_));

  f.rms_early = std::sqrt(static_cast<float>(early_sq_sum_) / ne);
  f.rms_late = std::sqrt(static_cast<float>(late_sq_sum_) / nl);
  f.peak_early = early_peak_;
  f.crest_early = (f.rms_early > 1.0e-5f) ? (f.peak_early / f.rms_early) : 0.0f;
  f.decay_ratio = (f.rms_early > 1.0e-5f) ? (f.rms_late / f.rms_early) : 1.0f;

  const double e_tot = std::max(1.0e-10, early_sub_sq_ + early_mid_sq_ + early_hi_sq_);
  const double l_tot = std::max(1.0e-10, late_sub_sq_ + late_mid_sq_ + late_hi_sq_);
  f.sub_ratio = static_cast<float>(early_sub_sq_ / e_tot);
  f.mid_ratio = static_cast<float>(early_mid_sq_ / e_tot);
  f.hi_ratio = static_cast<float>(early_hi_sq_ / e_tot);
  f.hi_late_ratio = static_cast<float>(late_hi_sq_ / l_tot);

  f.zcr_early = static_cast<float>(early_zc_) / ne;
  f.zcr_late = static_cast<float>(late_zc_) / nl;
  f.pitch_hz = pitch_hz;
  f.pitch_conf = pitch_conf;
  f.attack_ms = (attack_peak_age_ / static_cast<float>(sample_rate_)) * 1000.0f;
  f.transient_flux = transient_flux_peak_;
  return f;
}

Articulation ArticulationClassifier::classifyFeatures(const ArticulationFeatures& f) const noexcept {
  // Physically grounded decision hierarchy for electric bass dry DI 20-50 ms micro-windows:
  //
  // 1) Palm Mute: dark upper spectrum + steep decay (damped body within 32 ms)
  if (f.hi_ratio < 0.08f && f.hi_late_ratio < 0.05f && f.decay_ratio < 0.62f &&
      f.crest_early < 3.6f) {
    return Articulation::PalmMute;
  }

  // 2) Natural Harmonic: pure bell-like tone (high periodicity, low crest ~1.4-2.2,
  //    smooth attack / low transient flux, low broadband high-end decay mismatch, steady sustain)
  if (f.pitch_conf >= 0.85f && f.crest_early < 2.25f && f.decay_ratio >= 0.68f &&
      f.hi_ratio < 0.22f && f.attack_ms >= 3.0f &&
      (f.pitch_hz >= 140.0f || f.crest_early < 1.85f)) {
    return Articulation::NaturalHarmonic;
  }

  // 3) Pop: explosive bright snap where high-frequency energy dominates sub thump
  //    (string pulled and snapped off the fingerboard)
  const bool bright_snap = (f.hi_ratio >= 0.24f) || (f.hi_ratio > f.sub_ratio * 1.15f && f.hi_ratio >= 0.14f);
  if (bright_snap && f.sub_ratio < 0.38f && (f.crest_early >= 2.2f || f.transient_flux >= 2.0f) &&
      f.hi_ratio > f.hi_late_ratio * 1.18f) {
    return Articulation::Pop;
  }

  // 4) Slap: thumb strike combining strong sub fundamental thump WITH percussive fret clack
  //    burst in the first 14 ms (which decays rapidly by 16-32 ms!)
  if (f.sub_ratio >= 0.28f && f.hi_ratio >= 0.08f &&
      (f.crest_early >= 2.25f || f.hi_ratio > f.hi_late_ratio * 1.45f) &&
      f.transient_flux >= 1.85f) {
    return Articulation::Slap;
  }

  // Fallback for bright pops with mid-range body or percussive slaps slightly lower in zing
  if (f.hi_ratio >= 0.30f && f.crest_early >= 2.1f) {
    return Articulation::Pop;
  }
  if (f.crest_early >= 2.75f && f.sub_ratio >= 0.35f && f.hi_ratio >= 0.05f) {
    return Articulation::Slap;
  }
  if (f.hi_ratio < 0.06f && f.decay_ratio < 0.72f) {
    return Articulation::PalmMute;
  }

  return Articulation::Finger;
}

void ArticulationClassifier::pushSlidePoint(float cont_midi,
                                            float conf,
                                            int64_t sample_pos) noexcept {
  pitch_hist_midi_[pitch_hist_write_] = cont_midi;
  pitch_hist_conf_[pitch_hist_write_] = conf;
  pitch_hist_pos_[pitch_hist_write_] = sample_pos;
  pitch_hist_write_ = (pitch_hist_write_ + 1u) % kPitchHistLen;
  if (pitch_hist_count_ < kPitchHistLen) {
    ++pitch_hist_count_;
  }
}

bool ArticulationClassifier::detectSlide(float& out_delta_st,
                                         float& out_speed_st_per_s) const noexcept {
  out_delta_st = 0.0f;
  out_speed_st_per_s = 0.0f;
  if (pitch_hist_count_ < 5u) {
    return false;
  }

  const uint32_t newest_idx = (pitch_hist_write_ + kPitchHistLen - 1u) % kPitchHistLen;
  const float newest_m = pitch_hist_midi_[newest_idx];
  const float newest_c = pitch_hist_conf_[newest_idx];
  const int64_t newest_p = pitch_hist_pos_[newest_idx];
  if (newest_c < 0.62f) {
    return false;
  }

  // Look back 4..10 pitch hops (~16..40 ms) to detect smooth monotonic glide
  const uint32_t lookback = std::min<uint32_t>(pitch_hist_count_ - 1u, 8u);
  const uint32_t old_idx = (newest_idx + kPitchHistLen - lookback) % kPitchHistLen;
  const float old_m = pitch_hist_midi_[old_idx];
  const float old_c = pitch_hist_conf_[old_idx];
  const int64_t old_p = pitch_hist_pos_[old_idx];
  if (old_c < 0.62f || newest_p <= old_p) {
    return false;
  }

  const float delta_st = newest_m - old_m;
  const float dt_s = static_cast<float>(newest_p - old_p) / static_cast<float>(sample_rate_);
  if (dt_s < 0.012f) {
    return false;
  }
  const float speed = std::fabs(delta_st) / dt_s;
  if (std::fabs(delta_st) < 0.50f || speed < 8.0f) {
    return false;
  }

  // Verify monotonicity (no wild octave jump noise!)
  const float dir = (delta_st > 0.0f) ? 1.0f : -1.0f;
  int wrong_steps = 0;
  float prev = old_m;
  for (uint32_t k = 1u; k <= lookback; ++k) {
    const uint32_t idx = (old_idx + k) % kPitchHistLen;
    const float cur = pitch_hist_midi_[idx];
    const float step = (cur - prev) * dir;
    if (std::fabs(cur - prev) > 3.5f) {
      return false; // discrete pluck/octave jump, not a smooth fret slide
    }
    if (step < -0.18f) {
      ++wrong_steps;
    }
    prev = cur;
  }
  if (wrong_steps > 1) {
    return false;
  }

  out_delta_st = delta_st;
  out_speed_st_per_s = speed;
  return true;
}

void ArticulationClassifier::processBlock(const float* mono_di,
                                          uint32_t frames,
                                          ArticulationBlockOutput& out) noexcept {
  out.count = 0;
  out.note_active = note_active_;
  out.active_key = active_key_;
  out.current_hz = last_hz_;
  out.current_cont_midi = last_cont_midi_;
  out.pitch_confidence = last_pitch_conf_;
  out.envelope = env_fast_;
  out.latest_articulation = latest_art_;
  out.latest_features = latest_features_;

  if (!mono_di || frames == 0u) {
    return;
  }

  const float open_thresh = 0.050f - 0.035f * sensitivity_;
  const float close_thresh = open_thresh * 0.30f;

  for (uint32_t i = 0; i < frames; ++i) {
    const float s = mono_di[i];
    const float abs_s = std::fabs(s);

    // Store raw dry sample in ring buffer
    ring_[ring_write_] = s;
    ring_write_ = (ring_write_ + 1u) & kRingMask;
    if (total_written_ < kRingSize) ++total_written_;
    ++sample_clock_;

    // Update 1-pole band splitters: sub (<170 Hz), mid (170..1400 Hz), hi (>1400 Hz)
    lp170_ += a_lp170_ * (s - lp170_);
    lp1400_ += a_lp1400_ * (s - lp1400_);
    const float s_sub = lp170_;
    const float s_mid = lp1400_ - lp170_;
    const float s_hi = s - lp1400_;

    // Envelope followers for onset/flux tracking
    prev_env_fast_ = env_fast_;
    env_fast_ += a_env_fast_ * (abs_s - env_fast_);
    env_slow_ += a_env_slow_ * (abs_s - env_slow_);
    if (samples_since_onset_ < 10000000u) ++samples_since_onset_;
    if (slide_cooldown_samples_ > 0u) --slide_cooldown_samples_;

    // Detect note onset cleanly (rising edge over threshold with adaptive flux check)
    const float flux = env_fast_ / std::max(env_slow_, open_thresh * 0.35f);
    const bool strong_retrigger =
        note_active_ && (samples_since_onset_ >= refrac_samples_) &&
        (env_fast_ > env_slow_ * 1.95f) && (env_fast_ > open_thresh * 1.25f) &&
        (env_fast_ > prev_env_fast_);
    const bool fresh_onset =
        (!note_active_) && (samples_since_onset_ >= refrac_samples_) &&
        (env_fast_ >= open_thresh) && (env_fast_ > prev_env_fast_);

    if (fresh_onset || strong_retrigger) {
      if (note_active_ && note_on_emitted_) {
        ArticulationEvent off{};
        off.kind = ArticulationEventKind::NoteOff;
        off.sample_offset = i;
        off.midi_key = active_key_;
        out.push(off);
      }

      note_active_ = true;
      note_on_emitted_ = false;
      hold_samples_ = 0;
      samples_since_onset_ = 0;
      awaiting_classify_ = true;
      onset_age_samples_ = 0;
      onset_block_offset_ = i;
      onset_start_env_ = env_fast_;
      attack_peak_env_ = env_fast_;
      attack_peak_age_ = 0.0f;
      transient_flux_peak_ = flux;
      slide_active_ = false;
      pitch_hist_count_ = 0;
      pitch_hist_write_ = 0;
      smoothed_midi_init_ = false;

      early_sq_sum_ = 0.0;
      early_sub_sq_ = 0.0;
      early_mid_sq_ = 0.0;
      early_hi_sq_ = 0.0;
      early_peak_ = 0.0f;
      early_zc_ = 0;
      early_n_ = 0;

      late_sq_sum_ = 0.0;
      late_sub_sq_ = 0.0;
      late_mid_sq_ = 0.0;
      late_hi_sq_ = 0.0;
      late_zc_ = 0;
      late_n_ = 0;
      win_prev_s_ = s;
    }

    // Accumulate 20-50 ms micro-window features after an onset
    if (awaiting_classify_) {
      if (env_fast_ > attack_peak_env_) {
        attack_peak_env_ = env_fast_;
        attack_peak_age_ = static_cast<float>(onset_age_samples_);
      }
      if (flux > transient_flux_peak_) {
        transient_flux_peak_ = flux;
      }

      const bool zc = ((win_prev_s_ <= 0.0f && s > 0.0f) || (win_prev_s_ >= 0.0f && s < 0.0f));
      if (onset_age_samples_ < early_end_samples_) {
        early_sq_sum_ += static_cast<double>(s) * static_cast<double>(s);
        early_sub_sq_ += static_cast<double>(s_sub) * static_cast<double>(s_sub);
        early_mid_sq_ += static_cast<double>(s_mid) * static_cast<double>(s_mid);
        early_hi_sq_ += static_cast<double>(s_hi) * static_cast<double>(s_hi);
        if (abs_s > early_peak_) early_peak_ = abs_s;
        if (zc) ++early_zc_;
        ++early_n_;
      } else if (onset_age_samples_ >= late_start_samples_ &&
                 onset_age_samples_ < window_end_samples_) {
        late_sq_sum_ += static_cast<double>(s) * static_cast<double>(s);
        late_sub_sq_ += static_cast<double>(s_sub) * static_cast<double>(s_sub);
        late_mid_sq_ += static_cast<double>(s_mid) * static_cast<double>(s_mid);
        late_hi_sq_ += static_cast<double>(s_hi) * static_cast<double>(s_hi);
        if (zc) ++late_zc_;
        ++late_n_;
      }
      win_prev_s_ = s;
      ++onset_age_samples_;

      // Resolve micro-window at ~32 ms (inside 20-50 ms spec)
      if (onset_age_samples_ >= window_end_samples_) {
        awaiting_classify_ = false;
        const PitchResult pr = estimatePitchLocked();
        if (pr.valid) {
          last_hz_ = pr.hz;
          last_cont_midi_ = pr.cont_midi;
          last_pitch_conf_ = pr.conf;
          smoothed_midi_ = pr.cont_midi;
          smoothed_midi_init_ = true;
          pushSlidePoint(pr.cont_midi, pr.conf, sample_clock_);
        }

        const ArticulationFeatures feats = computeWindowFeatures(last_hz_, last_pitch_conf_);
        const Articulation art = classifyFeatures(feats);
        latest_features_ = feats;
        latest_art_ = art;

        const int16_t key = pr.valid ? midiToKey(pr.cont_midi)
                                     : (active_key_ >= 0 ? active_key_ : static_cast<int16_t>(40));
        active_key_ = key;
        anchor_cont_midi_ = static_cast<float>(key);

        // Emit base NOTE_ON + articulation tag at sample-accurate position
        if (!note_on_emitted_) {
          ArticulationEvent on{};
          on.kind = ArticulationEventKind::NoteOn;
          on.sample_offset = i;
          on.articulation = art;
          on.midi_key = key;
          on.continuous_midi = last_cont_midi_;
          double base_vel = std::clamp(static_cast<double>(feats.peak_early) * 1.35, 0.20, 0.92);
          if (art == Articulation::Pop) base_vel = std::max(base_vel, 0.94);
          if (art == Articulation::Slap) base_vel = std::max(base_vel, 0.92);
          if (art == Articulation::PalmMute) base_vel = std::min(base_vel, 0.65);
          on.velocity = static_cast<float>(base_vel);
          on.brightness = (art == Articulation::PalmMute) ? 0.20f
                          : (art == Articulation::Pop) ? 0.96f
                          : (art == Articulation::NaturalHarmonic) ? 0.92f
                          : (art == Articulation::Slap) ? 0.85f
                          : 0.55f;
          on.pressure = static_cast<float>(std::clamp(feats.rms_early * 2.2f, 0.1f, 1.0f));
          on.expression = (art == Articulation::Pop) ? 0.98f
                          : (art == Articulation::PalmMute) ? 0.35f
                          : 0.65f;
          on.confidence = last_pitch_conf_;
          out.push(on);
          note_on_emitted_ = true;
        }

        if (art == Articulation::Slap || art == Articulation::Pop ||
            art == Articulation::PalmMute || art == Articulation::NaturalHarmonic) {
          ArticulationEvent tag{};
          tag.kind = ArticulationEventKind::ArticulationTag;
          tag.sample_offset = i;
          tag.articulation = art;
          tag.midi_key = key;
          tag.continuous_midi = last_cont_midi_;
          tag.velocity = (art == Articulation::Slap || art == Articulation::Pop) ? 0.96f
                         : (art == Articulation::NaturalHarmonic) ? 0.80f
                         : 0.45f;
          tag.brightness = (art == Articulation::PalmMute) ? 0.18f
                           : (art == Articulation::Pop) ? 0.98f
                           : (art == Articulation::NaturalHarmonic) ? 0.95f
                           : 0.82f;
          tag.expression = (art == Articulation::Pop) ? 1.0f
                           : (art == Articulation::PalmMute) ? 0.32f
                           : (art == Articulation::Slap) ? 0.92f
                           : 0.82f;
          tag.pressure = (art == Articulation::Pop) ? 0.96f
                         : (art == Articulation::PalmMute) ? 0.30f
                         : 0.75f;
          tag.confidence = last_pitch_conf_;
          out.push(tag);
        }
      }
    }

    // Track sustain pitch & continuous slides every pitch hop (~4 ms)
    if (note_active_) {
      ++hold_samples_;
      ++samples_since_pitch_;

      if (!awaiting_classify_ && samples_since_pitch_ >= pitch_hop_samples_) {
        samples_since_pitch_ = 0;
        const PitchResult pr = estimatePitchLocked();
        if (pr.valid) {
          last_hz_ = pr.hz;
          last_cont_midi_ = pr.cont_midi;
          last_pitch_conf_ = pr.conf;
          if (!smoothed_midi_init_) {
            smoothed_midi_ = pr.cont_midi;
            smoothed_midi_init_ = true;
          } else {
            smoothed_midi_ = 0.65f * smoothed_midi_ + 0.35f * pr.cont_midi;
          }
          pushSlidePoint(smoothed_midi_, pr.conf, sample_clock_);

          float delta_st = 0.0f;
          float speed = 0.0f;
          if (detectSlide(delta_st, speed)) {
            slide_active_ = true;
            latest_art_ = Articulation::Slide;
            ArticulationEvent sev{};
            sev.kind = ArticulationEventKind::SlideUpdate;
            sev.sample_offset = i;
            sev.articulation = Articulation::Slide;
            sev.midi_key = active_key_;
            sev.continuous_midi = smoothed_midi_;
            sev.tuning_st = std::clamp(smoothed_midi_ - anchor_cont_midi_, -bend_range_, bend_range_);
            sev.brightness = std::clamp(0.55f + (speed / 35.0f) * 0.45f, 0.55f, 1.0f);
            sev.expression = std::clamp(0.65f + std::fabs(delta_st) * 0.08f, 0.65f, 1.0f);
            sev.pressure = std::clamp(env_fast_ * 2.2f, 0.1f, 1.0f);
            sev.confidence = pr.conf;
            out.push(sev);
          } else if (slide_active_) {
            // Continue sending continuous pitch bend as slide settles
            ArticulationEvent sev{};
            sev.kind = ArticulationEventKind::SlideUpdate;
            sev.sample_offset = i;
            sev.articulation = Articulation::Slide;
            sev.midi_key = active_key_;
            sev.continuous_midi = smoothed_midi_;
            sev.tuning_st = std::clamp(smoothed_midi_ - anchor_cont_midi_, -bend_range_, bend_range_);
            sev.brightness = 0.62f;
            sev.expression = 0.72f;
            sev.pressure = std::clamp(env_fast_ * 2.2f, 0.1f, 1.0f);
            sev.confidence = pr.conf;
            out.push(sev);
          }
        }
      }

      // Note release
      if (!awaiting_classify_ && env_fast_ < close_thresh && hold_samples_ >= min_hold_samples_) {
        if (note_on_emitted_) {
          ArticulationEvent off{};
          off.kind = ArticulationEventKind::NoteOff;
          off.sample_offset = i;
          off.midi_key = active_key_;
          out.push(off);
        }
        note_active_ = false;
        note_on_emitted_ = false;
        slide_active_ = false;
        active_key_ = -1;
        hold_samples_ = 0;
        pitch_hist_count_ = 0;
        pitch_hist_write_ = 0;
      }
    }

    prev_sample_ = s;
  }

  out.note_active = note_active_;
  out.active_key = active_key_;
  out.current_hz = last_hz_;
  out.current_cont_midi = last_cont_midi_;
  out.pitch_confidence = last_pitch_conf_;
  out.envelope = env_fast_;
  out.latest_articulation = latest_art_;
  out.latest_features = latest_features_;
}

} // namespace nova_riff
