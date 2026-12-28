/*
 * MIT License
 *
 * Copyright (c) 2026 calebhat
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

#if __has_include("nova_riff_shm.h")
#include "nova_riff_shm.h"
#endif

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <time.h>

#ifndef NOVA_RIFF_SHM_H_DEFINED
#define NOVA_RIFF_SHM_H_DEFINED 1

namespace nova_riff {

inline constexpr const char* kNovaRiffShmPath = "/nova-riff-sync";
inline constexpr const char* kNovaRiffShmName = "/nova-riff-sync";
inline constexpr uint32_t kNovaRiffMagic = 0x4E565246u; // "NVRF"
inline constexpr uint32_t kNovaRiffVersion = 2u;
inline constexpr uint32_t kNovaRiffRingSamples = 262144u;
inline constexpr uint32_t kNovaRiffRingMask = 0x3FFFFu;
inline constexpr uint32_t kNovaRiffMaxChartBytes = 262144u;
inline constexpr uint32_t kNovaRiffMaxAuditBytes = 65536u;
inline constexpr int64_t kNovaRiffStaleNs = 250000000LL;

inline constexpr uint32_t kFlagIsPlaying = 1u << 0;
inline constexpr uint32_t kFlagIsLooping = 1u << 1;
inline constexpr uint32_t kFlagIsRecording = 1u << 2;
inline constexpr uint32_t kFlagTapActive = 1u << 3;
inline constexpr uint32_t kFlagHasChart = 1u << 4;
inline constexpr uint32_t kFlagHasAudits = 1u << 5;

inline constexpr uint32_t kDiFlagDull = 1u << 0;
inline constexpr uint32_t kDiFlagClipped = 1u << 1;
inline constexpr uint32_t kDiFlagHum = 1u << 2;

struct NovaRiffShm {
  // --- Cache Line 0 (alignas(64), 64 bytes) ---
  alignas(64) std::atomic<uint32_t> magic;
  std::atomic<uint32_t> version;
  std::atomic<uint64_t> seq;
  double ppq_position;
  double bpm;
  double ppq_loop_start;
  double ppq_loop_end;
  int64_t host_sample_pos;
  int64_t updated_monotonic_ns;

  // --- Cache Line 1 (alignas(64), 64 bytes) ---
  alignas(64) std::atomic<uint32_t> flags;
  std::atomic<uint32_t> sample_rate;
  std::atomic<uint32_t> block_size;
  std::atomic<uint32_t> writer_pid;
  std::atomic<uint64_t> write_count;
  std::atomic<uint32_t> input_peak_bits;
  std::atomic<float> di_peak_hold_dbfs;
  std::atomic<float> di_hum_db;
  std::atomic<uint32_t> di_clipped_count;
  std::atomic<uint32_t> di_flags;
  std::atomic<uint32_t> audit_len;
  std::atomic<uint64_t> audit_generation;
  std::atomic<uint64_t> audit_seq;

  // --- Cache Lines 2..5 (alignas(64), 256 bytes) ---
  alignas(64) std::atomic<uint64_t> chart_seq;
  std::atomic<uint32_t> chart_len;
  uint32_t chart_reserved;
  char ipc_sock_path[112];
  char track_name[128];

  // --- Audio Ring (1,048,576 bytes) ---
  float di_ring[262144];

  // --- Embedded Chart (262,144 bytes) ---
  char chart_json[262144];

  // --- Embedded Technique Audits (65,536 bytes) ---
  char audit_json[65536];
};

static_assert(std::atomic<float>::is_always_lock_free, "std::atomic<float> must be lock-free");
static_assert(offsetof(NovaRiffShm, magic) == 0, "magic offset must be 0");
static_assert(offsetof(NovaRiffShm, flags) == 64, "flags offset must be 64");
static_assert(offsetof(NovaRiffShm, di_peak_hold_dbfs) == 92, "di_peak_hold_dbfs offset must be 92");
static_assert(offsetof(NovaRiffShm, audit_generation) == 112, "audit_generation offset must be 112");
static_assert(offsetof(NovaRiffShm, chart_seq) == 128, "chart_seq offset must be 128");
static_assert(offsetof(NovaRiffShm, ipc_sock_path) == 144, "ipc_sock_path offset must be 144");
static_assert(offsetof(NovaRiffShm, track_name) == 256, "track_name offset must be 256");
static_assert(offsetof(NovaRiffShm, di_ring) == 384, "di_ring offset must be 384");
static_assert(offsetof(NovaRiffShm, chart_json) == 1048960, "chart_json offset must be 1048960");
static_assert(offsetof(NovaRiffShm, audit_json) == 1311104, "audit_json offset must be 1311104");
static_assert(sizeof(NovaRiffShm) == 1376640, "NovaRiffShm must be exactly 1376640 bytes");

inline uint32_t floatToBits(float f) noexcept {
  uint32_t bits = 0;
  std::memcpy(&bits, &f, sizeof(uint32_t));
  return bits;
}

inline float bitsToFloat(uint32_t bits) noexcept {
  float f = 0.0f;
  std::memcpy(&f, &bits, sizeof(float));
  return f;
}

inline int64_t nowMonotonicNs() noexcept {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

} // namespace nova_riff

#endif // NOVA_RIFF_SHM_H_DEFINED

namespace nova_riff_clap {

using NovaRiffShm = ::nova_riff::NovaRiffShm;

inline constexpr const char* kPluginId = "io.github.calebhat.nova-riff";
inline constexpr const char* kPluginName = "NOVA Riff";
inline constexpr const char* kPluginVendor = "NOVA Open Studio";
inline constexpr const char* kPluginVersion = "0.1.0";
inline constexpr const char* kPluginUrl = "https://github.com/calebhat/nova-riff";

inline constexpr const char* kShmDefaultPath = "/nova-riff-sync";
inline constexpr char kStateMagic[4] = {'N', 'V', 'R', 'C'};
inline constexpr uint8_t kStateVersion = 1u;
inline constexpr uint8_t kStateVersionV2 = 2u;

static_assert(sizeof(NovaRiffShm) == 1376640, "Contract 1 NovaRiffShm size mismatch");

} // namespace nova_riff_clap
