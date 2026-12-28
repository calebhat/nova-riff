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

#ifndef NOVA_RIFF_SHM_H_DEFINED
#define NOVA_RIFF_SHM_H_DEFINED 1

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace nova_riff {

inline constexpr const char* kNovaRiffShmPath = "/nova-riff-sync";
inline constexpr const char* kNovaRiffShmName = "/nova-riff-sync";
inline constexpr uint32_t kNovaRiffMagic = 0x4E565246u; // "NVRF"
inline constexpr uint32_t kNovaRiffVersion = 2u;
inline constexpr uint32_t kNovaRiffRingSamples = 262144u;
inline constexpr uint32_t kNovaRiffRingMask = 0x3FFFFu;
inline constexpr uint32_t kNovaRiffMaxChartBytes = 262144u;
inline constexpr uint32_t kNovaRiffMaxAuditBytes = 65536u;
inline constexpr int64_t kNovaRiffStaleNs = 250000000LL; // 250 ms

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
  float di_ring[kNovaRiffRingSamples];

  // --- Embedded Chart (262,144 bytes) ---
  char chart_json[kNovaRiffMaxChartBytes];

  // --- Embedded Technique Audits (65,536 bytes) ---
  char audit_json[kNovaRiffMaxAuditBytes];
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

struct TransportSnapshot {
  bool valid = false;
  bool stale = true;
  uint64_t seq = 0;
  double ppq_position = 0.0;
  double bpm = 120.0;
  double ppq_loop_start = 0.0;
  double ppq_loop_end = 16.0;
  int64_t host_sample_pos = 0;
  int64_t updated_monotonic_ns = 0;
  uint32_t flags = 0;
  uint32_t sample_rate = 48000;
  uint32_t block_size = 256;
  uint32_t writer_pid = 0;
  uint64_t write_count = 0;
  float input_peak = 0.0f;
  float di_peak_hold_dbfs = -120.0f;
  float di_hum_db = -120.0f;
  uint32_t di_clipped_count = 0;
  uint32_t di_flags = 0;
  uint64_t audit_generation = 0;
  double interpolated_ppq = 0.0;

  bool isPlaying() const noexcept { return (flags & kFlagIsPlaying) != 0; }
  bool isLooping() const noexcept { return (flags & kFlagIsLooping) != 0; }
  bool isRecording() const noexcept { return (flags & kFlagIsRecording) != 0; }
  bool isTapActive() const noexcept { return (flags & kFlagTapActive) != 0; }
  bool hasChart() const noexcept { return (flags & kFlagHasChart) != 0; }
  bool hasAudits() const noexcept { return (flags & kFlagHasAudits) != 0; }
  bool isDiDull() const noexcept { return (di_flags & kDiFlagDull) != 0; }
  bool isDiHum() const noexcept { return (di_flags & kDiFlagHum) != 0; }
};

inline const NovaRiffShm* openRiffShmReadOnly(const char* shm_path = kNovaRiffShmPath) noexcept {
  if (!shm_path) {
    return nullptr;
  }
  const int fd = shm_open(shm_path, O_RDONLY, 0);
  if (fd < 0) {
    return nullptr;
  }
  struct stat st {};
  if (fstat(fd, &st) != 0 || static_cast<size_t>(st.st_size) < sizeof(NovaRiffShm)) {
    close(fd);
    return nullptr;
  }
  void* mapped = mmap(nullptr, sizeof(NovaRiffShm), PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  if (mapped == MAP_FAILED || !mapped) {
    return nullptr;
  }
  const auto* shm = static_cast<const NovaRiffShm*>(mapped);
  if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
      shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
    munmap(mapped, sizeof(NovaRiffShm));
    return nullptr;
  }
  return shm;
}

inline void closeRiffShm(const NovaRiffShm* shm) noexcept {
  if (shm) {
    munmap(const_cast<NovaRiffShm*>(shm), sizeof(NovaRiffShm));
  }
}

inline bool readTransportSnapshot(const NovaRiffShm* shm,
                                  TransportSnapshot& out,
                                  int max_retries = 8) noexcept {
  out = TransportSnapshot{};
  if (!shm) {
    return false;
  }
  if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
      shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
    return false;
  }

  for (int attempt = 0; attempt < max_retries; ++attempt) {
    const uint64_t s1 = shm->seq.load(std::memory_order_acquire);
    if ((s1 & 1u) != 0u) {
      continue;
    }

    const double ppq = shm->ppq_position;
    const double bpm = shm->bpm;
    const double loop_start = shm->ppq_loop_start;
    const double loop_end = shm->ppq_loop_end;
    const int64_t sample_pos = shm->host_sample_pos;
    const int64_t updated_ns = shm->updated_monotonic_ns;

    std::atomic_thread_fence(std::memory_order_acquire);
    const uint64_t s2 = shm->seq.load(std::memory_order_acquire);
    if (s1 == s2 && (s2 & 1u) == 0u) {
      out.valid = true;
      out.seq = s2;
      out.ppq_position = ppq;
      out.bpm = (bpm > 1.0) ? bpm : 120.0;
      out.ppq_loop_start = loop_start;
      out.ppq_loop_end = loop_end;
      out.host_sample_pos = sample_pos;
      out.updated_monotonic_ns = updated_ns;
      out.flags = shm->flags.load(std::memory_order_acquire);
      out.sample_rate = shm->sample_rate.load(std::memory_order_relaxed);
      out.block_size = shm->block_size.load(std::memory_order_relaxed);
      out.writer_pid = shm->writer_pid.load(std::memory_order_relaxed);
      out.write_count = shm->write_count.load(std::memory_order_acquire);
      out.input_peak = bitsToFloat(shm->input_peak_bits.load(std::memory_order_relaxed));
      out.di_peak_hold_dbfs = shm->di_peak_hold_dbfs.load(std::memory_order_relaxed);
      out.di_hum_db = shm->di_hum_db.load(std::memory_order_relaxed);
      out.di_clipped_count = shm->di_clipped_count.load(std::memory_order_relaxed);
      out.di_flags = shm->di_flags.load(std::memory_order_relaxed);
      out.audit_generation = shm->audit_generation.load(std::memory_order_acquire);

      const int64_t now_ns = nowMonotonicNs();
      const int64_t age_ns = (now_ns >= updated_ns) ? (now_ns - updated_ns) : 0;
      out.stale = (updated_ns <= 0) || (age_ns > kNovaRiffStaleNs);

      double interp = out.ppq_position;
      if (!out.stale && out.isPlaying() && out.bpm > 0.0) {
        const double elapsed_sec = static_cast<double>(age_ns) * 1e-9;
        interp += elapsed_sec * (out.bpm / 60.0);
        if (out.isLooping() && out.ppq_loop_end > out.ppq_loop_start) {
          const double loop_len = out.ppq_loop_end - out.ppq_loop_start;
          if (interp >= out.ppq_loop_end && loop_len > 1e-6) {
            interp = out.ppq_loop_start + std::fmod(interp - out.ppq_loop_start, loop_len);
          }
        }
      }
      out.interpolated_ppq = interp;
      return true;
    }
  }
  return false;
}

inline TransportSnapshot readTransportSnapshot(const NovaRiffShm* shm) noexcept {
  TransportSnapshot snap{};
  readTransportSnapshot(shm, snap);
  return snap;
}

// Dynamic DAW BPM override rule: whenever /dev/shm/nova-riff-sync is active (valid, non-stale,
// and bpm > 1.0), live NovaRiffShm::bpm dynamically overrides any static chart.json bpm.
inline double resolveEffectiveBpm(const TransportSnapshot& snap,
                                  double fallback_chart_bpm = 120.0) noexcept {
  if (snap.valid && !snap.stale && snap.bpm > 1.0) {
    return snap.bpm;
  }
  return (fallback_chart_bpm > 1.0) ? fallback_chart_bpm : 120.0;
}

inline double resolveEffectiveBpm(const NovaRiffShm* shm,
                                  double fallback_chart_bpm = 120.0) noexcept {
  TransportSnapshot snap{};
  if (readTransportSnapshot(shm, snap)) {
    return resolveEffectiveBpm(snap, fallback_chart_bpm);
  }
  return (fallback_chart_bpm > 1.0) ? fallback_chart_bpm : 120.0;
}

inline size_t readChartJson(const NovaRiffShm* shm,
                            char* dst,
                            size_t dst_cap,
                            uint64_t* out_chart_seq = nullptr,
                            int max_retries = 8) noexcept {
  if (!shm || !dst || dst_cap == 0) {
    return 0;
  }
  if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
      shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
    return 0;
  }
  if ((shm->flags.load(std::memory_order_acquire) & kFlagHasChart) == 0u) {
    return 0;
  }

  for (int attempt = 0; attempt < max_retries; ++attempt) {
    const uint64_t c1 = shm->chart_seq.load(std::memory_order_acquire);
    if (c1 == 0u || (c1 & 1u) != 0u) {
      continue;
    }
    const uint32_t len = shm->chart_len.load(std::memory_order_acquire);
    if (len == 0u || len > kNovaRiffMaxChartBytes || static_cast<size_t>(len) >= dst_cap) {
      return 0;
    }
    std::memcpy(dst, shm->chart_json, len);
    dst[len] = '\0';

    std::atomic_thread_fence(std::memory_order_acquire);
    const uint64_t c2 = shm->chart_seq.load(std::memory_order_acquire);
    if (c1 == c2 && (c2 & 1u) == 0u) {
      if (out_chart_seq) {
        *out_chart_seq = c2;
      }
      return static_cast<size_t>(len);
    }
  }
  return 0;
}

inline bool readChartJson(const NovaRiffShm* shm,
                          std::string& out_json,
                          uint64_t* out_chart_seq = nullptr,
                          std::string* out_ipc_sock = nullptr,
                          std::string* out_track_name = nullptr,
                          int max_retries = 8) {
  out_json.clear();
  if (!shm) {
    return false;
  }
  if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
      shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
    return false;
  }
  if ((shm->flags.load(std::memory_order_acquire) & kFlagHasChart) == 0u) {
    return false;
  }

  char sock_buf[113] = {};
  char track_buf[129] = {};

  for (int attempt = 0; attempt < max_retries; ++attempt) {
    const uint64_t c1 = shm->chart_seq.load(std::memory_order_acquire);
    if (c1 == 0u || (c1 & 1u) != 0u) {
      continue;
    }
    const uint32_t len = shm->chart_len.load(std::memory_order_acquire);
    if (len == 0u || len > kNovaRiffMaxChartBytes) {
      return false;
    }
    out_json.assign(shm->chart_json, static_cast<size_t>(len));
    std::memcpy(sock_buf, shm->ipc_sock_path, 112);
    sock_buf[112] = '\0';
    std::memcpy(track_buf, shm->track_name, 128);
    track_buf[128] = '\0';

    std::atomic_thread_fence(std::memory_order_acquire);
    const uint64_t c2 = shm->chart_seq.load(std::memory_order_acquire);
    if (c1 == c2 && (c2 & 1u) == 0u) {
      if (out_chart_seq) {
        *out_chart_seq = c2;
      }
      if (out_ipc_sock) {
        *out_ipc_sock = sock_buf;
      }
      if (out_track_name) {
        *out_track_name = track_buf;
      }
      return true;
    }
  }
  out_json.clear();
  return false;
}

inline bool readAuditJson(const NovaRiffShm* shm,
                          std::string& out_json,
                          uint64_t* out_audit_gen = nullptr,
                          int max_retries = 8) {
  out_json.clear();
  if (!shm) {
    return false;
  }
  if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
      shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
    return false;
  }
  if ((shm->flags.load(std::memory_order_acquire) & kFlagHasAudits) == 0u) {
    if (out_audit_gen) {
      *out_audit_gen = shm->audit_generation.load(std::memory_order_acquire);
    }
    return false;
  }

  for (int attempt = 0; attempt < max_retries; ++attempt) {
    const uint64_t a1 = shm->audit_seq.load(std::memory_order_acquire);
    if (a1 == 0u || (a1 & 1u) != 0u) {
      continue;
    }
    const uint32_t len = shm->audit_len.load(std::memory_order_acquire);
    if (len == 0u || len >= kNovaRiffMaxAuditBytes) {
      return false;
    }
    out_json.assign(shm->audit_json, static_cast<size_t>(len));
    const uint64_t gen = shm->audit_generation.load(std::memory_order_acquire);

    std::atomic_thread_fence(std::memory_order_acquire);
    const uint64_t a2 = shm->audit_seq.load(std::memory_order_acquire);
    if (a1 == a2 && (a2 & 1u) == 0u) {
      if (out_audit_gen) {
        *out_audit_gen = gen;
      }
      return true;
    }
  }
  out_json.clear();
  return false;
}

inline uint32_t drainDiSamples(const NovaRiffShm* shm,
                               uint64_t& io_read_cursor,
                               float* dst,
                               uint32_t max_samples) noexcept {
  if (!shm || !dst || max_samples == 0u) {
    return 0u;
  }
  const uint64_t w = shm->write_count.load(std::memory_order_acquire);
  if (io_read_cursor == UINT64_MAX || w < io_read_cursor) {
    io_read_cursor = w;
    return 0u;
  }
  uint64_t avail = w - io_read_cursor;
  if (avail > kNovaRiffRingSamples) {
    // Reader fell behind the 5.46s ring; snap forward to most recent window.
    const uint64_t keep = std::min<uint64_t>(max_samples, kNovaRiffRingSamples / 2u);
    io_read_cursor = w - keep;
    avail = keep;
  }
  const uint32_t to_read = static_cast<uint32_t>(std::min<uint64_t>(avail, max_samples));
  for (uint32_t i = 0; i < to_read; ++i) {
    dst[i] = shm->di_ring[(io_read_cursor + i) & kNovaRiffRingMask];
  }
  io_read_cursor += to_read;
  return to_read;
}

} // namespace nova_riff

#endif // NOVA_RIFF_SHM_H_DEFINED
