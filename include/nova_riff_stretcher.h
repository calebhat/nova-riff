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

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace nova_riff {

// Mode-2 Riff Repeater Stem Stretcher wrapping SignalsmithStretch<float>
// Supports 0.25x..1.25x zero-pitch-shift playback + Wait-For-Note practice freeze.
class StemStretcher {
public:
  static constexpr float kMinSpeed = 0.25f;
  static constexpr float kMaxSpeed = 1.25f;

  StemStretcher();
  ~StemStretcher();
  StemStretcher(const StemStretcher&) = delete;
  StemStretcher& operator=(const StemStretcher&) = delete;

  void init(int channels = 2, double sample_rate = 48000.0, size_t max_block_frames = 4096);
  void reset() noexcept;

  int channels() const noexcept;
  double sampleRate() const noexcept;
  int inputLatencySamples() const noexcept;
  int outputLatencySamples() const noexcept;

  // Clamped to [0.25x .. 1.25x]; pitch remains locked at 0.0 semitones unless transposed.
  void setSpeed(float speed_ratio) noexcept;
  float speed() const noexcept;

  void setPitchSemitones(float semitones) noexcept;
  float pitchSemitones() const noexcept;

  // Wait-For-Note practice mode: freezes backing stem playhead smoothly with click-free ramp,
  // resuming immediately when notifyNoteMatched() or setWaitForNoteFreeze(false) is called.
  void setWaitForNoteFreeze(bool frozen) noexcept;
  bool isWaitForNoteFrozen() const noexcept;
  void notifyNoteMatched() noexcept;

  // Load backing stem audio in RAM (interleaved float samples, 1 or 2 channels) or from WAV file.
  bool loadStemInterleaved(const float* interleaved_samples,
                           size_t num_frames,
                           int num_channels,
                           double sample_rate = 48000.0);
  bool loadStemWav(const std::string& wav_path);
  size_t stemFrames() const noexcept;

  void setLoopRangeFrames(size_t start_frame, size_t end_frame, bool loop_enabled = true) noexcept;
  void seekFrame(double frame_pos) noexcept;
  double playheadFrame() const noexcept;

  // Renders out_frames of interleaved output from the loaded backing stem (zero heap allocs).
  void renderInterleaved(float* out_interleaved, size_t out_frames) noexcept;

  // Direct streaming SignalsmithStretch wrapper for arbitrary planar buffers (zero heap allocs).
  void processPlanar(const float* const* in_channels,
                     int in_frames,
                     float* const* out_channels,
                     int out_frames) noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nova_riff
