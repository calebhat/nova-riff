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

#include "nova_riff_stretcher.h"

#include "../../third_party/signalsmith-stretch/signalsmith-stretch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace nova_riff {

namespace {

inline uint16_t readLe16(const uint8_t* p) noexcept {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) noexcept {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

struct StemStretcher::Impl {
  int channels = 2;
  double sample_rate = 48000.0;
  size_t max_block_frames = 4096;

  float speed_ratio = 1.0f;
  float pitch_semitones = 0.0f;

  bool wait_frozen = false;
  float freeze_env = 1.0f; // 1.0 = active playback, 0.0 = frozen Wait-For-Note hold
  float freeze_slew = 0.002f;

  signalsmith::stretch::SignalsmithStretch<float> stretch{0x4E565246L};

  // Loaded backing stem (planar storage [ch][frame])
  std::vector<std::vector<float>> stem_planar;
  size_t stem_frames = 0;
  size_t loop_start = 0;
  size_t loop_end = 0;
  bool loop_enabled = true;
  double playhead = 0.0;

  // Pre-allocated RT scratch buffers (zero heap allocations during renderInterleaved / processPlanar)
  std::vector<std::vector<float>> scratch_in;
  std::vector<std::vector<float>> scratch_out;
  std::array<float*, 2> in_ptrs{nullptr, nullptr};
  std::array<float*, 2> out_ptrs{nullptr, nullptr};

  void configure(int ch, double sr, size_t max_blk) {
    channels = std::clamp(ch, 1, 2);
    sample_rate = (sr > 8000.0) ? sr : 48000.0;
    max_block_frames = std::max<size_t>(max_blk, 512);
    freeze_slew = static_cast<float>(1.0 / (0.010 * sample_rate)); // 10 ms click-free freeze ramp

    stretch.presetDefault(channels, static_cast<float>(sample_rate), false);
    stretch.setTransposeSemitones(pitch_semitones);

    const size_t in_cap = static_cast<size_t>(std::ceil(static_cast<double>(max_block_frames) * 1.5)) + 1024u;
    const size_t out_cap = max_block_frames + 256u;
    scratch_in.assign(static_cast<size_t>(channels), std::vector<float>(in_cap, 0.0f));
    scratch_out.assign(static_cast<size_t>(channels), std::vector<float>(out_cap, 0.0f));
    for (int c = 0; c < channels; ++c) {
      in_ptrs[static_cast<size_t>(c)] = scratch_in[static_cast<size_t>(c)].data();
      out_ptrs[static_cast<size_t>(c)] = scratch_out[static_cast<size_t>(c)].data();
    }

    // Warm up one non-silent low-level block so all internal SignalsmithStretch vectors reserve
    // full capacity upfront, guaranteeing zero heap allocations in RT processPlanar / renderInterleaved!
    for (int c = 0; c < channels; ++c) {
      for (size_t i = 0; i < 256; ++i) {
        scratch_in[static_cast<size_t>(c)][i] =
            1.0e-4f * std::sin(0.1f * static_cast<float>(i + c));
      }
    }
    stretch.process(in_ptrs.data(), 256, out_ptrs.data(), 256);
    stretch.reset();
  }

  float readStemSample(int ch, int64_t idx) const noexcept {
    if (stem_frames == 0 || stem_planar.empty()) {
      return 0.0f;
    }
    const size_t c = static_cast<size_t>(std::min<int>(ch, static_cast<int>(stem_planar.size()) - 1));
    const size_t eff_start = std::min(loop_start, stem_frames - 1);
    const size_t eff_end = (loop_end > eff_start && loop_end <= stem_frames) ? loop_end : stem_frames;
    const int64_t span = static_cast<int64_t>(eff_end - eff_start);
    if (loop_enabled && span > 0) {
      int64_t rel = (idx - static_cast<int64_t>(eff_start)) % span;
      if (rel < 0) {
        rel += span;
      }
      return stem_planar[c][eff_start + static_cast<size_t>(rel)];
    }
    if (idx < 0 || static_cast<size_t>(idx) >= stem_frames) {
      return 0.0f;
    }
    return stem_planar[c][static_cast<size_t>(idx)];
  }
};

StemStretcher::StemStretcher() : impl_(std::make_unique<Impl>()) {
  impl_->configure(2, 48000.0, 4096);
}

StemStretcher::~StemStretcher() = default;

void StemStretcher::init(int channels, double sample_rate, size_t max_block_frames) {
  impl_->configure(channels, sample_rate, max_block_frames);
}

void StemStretcher::reset() noexcept {
  impl_->stretch.reset();
  impl_->playhead = static_cast<double>(impl_->loop_start);
  impl_->freeze_env = impl_->wait_frozen ? 0.0f : 1.0f;
}

int StemStretcher::channels() const noexcept {
  return impl_->channels;
}

double StemStretcher::sampleRate() const noexcept {
  return impl_->sample_rate;
}

int StemStretcher::inputLatencySamples() const noexcept {
  return impl_->stretch.inputLatency();
}

int StemStretcher::outputLatencySamples() const noexcept {
  return impl_->stretch.outputLatency();
}

void StemStretcher::setSpeed(float speed_ratio) noexcept {
  impl_->speed_ratio = std::clamp(speed_ratio, kMinSpeed, kMaxSpeed);
}

float StemStretcher::speed() const noexcept {
  return impl_->speed_ratio;
}

void StemStretcher::setPitchSemitones(float semitones) noexcept {
  impl_->pitch_semitones = std::clamp(semitones, -24.0f, 24.0f);
  impl_->stretch.setTransposeSemitones(impl_->pitch_semitones);
}

float StemStretcher::pitchSemitones() const noexcept {
  return impl_->pitch_semitones;
}

void StemStretcher::setWaitForNoteFreeze(bool frozen) noexcept {
  impl_->wait_frozen = frozen;
}

bool StemStretcher::isWaitForNoteFrozen() const noexcept {
  return impl_->wait_frozen;
}

void StemStretcher::notifyNoteMatched() noexcept {
  impl_->wait_frozen = false;
}

bool StemStretcher::loadStemInterleaved(const float* interleaved_samples,
                                        size_t num_frames,
                                        int num_channels,
                                        double sample_rate) {
  if (!interleaved_samples || num_frames == 0 || num_channels < 1 || num_channels > 2) {
    return false;
  }
  if (num_channels != impl_->channels || std::fabs(sample_rate - impl_->sample_rate) > 1.0) {
    impl_->configure(num_channels, sample_rate, impl_->max_block_frames);
  }

  impl_->stem_planar.assign(static_cast<size_t>(num_channels), std::vector<float>(num_frames, 0.0f));
  for (size_t f = 0; f < num_frames; ++f) {
    for (int c = 0; c < num_channels; ++c) {
      impl_->stem_planar[static_cast<size_t>(c)][f] =
          interleaved_samples[f * static_cast<size_t>(num_channels) + static_cast<size_t>(c)];
    }
  }
  impl_->stem_frames = num_frames;
  impl_->loop_start = 0;
  impl_->loop_end = num_frames;
  impl_->playhead = 0.0;
  impl_->stretch.reset();
  return true;
}

bool StemStretcher::loadStemWav(const std::string& wav_path) {
  FILE* fp = std::fopen(wav_path.c_str(), "rb");
  if (!fp) {
    return false;
  }
  std::fseek(fp, 0, SEEK_END);
  const long file_len = std::ftell(fp);
  std::fseek(fp, 0, SEEK_SET);
  if (file_len < 44) {
    std::fclose(fp);
    return false;
  }

  std::vector<uint8_t> bytes(static_cast<size_t>(file_len));
  if (std::fread(bytes.data(), 1, bytes.size(), fp) != bytes.size()) {
    std::fclose(fp);
    return false;
  }
  std::fclose(fp);

  if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
    return false;
  }

  uint16_t audio_fmt = 0;
  uint16_t num_ch = 0;
  uint32_t sr = 48000;
  uint16_t bits_per_sample = 0;
  const uint8_t* data_ptr = nullptr;
  uint32_t data_size = 0;

  size_t pos = 12;
  while (pos + 8 <= bytes.size()) {
    const uint32_t chunk_sz = readLe32(bytes.data() + pos + 4);
    if (pos + 8 + chunk_sz > bytes.size()) {
      break;
    }
    if (std::memcmp(bytes.data() + pos, "fmt ", 4) == 0 && chunk_sz >= 16) {
      audio_fmt = readLe16(bytes.data() + pos + 8);
      num_ch = readLe16(bytes.data() + pos + 10);
      sr = readLe32(bytes.data() + pos + 12);
      bits_per_sample = readLe16(bytes.data() + pos + 22);
    } else if (std::memcmp(bytes.data() + pos, "data", 4) == 0) {
      data_ptr = bytes.data() + pos + 8;
      data_size = chunk_sz;
    }
    pos += 8 + chunk_sz + (chunk_sz & 1u);
  }

  if (!data_ptr || data_size == 0 || num_ch < 1 || num_ch > 2) {
    return false;
  }

  const size_t bytes_per_sample = bits_per_sample / 8u;
  if (bytes_per_sample == 0) {
    return false;
  }
  const size_t frame_bytes = bytes_per_sample * static_cast<size_t>(num_ch);
  const size_t frames = data_size / frame_bytes;
  if (frames == 0) {
    return false;
  }

  std::vector<float> interleaved(frames * static_cast<size_t>(num_ch), 0.0f);
  for (size_t f = 0; f < frames; ++f) {
    for (uint16_t c = 0; c < num_ch; ++c) {
      const uint8_t* sp = data_ptr + f * frame_bytes + c * bytes_per_sample;
      float val = 0.0f;
      if (audio_fmt == 1 && bits_per_sample == 16) {
        const int16_t v = static_cast<int16_t>(readLe16(sp));
        val = static_cast<float>(v) / 32768.0f;
      } else if (audio_fmt == 1 && bits_per_sample == 24) {
        int32_t v = static_cast<int32_t>(sp[0]) | (static_cast<int32_t>(sp[1]) << 8) |
                    (static_cast<int32_t>(sp[2]) << 16);
        if (v & 0x800000) {
          v |= ~0xFFFFFF;
        }
        val = static_cast<float>(v) / 8388608.0f;
      } else if (audio_fmt == 3 && bits_per_sample == 32) {
        std::memcpy(&val, sp, sizeof(float));
      } else {
        return false;
      }
      interleaved[f * num_ch + c] = val;
    }
  }

  return loadStemInterleaved(interleaved.data(), frames, static_cast<int>(num_ch), static_cast<double>(sr));
}

size_t StemStretcher::stemFrames() const noexcept {
  return impl_->stem_frames;
}

void StemStretcher::setLoopRangeFrames(size_t start_frame, size_t end_frame, bool loop_enabled) noexcept {
  impl_->loop_enabled = loop_enabled;
  if (impl_->stem_frames > 0) {
    impl_->loop_start = std::min(start_frame, impl_->stem_frames - 1);
    impl_->loop_end = (end_frame > impl_->loop_start && end_frame <= impl_->stem_frames)
                          ? end_frame
                          : impl_->stem_frames;
  } else {
    impl_->loop_start = start_frame;
    impl_->loop_end = end_frame;
  }
}

void StemStretcher::seekFrame(double frame_pos) noexcept {
  impl_->playhead = std::max(0.0, frame_pos);
  impl_->stretch.reset();
}

double StemStretcher::playheadFrame() const noexcept {
  return impl_->playhead;
}

void StemStretcher::processPlanar(const float* const* in_channels,
                                  int in_frames,
                                  float* const* out_channels,
                                  int out_frames) noexcept {
  if (!in_channels || !out_channels || out_frames <= 0) {
    return;
  }
  const int actual_in = impl_->wait_frozen ? 0 : std::max(0, in_frames);
  impl_->stretch.process(in_channels, actual_in, out_channels, out_frames);

  for (int i = 0; i < out_frames; ++i) {
    if (impl_->wait_frozen) {
      impl_->freeze_env = std::max(0.0f, impl_->freeze_env - impl_->freeze_slew);
    } else {
      impl_->freeze_env = std::min(1.0f, impl_->freeze_env + impl_->freeze_slew);
    }
    const float g = impl_->freeze_env;
    for (int c = 0; c < impl_->channels; ++c) {
      out_channels[c][i] *= g;
    }
  }
}

void StemStretcher::renderInterleaved(float* out_interleaved, size_t out_frames) noexcept {
  if (!out_interleaved || out_frames == 0) {
    return;
  }
  if (impl_->stem_frames == 0) {
    std::memset(out_interleaved, 0, out_frames * static_cast<size_t>(impl_->channels) * sizeof(float));
    return;
  }

  size_t done = 0;
  while (done < out_frames) {
    const size_t chunk_out = std::min<size_t>(impl_->max_block_frames, out_frames - done);

    // When frozen in Wait-For-Note mode and ramp has settled to 0, keep playhead 100% stationary!
    if (impl_->wait_frozen && impl_->freeze_env <= 1e-6f) {
      std::memset(out_interleaved + done * static_cast<size_t>(impl_->channels),
                  0,
                  chunk_out * static_cast<size_t>(impl_->channels) * sizeof(float));
      done += chunk_out;
      continue;
    }

    const double desired_advance =
        impl_->wait_frozen ? 0.0 : (static_cast<double>(chunk_out) * static_cast<double>(impl_->speed_ratio));
    const int64_t start_idx = static_cast<int64_t>(std::floor(impl_->playhead));
    const int64_t end_idx = static_cast<int64_t>(std::floor(impl_->playhead + desired_advance));
    const int in_count = static_cast<int>(std::max<int64_t>(0, end_idx - start_idx));

    for (int c = 0; c < impl_->channels; ++c) {
      float* dst = impl_->scratch_in[static_cast<size_t>(c)].data();
      for (int i = 0; i < in_count; ++i) {
        dst[i] = impl_->readStemSample(c, start_idx + i);
      }
      impl_->in_ptrs[static_cast<size_t>(c)] = dst;
      impl_->out_ptrs[static_cast<size_t>(c)] = impl_->scratch_out[static_cast<size_t>(c)].data();
    }

    impl_->stretch.process(
        impl_->in_ptrs.data(), in_count, impl_->out_ptrs.data(), static_cast<int>(chunk_out));

    // Advance playhead and wrap cleanly around loop bounds
    impl_->playhead += desired_advance;
    if (impl_->loop_enabled && impl_->loop_end > impl_->loop_start) {
      const double span = static_cast<double>(impl_->loop_end - impl_->loop_start);
      if (impl_->playhead >= static_cast<double>(impl_->loop_end) && span > 0.0) {
        impl_->playhead = static_cast<double>(impl_->loop_start) +
                          std::fmod(impl_->playhead - static_cast<double>(impl_->loop_start), span);
      }
    }

    for (size_t f = 0; f < chunk_out; ++f) {
      if (impl_->wait_frozen) {
        impl_->freeze_env = std::max(0.0f, impl_->freeze_env - impl_->freeze_slew);
      } else {
        impl_->freeze_env = std::min(1.0f, impl_->freeze_env + impl_->freeze_slew);
      }
      const float g = impl_->freeze_env;
      for (int c = 0; c < impl_->channels; ++c) {
        out_interleaved[(done + f) * static_cast<size_t>(impl_->channels) + static_cast<size_t>(c)] =
            impl_->scratch_out[static_cast<size_t>(c)][f] * g;
      }
    }

    done += chunk_out;
  }
}

} // namespace nova_riff
