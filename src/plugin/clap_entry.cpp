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

#include "articulation_classifier.h"
#include "nova_riff_audit.h"
#include "nova_riff_clap.h"

#include <clap/clap.h>
#include <clap/ext/draft/project-location.h>
#include <clap/ext/draft/transport-control.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using nova_riff::NovaRiffShm;
using nova_riff::floatToBits;
using nova_riff::kDiFlagClipped;
using nova_riff::kDiFlagDull;
using nova_riff::kDiFlagHum;
using nova_riff::kFlagHasAudits;
using nova_riff::kFlagHasChart;
using nova_riff::kFlagIsLooping;
using nova_riff::kFlagIsPlaying;
using nova_riff::kFlagIsRecording;
using nova_riff::kFlagTapActive;
using nova_riff::kNovaRiffMagic;
using nova_riff::kNovaRiffMaxAuditBytes;
using nova_riff::kNovaRiffMaxChartBytes;
using nova_riff::kNovaRiffRingMask;
using nova_riff::kNovaRiffVersion;
using nova_riff::nowMonotonicNs;

constexpr uint32_t kAudioFlagsMask =
    kFlagIsPlaying | kFlagIsLooping | kFlagIsRecording | kFlagTapActive;

constexpr size_t kMaxIpcRequestBytes = 512u * 1024u;

std::mutex gEntryMutex;
uint32_t gEntryInitCount = 0;
std::atomic<uint32_t> gInstanceSeq{0};

const char* resolveShmPath() noexcept {
  const char* env_name = std::getenv("NOVA_RIFF_SHM_NAME");
  if (env_name && env_name[0] == '/' && env_name[1] != '\0') {
    return env_name;
  }
  return nova_riff_clap::kShmDefaultPath;
}

// ---------------------------------------------------------------------------
// Dependency-free RFC 8259 minimal JSON scanner / string codec for IPC
// ---------------------------------------------------------------------------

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

int hexVal(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

void appendUtf8(std::string& out, uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0x10FFFFu) {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}

bool parseJsonString(std::string_view s, size_t& i, std::string& out) {
  out.clear();
  if (i >= s.size() || s[i] != '"') {
    return false;
  }
  ++i;
  while (i < s.size()) {
    const char c = s[i++];
    if (c == '"') {
      return true;
    }
    if (c == '\\') {
      if (i >= s.size()) return false;
      const char esc = s[i++];
      switch (esc) {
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
          uint32_t code = 0;
          for (int k = 0; k < 4; ++k) {
            const int hv = hexVal(s[i + static_cast<size_t>(k)]);
            if (hv < 0) return false;
            code = (code << 4) | static_cast<uint32_t>(hv);
          }
          i += 4;
          if (code >= 0xD800u && code <= 0xDBFFu && i + 6 <= s.size() &&
              s[i] == '\\' && s[i + 1] == 'u') {
            uint32_t low = 0;
            bool ok_low = true;
            for (int k = 0; k < 4; ++k) {
              const int hv = hexVal(s[i + 2 + static_cast<size_t>(k)]);
              if (hv < 0) {
                ok_low = false;
                break;
              }
              low = (low << 4) | static_cast<uint32_t>(hv);
            }
            if (ok_low && low >= 0xDC00u && low <= 0xDFFFu) {
              i += 6;
              code = 0x10000u + (((code - 0xD800u) << 10) | (low - 0xDC00u));
            }
          }
          appendUtf8(out, code);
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

bool scanJsonValue(std::string_view s, size_t& i, std::string_view& raw_out) {
  skipWs(s, i);
  if (i >= s.size()) return false;
  const size_t start = i;
  const char c = s[i];
  if (c == '"') {
    std::string dummy;
    if (!parseJsonString(s, i, dummy)) return false;
    raw_out = s.substr(start, i - start);
    return true;
  }
  if (c == '{' || c == '[') {
    std::vector<char> stack;
    stack.reserve(16);
    stack.push_back(c == '{' ? '}' : ']');
    ++i;
    while (i < s.size() && !stack.empty()) {
      const char ch = s[i];
      if (ch == '"') {
        std::string dummy;
        if (!parseJsonString(s, i, dummy)) return false;
        continue;
      }
      if (ch == '{') {
        stack.push_back('}');
      } else if (ch == '[') {
        stack.push_back(']');
      } else if (ch == '}' || ch == ']') {
        if (stack.back() != ch) return false;
        stack.pop_back();
      }
      ++i;
    }
    if (!stack.empty()) return false;
    raw_out = s.substr(start, i - start);
    return true;
  }
  while (i < s.size()) {
    const char ch = s[i];
    if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' ||
        ch == '\n') {
      break;
    }
    ++i;
  }
  if (i == start) return false;
  raw_out = s.substr(start, i - start);
  return true;
}

struct IpcParsedRequest {
  bool valid = false;
  std::string cmd;
  bool has_chart_field = false;
  std::string_view chart_raw;
  bool has_audits_field = false;
  std::string_view audits_raw;
  bool has_track_name = false;
  std::string track_name;
  bool has_beat_pos = false;
  double beat_pos = 0.0;
  bool has_loop_dur = false;
  double loop_dur = 16.0;
  bool has_tempo = false;
  double tempo = 120.0;
  bool has_enabled = false;
  bool enabled = true;
};

IpcParsedRequest parseIpcRequest(std::string_view line) {
  IpcParsedRequest req;
  size_t i = 0;
  skipWs(line, i);
  if (i >= line.size() || line[i] != '{') {
    return req;
  }
  ++i;
  skipWs(line, i);
  if (i < line.size() && line[i] == '}') {
    req.valid = true;
    return req;
  }
  while (i < line.size()) {
    skipWs(line, i);
    std::string key;
    if (!parseJsonString(line, i, key)) {
      return req;
    }
    skipWs(line, i);
    if (i >= line.size() || line[i] != ':') {
      return req;
    }
    ++i;
    std::string_view val_raw;
    if (!scanJsonValue(line, i, val_raw)) {
      return req;
    }
    if (key == "cmd" && !val_raw.empty() && val_raw.front() == '"') {
      size_t p = 0;
      parseJsonString(val_raw, p, req.cmd);
    } else if (key == "chart") {
      req.has_chart_field = true;
      req.chart_raw = val_raw;
    } else if (key == "overlays" || key == "audits") {
      req.has_audits_field = true;
      req.audits_raw = val_raw;
    } else if (key == "track_name" && !val_raw.empty() && val_raw.front() == '"') {
      size_t p = 0;
      if (parseJsonString(val_raw, p, req.track_name)) {
        req.has_track_name = true;
      }
    } else if (key == "position" || key == "start") {
      char* endp = nullptr;
      std::string tmp(val_raw);
      const double v = std::strtod(tmp.c_str(), &endp);
      if (endp && endp != tmp.c_str() && std::isfinite(v)) {
        req.has_beat_pos = true;
        req.beat_pos = v;
      }
    } else if (key == "duration" || key == "length") {
      char* endp = nullptr;
      std::string tmp(val_raw);
      const double v = std::strtod(tmp.c_str(), &endp);
      if (endp && endp != tmp.c_str() && std::isfinite(v) && v > 0.0) {
        req.has_loop_dur = true;
        req.loop_dur = v;
      }
    } else if (key == "tempo" || key == "bpm") {
      char* endp = nullptr;
      std::string tmp(val_raw);
      const double v = std::strtod(tmp.c_str(), &endp);
      if (endp && endp != tmp.c_str() && std::isfinite(v) && v >= 20.0 && v <= 400.0) {
        req.has_tempo = true;
        req.tempo = v;
      }
    } else if (key == "enabled") {
      if (val_raw == "true") {
        req.has_enabled = true;
        req.enabled = true;
      } else if (val_raw == "false") {
        req.has_enabled = true;
        req.enabled = false;
      }
    }
    skipWs(line, i);
    if (i < line.size() && line[i] == ',') {
      ++i;
      continue;
    }
    if (i < line.size() && line[i] == '}') {
      ++i;
      req.valid = true;
      return req;
    }
    return req;
  }
  return req;
}

std::string escapeJsonString(std::string_view sv) {
  std::string out;
  out.reserve(sv.size() + 8);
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
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  return out;
}

bool writeAllFd(int fd, std::string_view data) noexcept {
  const char* ptr = data.data();
  size_t rem = data.size();
  while (rem > 0) {
    const ssize_t n = ::send(fd, ptr, rem, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (n == 0) return false;
    ptr += n;
    rem -= static_cast<size_t>(n);
  }
  return true;
}

bool writeAllStream(const clap_ostream_t* stream, const void* src, size_t len) noexcept {
  if (!stream || !stream->write) return false;
  const auto* ptr = static_cast<const uint8_t*>(src);
  size_t rem = len;
  while (rem > 0) {
    const int64_t written = stream->write(stream, ptr, static_cast<uint64_t>(rem));
    if (written <= 0) {
      return false;
    }
    ptr += static_cast<size_t>(written);
    rem -= static_cast<size_t>(written);
  }
  return true;
}

bool readExactStream(const clap_istream_t* stream, void* dst, size_t len) noexcept {
  if (!stream || !stream->read) return false;
  auto* ptr = static_cast<uint8_t*>(dst);
  size_t rem = len;
  while (rem > 0) {
    const int64_t n = stream->read(stream, ptr, static_cast<uint64_t>(rem));
    if (n <= 0) {
      return false;
    }
    ptr += static_cast<size_t>(n);
    rem -= static_cast<size_t>(n);
  }
  return true;
}

void writeU32LE(uint8_t out[4], uint32_t v) noexcept {
  out[0] = static_cast<uint8_t>(v & 0xFFu);
  out[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  out[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  out[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

uint32_t readU32LE(const uint8_t in[4]) noexcept {
  return static_cast<uint32_t>(in[0]) |
         (static_cast<uint32_t>(in[1]) << 8) |
         (static_cast<uint32_t>(in[2]) << 16) |
         (static_cast<uint32_t>(in[3]) << 24);
}

// ---------------------------------------------------------------------------
// Detached highway UI launcher & lifecycle bridge for clap_plugin_gui_t
// ---------------------------------------------------------------------------

constexpr const char* kHighwayPidFile = "/tmp/nova-riff-app.pid";

pid_t findRunningHighwayPid() noexcept {
  FILE* fp = std::fopen(kHighwayPidFile, "r");
  if (!fp) return -1;
  long raw_pid = -1;
  const int n = std::fscanf(fp, "%ld", &raw_pid);
  std::fclose(fp);
  if (n != 1 || raw_pid <= 1) return -1;

  char comm_path[64];
  std::snprintf(comm_path, sizeof(comm_path), "/proc/%ld/comm", raw_pid);
  FILE* cfp = std::fopen(comm_path, "r");
  if (!cfp) return -1;
  char comm[64] = {};
  const bool ok = (std::fgets(comm, sizeof(comm), cfp) != nullptr);
  std::fclose(cfp);
  if (!ok || std::strstr(comm, "nova-riff") == nullptr) return -1;

  const pid_t pid = static_cast<pid_t>(raw_pid);
  return (::kill(pid, 0) == 0) ? pid : -1;
}

void closeDetachedHighwayApp() noexcept {
  const pid_t pid = findRunningHighwayPid();
  if (pid > 1) {
    (void)::kill(pid, SIGTERM);
  }
}

std::once_flag gMlockOnce;
bool gMlockAttemptedOk = false;

void tryLockAudioMemoryOnce() noexcept {
  std::call_once(gMlockOnce, []() {
    if (const char* dis = std::getenv("NOVA_DISABLE_MLOCK"); dis && std::strcmp(dis, "1") == 0) {
      return;
    }
    struct rlimit rl {};
    if (::getrlimit(RLIMIT_MEMLOCK, &rl) != 0) {
      return;
    }
    // Only lock pages when realtime memlock headroom is generous (>= 256 MiB or unlimited)
    constexpr rlim_t kMinMemlockBytes = 256u * 1024u * 1024u;
    if (rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur < kMinMemlockBytes) {
      return;
    }
    if (::mlockall(MCL_CURRENT | MCL_FUTURE) == 0) {
      gMlockAttemptedOk = true;
    }
  });
}

std::string resolveHighwayBinary() {
  const char* env_bin = std::getenv("NOVA_RIFF_APP_BIN");
  if (env_bin && env_bin[0] != '\0') return std::string(env_bin);

  const char* home = std::getenv("HOME");
  if (home && home[0] != '\0') {
    const std::string local_bin = std::string(home) + "/.local/bin/nova-riff-app";
    if (::access(local_bin.c_str(), X_OK) == 0) return local_bin;
  }

  Dl_info dli{};
  if (::dladdr(reinterpret_cast<const void*>(&resolveHighwayBinary), &dli) != 0 && dli.dli_fname) {
    std::string self_path(dli.dli_fname);
    const size_t slash = self_path.find_last_of('/');
    if (slash != std::string::npos) {
      const std::string dir = self_path.substr(0, slash);
      const std::string siblings[] = {
          dir + "/nova-riff-app",
          dir + "/../bin/nova-riff-app",
      };
      for (const auto& s : siblings) {
        if (::access(s.c_str(), X_OK) == 0) return s;
      }
    }
  }

  const char* sys_bins[] = {"/usr/local/bin/nova-riff-app", "/usr/bin/nova-riff-app"};
  for (const char* b : sys_bins) {
    if (::access(b, X_OK) == 0) return std::string(b);
  }
  return "nova-riff-app";
}

bool spawnDetachedHighwayApp() noexcept {
  // Never spawn duplicate floating highway windows if one is already open.
  if (findRunningHighwayPid() > 1) {
    return true;
  }

  const std::string prog_str = resolveHighwayBinary();
  const char* prog = prog_str.c_str();

  const pid_t pid = ::fork();
  if (pid < 0) {
    return false;
  }
  if (pid == 0) {
    (void)::setsid();
    const pid_t grandchild = ::fork();
    if (grandchild < 0) {
      _exit(1);
    }
    if (grandchild > 0) {
      _exit(0);
    }
    const int null_fd = ::open("/dev/null", O_RDWR);
    if (null_fd >= 0) {
      (void)::dup2(null_fd, STDIN_FILENO);
      (void)::dup2(null_fd, STDOUT_FILENO);
      (void)::dup2(null_fd, STDERR_FILENO);
      if (null_fd > STDERR_FILENO) {
        ::close(null_fd);
      }
    }
    char* const argv[] = {const_cast<char*>(prog), nullptr};
    ::execvp(prog, argv);
    _exit(127);
  }

  int status = 0;
  while (::waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) break;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Plugin instance state
// ---------------------------------------------------------------------------

enum PortConfigId : clap_id {
  kPortConfigStereo = 0,
  kPortConfigMono = 1,
};

enum ParamId : clap_id {
  kParamInstrumentMode = 100,
  kParamMidiOutEnable = 101,
  kParamMidiSensitivity = 102,
  kParamPitchBendRange = 103,
  kParamDiResetPeak = 104,
  kParamBypass = 105,
  kParamRepeaterSpeedPct = 106,
  kParamWaitForNote = 107,
  kParamSlapTriggerMode = 108,
  kParamHyperpopCtrl = 109,
};

constexpr uint32_t kParamCount = 10u;

enum TransportReqKind : uint8_t {
  kTrNone = 0,
  kTrTogglePlay = 1,
  kTrJump = 2,
  kTrLoopRegion = 3,
  kTrTempo = 4,
  kTrEnableLoop = 5,
};

struct PendingTransportReq {
  TransportReqKind kind = kTrNone;
  double a = 0.0;
  double b = 0.0;
  bool flag = false;
};

struct DiMidiTracker {
  bool note_active = false;
  int16_t active_key = -1;
  int32_t next_note_id = 1;
  int32_t active_note_id = -1;
  bool slap_note_active = false;
  int32_t slap_note_id = -1;
  uint32_t slap_hold_remaining = 0;
  bool harmonic_note_active = false;
  int16_t harmonic_key = -1;
  int32_t harmonic_note_id = -1;

  void reset() noexcept {
    note_active = false;
    active_key = -1;
    active_note_id = -1;
    slap_note_active = false;
    slap_note_id = -1;
    slap_hold_remaining = 0;
    harmonic_note_active = false;
    harmonic_key = -1;
    harmonic_note_id = -1;
  }
};

struct NovaRiffClapPlugin {
  clap_plugin_t plugin{};
  const clap_host_t* host = nullptr;
  const clap_host_state_t* host_state = nullptr;
  const clap_host_gui_t* host_gui = nullptr;
  const clap_host_track_info_t* host_track_info = nullptr;
  const clap_host_params_t* host_params = nullptr;
  const clap_host_transport_control_t* host_transport = nullptr;

  uint32_t instance_index = 0;
  uint32_t pid = 0;
  uint32_t channels = 2; // configurable 1ch mono or 2ch stereo via audio-ports-config
  uint32_t sample_rate = 48000;
  uint32_t max_frames = 512;
  int64_t running_sample_pos = 0;

  NovaRiffShm* shm = nullptr;

  // Off-RT state guarded by state_mutex (NEVER touched on audio thread)
  std::mutex state_mutex;
  std::string chart_json;
  std::string audits_json;
  std::string track_name;
  std::string project_name;
  std::string project_id;
  std::string socket_path;
  std::vector<PendingTransportReq> pending_transport;
  uint64_t local_chart_seq = 0;
  uint64_t local_audit_gen = 0;

  // Lock-free atomic CLAP parameters (safe across main & RT audio threads)
  std::array<std::atomic<double>, kParamCount> params{{
      std::atomic<double>{0.0},   // kParamInstrumentMode: 0=Guitar, 1=Bass
      std::atomic<double>{0.0},   // kParamMidiOutEnable: 0=Off, 1=On
      std::atomic<double>{0.5},   // kParamMidiSensitivity: 0..1
      std::atomic<double>{2.0},   // kParamPitchBendRange: 1..48 semitones
      std::atomic<double>{0.0},   // kParamDiResetPeak: momentary 0/1
      std::atomic<double>{0.0},   // kParamBypass: 0=Active, 1=Bypass
      std::atomic<double>{100.0}, // kParamRepeaterSpeedPct: 25..125%
      std::atomic<double>{0.0},   // kParamWaitForNote: 0=Off, 1=On
      std::atomic<double>{0.0},   // kParamSlapTriggerMode: 0=Note Trigger, 1=MIDI CC
      std::atomic<double>{1.0},   // kParamHyperpopCtrl: 0=Off, 1=On
  }};

  // Strictly RT audio-thread owned live DI telemetry & MPE/MIDI emitter (zero locks, zero allocs)
  nova_riff::LiveDiState live_di_state{};
  nova_riff::ArticulationClassifier art_classifier{};
  DiMidiTracker midi_tracker{};
  std::atomic<bool> reset_di_peak_req{false};

  std::atomic<bool> dirty_pending{false};
  std::atomic<bool> transport_pending{false};

  // Off-RT AF_UNIX IPC server
  int server_fd = -1;
  int wake_efd = -1;
  std::atomic<bool> ipc_running{false};
  std::thread ipc_thread;

  // Optional floating GUI state
  bool gui_created = false;
  uint32_t gui_width = 1440;
  uint32_t gui_height = 900;

  bool mapSharedMemory() noexcept {
    if (shm) return true;
    const char* shm_name = resolveShmPath();
    const int fd = ::shm_open(shm_name, O_CREAT | O_RDWR, 0666);
    if (fd < 0) {
      return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) == 0 &&
        static_cast<size_t>(st.st_size) < sizeof(NovaRiffShm)) {
      if (::ftruncate(fd, static_cast<off_t>(sizeof(NovaRiffShm))) != 0) {
        ::close(fd);
        return false;
      }
    }
    void* ptr = ::mmap(nullptr, sizeof(NovaRiffShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (ptr == MAP_FAILED || !ptr) {
      return false;
    }
    shm = static_cast<NovaRiffShm*>(ptr);
    if (shm->magic.load(std::memory_order_acquire) != kNovaRiffMagic ||
        shm->version.load(std::memory_order_acquire) != kNovaRiffVersion) {
      shm->version.store(kNovaRiffVersion, std::memory_order_release);
      shm->magic.store(kNovaRiffMagic, std::memory_order_release);
    }
    return true;
  }

  void unmapSharedMemory() noexcept {
    if (!shm) return;
    if (shm->writer_pid.load(std::memory_order_relaxed) == pid) {
      shm->flags.fetch_and(~(kFlagTapActive | kFlagIsPlaying), std::memory_order_release);
    }
    ::munmap(shm, sizeof(NovaRiffShm));
    shm = nullptr;
  }

  void refreshTrackInfoFromHost(bool allow_port_adapt) {
    if (!host || !host_track_info || !host_track_info->get) return;
    clap_track_info_t info{};
    if (!host_track_info->get(host, &info)) return;

    if (allow_port_adapt && (info.flags & CLAP_TRACK_INFO_HAS_AUDIO_CHANNEL) != 0ULL) {
      if (info.audio_channel_count == 1) {
        channels = 1;
      } else if (info.audio_channel_count >= 2) {
        channels = 2;
      }
    }

    if ((info.flags & CLAP_TRACK_INFO_HAS_TRACK_NAME) != 0ULL && info.name[0] != '\0') {
      info.name[sizeof(info.name) - 1] = '\0';
      std::string new_name(info.name);
      if (new_name.size() >= 128) {
        new_name.resize(127);
      }
      std::lock_guard<std::mutex> lock(state_mutex);
      if (track_name != new_name) {
        track_name = std::move(new_name);
        publishToShmLocked(/*publish_chart=*/false);
      }
    }
  }

  // Must be called with state_mutex locked (strictly OFF the RT audio thread).
  uint64_t publishToShmLocked(bool publish_chart) noexcept {
    if (!shm) {
      if (publish_chart) {
        local_chart_seq += 2;
      }
      return local_chart_seq;
    }

    shm->version.store(kNovaRiffVersion, std::memory_order_relaxed);
    shm->magic.store(kNovaRiffMagic, std::memory_order_release);

    const uint64_t prev_seq = shm->chart_seq.load(std::memory_order_relaxed);
    const uint64_t odd_seq = (prev_seq & ~1ULL) + 1ULL;
    shm->chart_seq.store(odd_seq, std::memory_order_release);

    std::memset(shm->ipc_sock_path, 0, sizeof(shm->ipc_sock_path));
    if (!socket_path.empty()) {
      const size_t n = std::min(socket_path.size(), sizeof(shm->ipc_sock_path) - 1);
      std::memcpy(shm->ipc_sock_path, socket_path.data(), n);
    }

    if (!track_name.empty()) {
      std::memset(shm->track_name, 0, sizeof(shm->track_name));
      const size_t n = std::min(track_name.size(), sizeof(shm->track_name) - 1);
      std::memcpy(shm->track_name, track_name.data(), n);
    }

    if (publish_chart) {
      if (!chart_json.empty() && chart_json.size() < kNovaRiffMaxChartBytes) {
        std::memcpy(shm->chart_json, chart_json.data(), chart_json.size());
        shm->chart_json[chart_json.size()] = '\0';
        shm->chart_len.store(static_cast<uint32_t>(chart_json.size()), std::memory_order_release);
        shm->flags.fetch_or(kFlagHasChart, std::memory_order_release);
      } else {
        shm->chart_json[0] = '\0';
        shm->chart_len.store(0u, std::memory_order_release);
        shm->flags.fetch_and(~kFlagHasChart, std::memory_order_release);
      }
    }

    const uint64_t even_seq = odd_seq + 1ULL;
    shm->chart_seq.store(even_seq, std::memory_order_release);
    local_chart_seq = even_seq;
    return even_seq;
  }

  // Must be called with state_mutex locked (strictly OFF the RT audio thread).
  uint64_t publishAuditsToShmLocked() noexcept {
    ++local_audit_gen;
    if (!shm) {
      return local_audit_gen;
    }

    shm->version.store(kNovaRiffVersion, std::memory_order_relaxed);
    shm->magic.store(kNovaRiffMagic, std::memory_order_release);

    const uint64_t prev_seq = shm->audit_seq.load(std::memory_order_relaxed);
    const uint64_t odd_seq = (prev_seq & ~1ULL) + 1ULL;
    shm->audit_seq.store(odd_seq, std::memory_order_release);

    if (!audits_json.empty() && audits_json.size() < kNovaRiffMaxAuditBytes) {
      std::memcpy(shm->audit_json, audits_json.data(), audits_json.size());
      shm->audit_json[audits_json.size()] = '\0';
      shm->audit_len.store(static_cast<uint32_t>(audits_json.size()), std::memory_order_release);
      shm->flags.fetch_or(kFlagHasAudits, std::memory_order_release);
    } else {
      shm->audit_json[0] = '\0';
      shm->audit_len.store(0u, std::memory_order_release);
      shm->flags.fetch_and(~kFlagHasAudits, std::memory_order_release);
    }

    const uint64_t next_gen = shm->audit_generation.load(std::memory_order_relaxed) + 1ULL;
    shm->audit_generation.store(next_gen, std::memory_order_release);
    shm->audit_seq.store(odd_seq + 1ULL, std::memory_order_release);
    local_audit_gen = next_gen;
    return next_gen;
  }

  void startIpcServer() {
    if (ipc_running.exchange(true)) return;

    char sock_buf[108];
    std::snprintf(sock_buf,
                  sizeof(sock_buf),
                  "/tmp/novariff-clap-%u-%u.sock",
                  pid,
                  instance_index);
    socket_path = sock_buf;
    ::unlink(socket_path.c_str());

    server_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (server_fd < 0) {
      ipc_running.store(false);
      return;
    }

    const int fl = ::fcntl(server_fd, F_GETFL, 0);
    if (fl >= 0) {
      (void)::fcntl(server_fd, F_SETFL, fl | O_NONBLOCK);
    }

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, socket_path.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(server_fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        ::listen(server_fd, 8) < 0) {
      ::close(server_fd);
      server_fd = -1;
      ::unlink(socket_path.c_str());
      ipc_running.store(false);
      return;
    }

    wake_efd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

    {
      std::lock_guard<std::mutex> lock(state_mutex);
      publishToShmLocked(/*publish_chart=*/!chart_json.empty());
      if (!audits_json.empty()) {
        publishAuditsToShmLocked();
      }
    }

    ipc_thread = std::thread([this]() { ipcLoop(); });
  }

  void stopIpcServer() noexcept {
    if (!ipc_running.exchange(false)) return;

    if (wake_efd >= 0) {
      const uint64_t one = 1;
      (void)::write(wake_efd, &one, sizeof(one));
    }
    if (ipc_thread.joinable()) {
      ipc_thread.join();
    }
    if (server_fd >= 0) {
      ::close(server_fd);
      server_fd = -1;
    }
    if (wake_efd >= 0) {
      ::close(wake_efd);
      wake_efd = -1;
    }
    if (!socket_path.empty()) {
      ::unlink(socket_path.c_str());
    }
  }

  std::string handleIpcLine(std::string_view line) {
    const IpcParsedRequest req = parseIpcRequest(line);
    if (!req.valid || req.cmd.empty()) {
      return "{\"ok\":false,\"error\":\"invalid_json_or_missing_cmd\"}\n";
    }

    if (req.cmd == "ping") {
      return std::string("{\"ok\":true,\"pong\":true,\"plugin_format\":\"clap\",\"plugin_id\":\"") +
             nova_riff_clap::kPluginId + "\"}\n";
    }

    if (req.cmd == "get_info") {
      std::lock_guard<std::mutex> lock(state_mutex);
      const bool has_chart = !chart_json.empty();
      const size_t nbytes = chart_json.size();
      const bool has_audits = !audits_json.empty();
      const size_t abytes = audits_json.size();
      const uint64_t agen =
          shm ? shm->audit_generation.load(std::memory_order_acquire) : local_audit_gen;
      return std::string("{\"ok\":true,\"plugin_format\":\"clap\",\"plugin_id\":\"") +
             nova_riff_clap::kPluginId +
             "\",\"has_riff_chart\":" + (has_chart ? "true" : "false") +
             ",\"riff_chart_bytes\":" + std::to_string(nbytes) +
             ",\"has_riff_audits\":" + (has_audits ? "true" : "false") +
             ",\"riff_audits_bytes\":" + std::to_string(abytes) +
             ",\"audit_generation\":" + std::to_string(agen) +
             ",\"track_name\":\"" + escapeJsonString(track_name) +
             "\",\"project_name\":\"" + escapeJsonString(project_name) +
             "\",\"project_id\":\"" + escapeJsonString(project_id) +
             "\",\"mlock_ok\":" + (gMlockAttemptedOk ? "true" : "false") +
             ",\"sock\":\"" + escapeJsonString(socket_path) + "\"}\n";
    }

    if (req.cmd == "get_riff_chart") {
      std::lock_guard<std::mutex> lock(state_mutex);
      const bool has_chart = !chart_json.empty();
      const uint64_t cseq =
          shm ? shm->chart_seq.load(std::memory_order_acquire) : local_chart_seq;
      std::string resp = "{\"ok\":true,\"has_chart\":";
      resp += (has_chart ? "true" : "false");
      resp += ",\"chart_seq\":" + std::to_string(cseq) + ",\"chart\":";
      if (!has_chart) {
        resp += "null";
      } else {
        size_t p = 0;
        skipWs(chart_json, p);
        if (p < chart_json.size() && (chart_json[p] == '{' || chart_json[p] == '[')) {
          resp += chart_json;
        } else {
          resp += "\"" + escapeJsonString(chart_json) + "\"";
        }
      }
      resp += "}\n";
      return resp;
    }

    if (req.cmd == "set_riff_chart") {
      if (!req.has_chart_field) {
        return "{\"ok\":false,\"error\":\"missing_chart_field\"}\n";
      }
      std::string extracted;
      if (req.chart_raw == "null") {
        extracted.clear();
      } else if (!req.chart_raw.empty() && req.chart_raw.front() == '"') {
        size_t p = 0;
        if (!parseJsonString(req.chart_raw, p, extracted)) {
          return "{\"ok\":false,\"error\":\"invalid_chart_string\"}\n";
        }
      } else if (!req.chart_raw.empty() &&
                 (req.chart_raw.front() == '{' || req.chart_raw.front() == '[')) {
        extracted.assign(req.chart_raw.data(), req.chart_raw.size());
      } else {
        return "{\"ok\":false,\"error\":\"chart_must_be_object_or_string_or_null\"}\n";
      }

      if (extracted.size() >= kNovaRiffMaxChartBytes) {
        return "{\"ok\":false,\"error\":\"chart_exceeds_max_262144_bytes\"}\n";
      }

      uint64_t new_seq = 0;
      bool has_chart = false;
      size_t nbytes = 0;
      {
        std::lock_guard<std::mutex> lock(state_mutex);
        chart_json = std::move(extracted);
        has_chart = !chart_json.empty();
        nbytes = chart_json.size();
        new_seq = publishToShmLocked(/*publish_chart=*/true);
      }

      dirty_pending.store(true, std::memory_order_release);
      if (host && host->request_callback) {
        host->request_callback(host);
      }

      return std::string("{\"ok\":true,\"has_chart\":") + (has_chart ? "true" : "false") +
             ",\"riff_chart_bytes\":" + std::to_string(nbytes) +
             ",\"chart_seq\":" + std::to_string(new_seq) + "}\n";
    }

    if (req.cmd == "set_track_meta") {
      std::string current_track;
      {
        std::lock_guard<std::mutex> lock(state_mutex);
        if (req.has_track_name) {
          if (req.track_name.size() >= 128) {
            track_name = req.track_name.substr(0, 127);
          } else {
            track_name = req.track_name;
          }
          if (shm && req.track_name.empty()) {
            std::memset(shm->track_name, 0, sizeof(shm->track_name));
          }
          publishToShmLocked(/*publish_chart=*/false);
        }
        current_track = track_name;
      }
      return std::string("{\"ok\":true,\"track_name\":\"") + escapeJsonString(current_track) +
             "\"}\n";
    }

    if (req.cmd == "get_riff_audits") {
      std::lock_guard<std::mutex> lock(state_mutex);
      const bool has_audits = !audits_json.empty();
      const uint64_t agen =
          shm ? shm->audit_generation.load(std::memory_order_acquire) : local_audit_gen;
      std::string payload = "[]";
      if (has_audits) {
        size_t p = 0;
        skipWs(audits_json, p);
        if (p < audits_json.size() && (audits_json[p] == '[' || audits_json[p] == '{')) {
          payload = audits_json;
        } else {
          payload = "\"" + escapeJsonString(audits_json) + "\"";
        }
      }
      std::string resp = "{\"ok\":true,\"has_audits\":";
      resp += (has_audits ? "true" : "false");
      resp += ",\"audit_generation\":" + std::to_string(agen);
      resp += ",\"overlays\":" + payload + ",\"audits\":" + payload + "}\n";
      return resp;
    }

    if (req.cmd == "set_riff_audits") {
      if (!req.has_audits_field) {
        return "{\"ok\":false,\"error\":\"missing_overlays_or_audits_field\"}\n";
      }
      std::string extracted;
      if (req.audits_raw == "null") {
        extracted.clear();
      } else if (!req.audits_raw.empty() && req.audits_raw.front() == '"') {
        size_t p = 0;
        if (!parseJsonString(req.audits_raw, p, extracted)) {
          return "{\"ok\":false,\"error\":\"invalid_audits_string\"}\n";
        }
      } else if (!req.audits_raw.empty() &&
                 (req.audits_raw.front() == '[' || req.audits_raw.front() == '{')) {
        extracted.assign(req.audits_raw.data(), req.audits_raw.size());
      } else {
        return "{\"ok\":false,\"error\":\"audits_must_be_array_or_object_or_string_or_null\"}\n";
      }

      if (extracted == "[]") {
        extracted.clear();
      }

      if (extracted.size() >= kNovaRiffMaxAuditBytes) {
        return "{\"ok\":false,\"error\":\"audits_exceed_max_65536_bytes\"}\n";
      }

      uint64_t new_gen = 0;
      bool has_audits = false;
      size_t abytes = 0;
      {
        std::lock_guard<std::mutex> lock(state_mutex);
        audits_json = std::move(extracted);
        has_audits = !audits_json.empty();
        abytes = audits_json.size();
        new_gen = publishAuditsToShmLocked();
      }

      dirty_pending.store(true, std::memory_order_release);
      if (host && host->request_callback) {
        host->request_callback(host);
      }

      return std::string("{\"ok\":true,\"has_audits\":") + (has_audits ? "true" : "false") +
             ",\"riff_audits_bytes\":" + std::to_string(abytes) +
             ",\"audit_generation\":" + std::to_string(new_gen) + "}\n";
    }

    if (req.cmd == "reset_di_peak") {
      reset_di_peak_req.store(true, std::memory_order_release);
      return "{\"ok\":true}\n";
    }

    // Native CLAP transport-control IPC bridge (drained safely on host main thread)
    auto enqueueTransport = [&](TransportReqKind k, double a = 0.0, double b = 0.0, bool flag = false) -> std::string {
      if (!host_transport) {
        return "{\"ok\":false,\"error\":\"host_transport_control_unavailable\"}\n";
      }
      {
        std::lock_guard<std::mutex> lock(state_mutex);
        pending_transport.push_back(PendingTransportReq{k, a, b, flag});
      }
      transport_pending.store(true, std::memory_order_release);
      if (host && host->request_callback) {
        host->request_callback(host);
      }
      return "{\"ok\":true,\"queued\":true}\n";
    };

    if (req.cmd == "transport_toggle_play") {
      return enqueueTransport(kTrTogglePlay);
    }
    if (req.cmd == "transport_jump" && req.has_beat_pos) {
      return enqueueTransport(kTrJump, req.beat_pos);
    }
    if (req.cmd == "transport_loop_region" && req.has_beat_pos && req.has_loop_dur) {
      return enqueueTransport(kTrLoopRegion, req.beat_pos, req.loop_dur);
    }
    if (req.cmd == "transport_tempo" && req.has_tempo) {
      return enqueueTransport(kTrTempo, req.tempo);
    }
    if (req.cmd == "transport_enable_loop" && req.has_enabled) {
      return enqueueTransport(kTrEnableLoop, 0.0, 0.0, req.enabled);
    }

    return "{\"ok\":false,\"error\":\"unknown_cmd\"}\n";
  }

  void handleClient(int client_fd) {
    struct timeval tv {};
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    (void)::setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)::setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string buf;
    buf.reserve(4096);
    char chunk[8192];

    while (ipc_running.load(std::memory_order_relaxed)) {
      const ssize_t n = ::recv(client_fd, chunk, sizeof(chunk), 0);
      if (n < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (n == 0) {
        if (!buf.empty()) {
          const std::string resp = handleIpcLine(buf);
          (void)writeAllFd(client_fd, resp);
        }
        break;
      }
      buf.append(chunk, static_cast<size_t>(n));
      if (buf.size() > kMaxIpcRequestBytes) {
        (void)writeAllFd(client_fd, "{\"ok\":false,\"error\":\"request_too_large\"}\n");
        break;
      }
      size_t nl = std::string::npos;
      while ((nl = buf.find('\n')) != std::string::npos) {
        std::string line = buf.substr(0, nl);
        buf.erase(0, nl + 1);
        size_t p = 0;
        skipWs(line, p);
        if (p == line.size()) continue;
        const std::string resp = handleIpcLine(line);
        if (!writeAllFd(client_fd, resp)) {
          return;
        }
      }
    }
  }

  void ipcLoop() {
    while (ipc_running.load(std::memory_order_relaxed)) {
      struct pollfd fds[2];
      nfds_t nfds = 0;
      fds[nfds].fd = server_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      ++nfds;

      if (wake_efd >= 0) {
        fds[nfds].fd = wake_efd;
        fds[nfds].events = POLLIN;
        fds[nfds].revents = 0;
        ++nfds;
      }

      const int rc = ::poll(fds, nfds, 200);
      if (rc < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (!ipc_running.load(std::memory_order_relaxed)) {
        break;
      }
      if ((fds[0].revents & POLLIN) != 0) {
        while (ipc_running.load(std::memory_order_relaxed)) {
          const int cfd = ::accept(server_fd, nullptr, nullptr);
          if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
          }
          handleClient(cfd);
          ::close(cfd);
        }
      }
    }
  }
};

NovaRiffClapPlugin* asSelf(const clap_plugin_t* plugin) noexcept {
  return plugin ? static_cast<NovaRiffClapPlugin*>(plugin->plugin_data) : nullptr;
}

// ---------------------------------------------------------------------------
// CLAP Extensions: Audio Ports, Audio Ports Config, Latency, State, GUI
// ---------------------------------------------------------------------------

uint32_t CLAP_ABI audioPortsCount(const clap_plugin_t* /*plugin*/, bool /*is_input*/) {
  return 1;
}

bool CLAP_ABI audioPortsGet(const clap_plugin_t* plugin,
                            uint32_t index,
                            bool is_input,
                            clap_audio_port_info_t* info) {
  auto* self = asSelf(plugin);
  if (!self || !info || index != 0) {
    return false;
  }
  std::memset(info, 0, sizeof(*info));
  info->id = 0;
  std::snprintf(info->name, sizeof(info->name), "%s", is_input ? "Main In" : "Main Out");
  info->flags = CLAP_AUDIO_PORT_IS_MAIN | CLAP_AUDIO_PORT_SUPPORTS_64BITS |
                CLAP_AUDIO_PORT_REQUIRES_COMMON_SAMPLE_SIZE;
  info->channel_count = self->channels;
  info->port_type = (self->channels == 1) ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
  info->in_place_pair = 0;
  return true;
}

const clap_plugin_audio_ports_t kExtAudioPorts = {
    audioPortsCount,
    audioPortsGet,
};

uint32_t CLAP_ABI audioPortsConfigCount(const clap_plugin_t* /*plugin*/) {
  return 2;
}

bool CLAP_ABI audioPortsConfigGet(const clap_plugin_t* /*plugin*/,
                                  uint32_t index,
                                  clap_audio_ports_config_t* config) {
  if (!config || index > 1) return false;
  std::memset(config, 0, sizeof(*config));
  if (index == 0) {
    config->id = kPortConfigStereo;
    std::snprintf(config->name, sizeof(config->name), "Stereo");
    config->input_port_count = 1;
    config->output_port_count = 1;
    config->has_main_input = true;
    config->main_input_channel_count = 2;
    config->main_input_port_type = CLAP_PORT_STEREO;
    config->has_main_output = true;
    config->main_output_channel_count = 2;
    config->main_output_port_type = CLAP_PORT_STEREO;
  } else {
    config->id = kPortConfigMono;
    std::snprintf(config->name, sizeof(config->name), "Mono");
    config->input_port_count = 1;
    config->output_port_count = 1;
    config->has_main_input = true;
    config->main_input_channel_count = 1;
    config->main_input_port_type = CLAP_PORT_MONO;
    config->has_main_output = true;
    config->main_output_channel_count = 1;
    config->main_output_port_type = CLAP_PORT_MONO;
  }
  return true;
}

bool CLAP_ABI audioPortsConfigSelect(const clap_plugin_t* plugin, clap_id config_id) {
  auto* self = asSelf(plugin);
  if (!self) return false;
  if (config_id == kPortConfigStereo) {
    self->channels = 2;
    return true;
  }
  if (config_id == kPortConfigMono) {
    self->channels = 1;
    return true;
  }
  return false;
}

const clap_plugin_audio_ports_config_t kExtAudioPortsConfig = {
    audioPortsConfigCount,
    audioPortsConfigGet,
    audioPortsConfigSelect,
};

uint32_t CLAP_ABI latencyGet(const clap_plugin_t* /*plugin*/) {
  return 0;
}

const clap_plugin_latency_t kExtLatency = {
    latencyGet,
};

bool CLAP_ABI stateSave(const clap_plugin_t* plugin, const clap_ostream_t* stream) {
  auto* self = asSelf(plugin);
  if (!self || !stream) return false;

  std::string snapshot;
  std::string audits_snapshot;
  {
    std::lock_guard<std::mutex> lock(self->state_mutex);
    snapshot = self->chart_json;
    audits_snapshot = self->audits_json;
  }

  if (snapshot.size() >= kNovaRiffMaxChartBytes ||
      audits_snapshot.size() >= kNovaRiffMaxAuditBytes) {
    return false;
  }

  // Keep NVRC v1 bit-identical when no audits are present; emit NVRC v2 when audits exist
  const bool has_audits = !audits_snapshot.empty();
  uint8_t header[9];
  std::memcpy(header, nova_riff_clap::kStateMagic, 4);
  header[4] = has_audits ? nova_riff_clap::kStateVersionV2 : nova_riff_clap::kStateVersion;
  writeU32LE(&header[5], static_cast<uint32_t>(snapshot.size()));

  if (!writeAllStream(stream, header, sizeof(header))) {
    return false;
  }
  if (!snapshot.empty()) {
    if (!writeAllStream(stream, snapshot.data(), snapshot.size())) {
      return false;
    }
  }
  if (has_audits) {
    uint8_t alen_buf[4];
    writeU32LE(alen_buf, static_cast<uint32_t>(audits_snapshot.size()));
    if (!writeAllStream(stream, alen_buf, sizeof(alen_buf))) {
      return false;
    }
    if (!writeAllStream(stream, audits_snapshot.data(), audits_snapshot.size())) {
      return false;
    }
  }
  return true;
}

bool CLAP_ABI stateLoad(const clap_plugin_t* plugin, const clap_istream_t* stream) {
  auto* self = asSelf(plugin);
  if (!self || !stream) return false;

  uint8_t header[9];
  if (!readExactStream(stream, header, sizeof(header))) {
    return false;
  }
  if (std::memcmp(header, nova_riff_clap::kStateMagic, 4) != 0) {
    return false;
  }
  const uint8_t ver = header[4];
  if (ver != nova_riff_clap::kStateVersion && ver != nova_riff_clap::kStateVersionV2) {
    return false;
  }
  const uint32_t byte_len = readU32LE(&header[5]);
  if (byte_len >= kNovaRiffMaxChartBytes) {
    return false;
  }

  std::string loaded;
  if (byte_len > 0) {
    loaded.resize(byte_len);
    if (!readExactStream(stream, loaded.data(), byte_len)) {
      return false;
    }
  }

  std::string loaded_audits;
  if (ver == nova_riff_clap::kStateVersionV2) {
    uint8_t alen_buf[4];
    if (!readExactStream(stream, alen_buf, sizeof(alen_buf))) {
      return false;
    }
    const uint32_t audit_len = readU32LE(alen_buf);
    if (audit_len >= kNovaRiffMaxAuditBytes) {
      return false;
    }
    if (audit_len > 0) {
      loaded_audits.resize(audit_len);
      if (!readExactStream(stream, loaded_audits.data(), audit_len)) {
        return false;
      }
    }
  }

  {
    std::lock_guard<std::mutex> lock(self->state_mutex);
    self->chart_json = std::move(loaded);
    self->audits_json = std::move(loaded_audits);
    self->publishToShmLocked(/*publish_chart=*/true);
    self->publishAuditsToShmLocked();
  }
  return true;
}

const clap_plugin_state_t kExtState = {
    stateSave,
    stateLoad,
};

bool CLAP_ABI guiIsApiSupported(const clap_plugin_t* /*plugin*/,
                                const char* api,
                                bool is_floating) {
  if (!is_floating) return false;
  if (!api || api[0] == '\0') return true;
  return std::strcmp(api, CLAP_WINDOW_API_X11) == 0 ||
         std::strcmp(api, CLAP_WINDOW_API_WAYLAND) == 0;
}

bool CLAP_ABI guiGetPreferredApi(const clap_plugin_t* /*plugin*/,
                                 const char** api,
                                 bool* is_floating) {
  if (!api || !is_floating) return false;
  *api = CLAP_WINDOW_API_X11;
  *is_floating = true;
  return true;
}

bool CLAP_ABI guiCreate(const clap_plugin_t* plugin, const char* api, bool is_floating) {
  auto* self = asSelf(plugin);
  if (!self || !guiIsApiSupported(plugin, api, is_floating)) return false;
  self->gui_created = true;
  return true;
}

void CLAP_ABI guiDestroy(const clap_plugin_t* plugin) {
  if (auto* self = asSelf(plugin)) {
    self->gui_created = false;
    closeDetachedHighwayApp();
  }
}

bool CLAP_ABI guiSetScale(const clap_plugin_t* /*plugin*/, double /*scale*/) {
  return false;
}

bool CLAP_ABI guiGetSize(const clap_plugin_t* plugin, uint32_t* width, uint32_t* height) {
  auto* self = asSelf(plugin);
  if (!self || !width || !height) return false;
  *width = self->gui_width;
  *height = self->gui_height;
  return true;
}

bool CLAP_ABI guiCanResize(const clap_plugin_t* /*plugin*/) {
  return true;
}

bool CLAP_ABI guiGetResizeHints(const clap_plugin_t* /*plugin*/, clap_gui_resize_hints_t* hints) {
  if (!hints) return false;
  hints->can_resize_horizontally = true;
  hints->can_resize_vertically = true;
  hints->preserve_aspect_ratio = false;
  hints->aspect_ratio_width = 16;
  hints->aspect_ratio_height = 10;
  return true;
}

bool CLAP_ABI guiAdjustSize(const clap_plugin_t* /*plugin*/,
                            uint32_t* width,
                            uint32_t* height) {
  if (!width || !height) return false;
  if (*width < 640) *width = 640;
  if (*height < 400) *height = 400;
  return true;
}

bool CLAP_ABI guiSetSize(const clap_plugin_t* plugin, uint32_t width, uint32_t height) {
  auto* self = asSelf(plugin);
  if (!self) return false;
  self->gui_width = width;
  self->gui_height = height;
  return true;
}

bool CLAP_ABI guiSetParent(const clap_plugin_t* /*plugin*/, const clap_window_t* /*window*/) {
  return false;
}

bool CLAP_ABI guiSetTransient(const clap_plugin_t* /*plugin*/, const clap_window_t* /*window*/) {
  return true;
}

void CLAP_ABI guiSuggestTitle(const clap_plugin_t* /*plugin*/, const char* /*title*/) {}

bool CLAP_ABI guiShow(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self || !self->gui_created) return false;
  return spawnDetachedHighwayApp();
}

bool CLAP_ABI guiHide(const clap_plugin_t* /*plugin*/) {
  closeDetachedHighwayApp();
  return true;
}

const clap_plugin_gui_t kExtGui = {
    guiIsApiSupported,
    guiGetPreferredApi,
    guiCreate,
    guiDestroy,
    guiSetScale,
    guiGetSize,
    guiCanResize,
    guiGetResizeHints,
    guiAdjustSize,
    guiSetSize,
    guiSetParent,
    guiSetTransient,
    guiSuggestTitle,
    guiShow,
    guiHide,
};

void CLAP_ABI trackInfoChanged(const clap_plugin_t* plugin) {
  if (auto* self = asSelf(plugin)) {
    self->refreshTrackInfoFromHost(/*allow_port_adapt=*/false);
  }
}

const clap_plugin_track_info_t kExtTrackInfo = {
    trackInfoChanged,
};

// ---------------------------------------------------------------------------
// CLAP Extensions: Params, Remote Controls, Note Ports (MIDI/MPE), Project Location
// ---------------------------------------------------------------------------

struct ParamSpec {
  clap_id id;
  clap_param_info_flags flags;
  const char* name;
  const char* module;
  double min_v;
  double max_v;
  double def_v;
};

constexpr std::array<ParamSpec, kParamCount> kParamSpecs = {{
    {kParamInstrumentMode,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM | CLAP_PARAM_IS_AUTOMATABLE,
     "Instrument Mode", "Setup", 0.0, 1.0, 0.0},
    {kParamMidiOutEnable,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_AUTOMATABLE,
     "DI MIDI/MPE Out", "MIDI", 0.0, 1.0, 0.0},
    {kParamMidiSensitivity,
     CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE,
     "Onset Sensitivity", "MIDI", 0.0, 1.0, 0.5},
    {kParamPitchBendRange,
     CLAP_PARAM_IS_AUTOMATABLE,
     "MPE Bend Range", "MIDI", 1.0, 48.0, 2.0},
    {kParamDiResetPeak,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_AUTOMATABLE,
     "Reset DI Peak", "DI", 0.0, 1.0, 0.0},
    {kParamBypass,
     CLAP_PARAM_IS_BYPASS | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_AUTOMATABLE,
     "Bypass", "General", 0.0, 1.0, 0.0},
    {kParamRepeaterSpeedPct,
     CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE,
     "Repeater Speed", "Practice", 25.0, 125.0, 100.0},
    {kParamWaitForNote,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_AUTOMATABLE,
     "Wait For Note", "Practice", 0.0, 1.0, 0.0},
    {kParamSlapTriggerMode,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM | CLAP_PARAM_IS_AUTOMATABLE,
     "Slap Trigger Mode", "MIDI", 0.0, 1.0, 0.0},
    {kParamHyperpopCtrl,
     CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_AUTOMATABLE,
     "Hyperpop Controller", "MIDI", 0.0, 1.0, 1.0},
}};

int paramIndexById(clap_id param_id) noexcept {
  for (uint32_t i = 0; i < kParamCount; ++i) {
    if (kParamSpecs[i].id == param_id) return static_cast<int>(i);
  }
  return -1;
}

double clampParamValue(int idx, double value) noexcept {
  const auto& sp = kParamSpecs[static_cast<size_t>(idx)];
  if (!std::isfinite(value)) return sp.def_v;
  double v = std::clamp(value, sp.min_v, sp.max_v);
  if ((sp.flags & CLAP_PARAM_IS_STEPPED) != 0u) {
    v = std::floor(v + 0.5);
  }
  return v;
}

void applyParamEventRT(NovaRiffClapPlugin* self, const clap_event_param_value_t* ev) noexcept {
  if (!self || !ev) return;
  const int idx = paramIndexById(ev->param_id);
  if (idx < 0) return;
  const double v = clampParamValue(idx, ev->value);
  self->params[static_cast<size_t>(idx)].store(v, std::memory_order_relaxed);
  if (ev->param_id == kParamDiResetPeak && v >= 0.5) {
    self->reset_di_peak_req.store(true, std::memory_order_release);
    self->params[static_cast<size_t>(idx)].store(0.0, std::memory_order_relaxed);
  }
}

void processParamInputEvents(NovaRiffClapPlugin* self, const clap_input_events_t* in_events) noexcept {
  if (!self || !in_events || !in_events->size || !in_events->get) return;
  const uint32_t n = in_events->size(in_events);
  for (uint32_t i = 0; i < n; ++i) {
    const clap_event_header_t* hdr = in_events->get(in_events, i);
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
    if (hdr->type == CLAP_EVENT_PARAM_VALUE && hdr->size >= sizeof(clap_event_param_value_t)) {
      applyParamEventRT(self, reinterpret_cast<const clap_event_param_value_t*>(hdr));
    }
  }
}

uint32_t CLAP_ABI paramsCount(const clap_plugin_t* /*plugin*/) {
  return kParamCount;
}

bool CLAP_ABI paramsGetInfo(const clap_plugin_t* /*plugin*/,
                            uint32_t param_index,
                            clap_param_info_t* param_info) {
  if (!param_info || param_index >= kParamCount) return false;
  const auto& sp = kParamSpecs[param_index];
  std::memset(param_info, 0, sizeof(*param_info));
  param_info->id = sp.id;
  param_info->flags = sp.flags;
  param_info->cookie = nullptr;
  std::snprintf(param_info->name, sizeof(param_info->name), "%s", sp.name);
  std::snprintf(param_info->module, sizeof(param_info->module), "%s", sp.module);
  param_info->min_value = sp.min_v;
  param_info->max_value = sp.max_v;
  param_info->default_value = sp.def_v;
  return true;
}

bool CLAP_ABI paramsGetValue(const clap_plugin_t* plugin, clap_id param_id, double* out_value) {
  auto* self = asSelf(plugin);
  if (!self || !out_value) return false;
  const int idx = paramIndexById(param_id);
  if (idx < 0) return false;
  *out_value = self->params[static_cast<size_t>(idx)].load(std::memory_order_relaxed);
  return true;
}

bool CLAP_ABI paramsValueToText(const clap_plugin_t* /*plugin*/,
                                clap_id param_id,
                                double value,
                                char* out_buffer,
                                uint32_t out_buffer_capacity) {
  if (!out_buffer || out_buffer_capacity == 0) return false;
  switch (param_id) {
    case kParamInstrumentMode:
      std::snprintf(out_buffer, out_buffer_capacity, "%s", value >= 0.5 ? "Bass" : "Guitar");
      return true;
    case kParamSlapTriggerMode:
      std::snprintf(out_buffer, out_buffer_capacity, "%s", value >= 0.5 ? "MIDI CC" : "Note Trigger");
      return true;
    case kParamMidiOutEnable:
    case kParamBypass:
    case kParamWaitForNote:
    case kParamHyperpopCtrl:
      std::snprintf(out_buffer, out_buffer_capacity, "%s", value >= 0.5 ? "On" : "Off");
      return true;
    case kParamDiResetPeak:
      std::snprintf(out_buffer, out_buffer_capacity, "%s", value >= 0.5 ? "Reset" : "Idle");
      return true;
    case kParamMidiSensitivity:
      std::snprintf(out_buffer, out_buffer_capacity, "%.0f%%", std::clamp(value, 0.0, 1.0) * 100.0);
      return true;
    case kParamPitchBendRange:
      std::snprintf(out_buffer, out_buffer_capacity, "%.1f st", std::clamp(value, 1.0, 48.0));
      return true;
    case kParamRepeaterSpeedPct:
      std::snprintf(out_buffer, out_buffer_capacity, "%.0f%%", std::clamp(value, 25.0, 125.0));
      return true;
    default:
      return false;
  }
}

bool CLAP_ABI paramsTextToValue(const clap_plugin_t* /*plugin*/,
                                clap_id param_id,
                                const char* param_value_text,
                                double* out_value) {
  if (!param_value_text || !out_value) return false;
  const int idx = paramIndexById(param_id);
  if (idx < 0) return false;
  std::string_view sv(param_value_text);
  if (param_id == kParamInstrumentMode) {
    if (sv == "Bass" || sv == "bass" || sv == "1") { *out_value = 1.0; return true; }
    if (sv == "Guitar" || sv == "guitar" || sv == "0") { *out_value = 0.0; return true; }
    return false;
  }
  if (param_id == kParamSlapTriggerMode) {
    if (sv == "MIDI CC" || sv == "cc" || sv == "CC" || sv == "1") { *out_value = 1.0; return true; }
    if (sv == "Note Trigger" || sv == "note" || sv == "Note" || sv == "0") { *out_value = 0.0; return true; }
    return false;
  }
  if (sv == "On" || sv == "on" || sv == "true" || sv == "Reset") {
    *out_value = 1.0;
    return true;
  }
  if (sv == "Off" || sv == "off" || sv == "false" || sv == "Idle") {
    *out_value = 0.0;
    return true;
  }
  char* endp = nullptr;
  const double parsed = std::strtod(param_value_text, &endp);
  if (!endp || endp == param_value_text || !std::isfinite(parsed)) return false;
  if (param_id == kParamMidiSensitivity && sv.find('%') != std::string_view::npos) {
    *out_value = clampParamValue(idx, parsed / 100.0);
  } else {
    *out_value = clampParamValue(idx, parsed);
  }
  return true;
}

void CLAP_ABI paramsFlush(const clap_plugin_t* plugin,
                          const clap_input_events_t* in,
                          const clap_output_events_t* /*out*/) {
  processParamInputEvents(asSelf(plugin), in);
}

const clap_plugin_params_t kExtParams = {
    paramsCount,
    paramsGetInfo,
    paramsGetValue,
    paramsValueToText,
    paramsTextToValue,
    paramsFlush,
};

uint32_t CLAP_ABI remoteControlsCount(const clap_plugin_t* /*plugin*/) {
  return 2u;
}

bool CLAP_ABI remoteControlsGet(const clap_plugin_t* /*plugin*/,
                                uint32_t page_index,
                                clap_remote_controls_page_t* page) {
  if (!page || page_index >= 2u) return false;
  std::memset(page, 0, sizeof(*page));
  std::snprintf(page->section_name, sizeof(page->section_name), "NOVA Riff");
  page->page_id = page_index;
  if (page_index == 0u) {
    std::snprintf(page->page_name, sizeof(page->page_name), "Main Controls");
    for (uint32_t i = 0; i < CLAP_REMOTE_CONTROLS_COUNT; ++i) {
      page->param_ids[i] = (i < 8u) ? kParamSpecs[i].id : CLAP_INVALID_ID;
    }
  } else {
    std::snprintf(page->page_name, sizeof(page->page_name), "Bass Hyperpop Ctrl");
    for (uint32_t i = 0; i < CLAP_REMOTE_CONTROLS_COUNT; ++i) {
      const uint32_t pidx = 8u + i;
      page->param_ids[i] = (pidx < kParamCount) ? kParamSpecs[pidx].id : CLAP_INVALID_ID;
    }
  }
  page->is_for_preset = false;
  return true;
}

const clap_plugin_remote_controls_t kExtRemoteControls = {
    remoteControlsCount,
    remoteControlsGet,
};

uint32_t CLAP_ABI notePortsCount(const clap_plugin_t* /*plugin*/, bool is_input) {
  return is_input ? 0u : 1u;
}

bool CLAP_ABI notePortsGet(const clap_plugin_t* /*plugin*/,
                           uint32_t index,
                           bool is_input,
                           clap_note_port_info_t* info) {
  if (!info || is_input || index != 0u) return false;
  std::memset(info, 0, sizeof(*info));
  info->id = 0u;
  info->supported_dialects =
      CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI_MPE | CLAP_NOTE_DIALECT_MIDI;
  info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
  std::snprintf(info->name, sizeof(info->name), "DI to MIDI/MPE");
  return true;
}

const clap_plugin_note_ports_t kExtNotePorts = {
    notePortsCount,
    notePortsGet,
};

void CLAP_ABI projectLocationSet(const clap_plugin_t* plugin,
                                 const clap_project_location_element_t* path,
                                 uint32_t num_elements) {
  auto* self = asSelf(plugin);
  if (!self || !path || num_elements == 0u) return;

  std::string new_proj_name;
  std::string new_proj_id;
  std::string new_track_name;

  for (uint32_t i = 0; i < num_elements; ++i) {
    const auto& el = path[i];
    if (el.kind == CLAP_PROJECT_LOCATION_PROJECT) {
      if (el.name[0] != '\0') new_proj_name = el.name;
      if (el.id[0] != '\0') new_proj_id = el.id;
    } else if (el.kind == CLAP_PROJECT_LOCATION_TRACK) {
      if (el.name[0] != '\0') new_track_name = el.name;
    }
  }

  std::lock_guard<std::mutex> lock(self->state_mutex);
  bool changed = false;
  if (!new_proj_name.empty()) self->project_name = std::move(new_proj_name);
  if (!new_proj_id.empty()) self->project_id = std::move(new_proj_id);
  if (!new_track_name.empty() && self->track_name != new_track_name) {
    if (new_track_name.size() >= 128) new_track_name.resize(127);
    self->track_name = std::move(new_track_name);
    changed = true;
  }
  if (changed) {
    self->publishToShmLocked(/*publish_chart=*/false);
  }
}

const clap_plugin_project_location_t kExtProjectLocation = {
    projectLocationSet,
};

inline void pushClapNote(const clap_output_events_t* out_events,
                         uint32_t sample_time,
                         uint16_t type,
                         int32_t note_id,
                         int16_t channel,
                         int16_t key,
                         double velocity) noexcept {
  clap_event_note_t ev{};
  ev.header.size = sizeof(ev);
  ev.header.time = sample_time;
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = type;
  ev.note_id = note_id;
  ev.port_index = 0;
  ev.channel = channel;
  ev.key = key;
  ev.velocity = std::clamp(velocity, 0.0, 1.0);
  (void)out_events->try_push(out_events, &ev.header);
}

inline void pushClapExpr(const clap_output_events_t* out_events,
                         uint32_t sample_time,
                         clap_note_expression expr_id,
                         int32_t note_id,
                         int16_t channel,
                         int16_t key,
                         double value) noexcept {
  clap_event_note_expression_t ev{};
  ev.header.size = sizeof(ev);
  ev.header.time = sample_time;
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = CLAP_EVENT_NOTE_EXPRESSION;
  ev.expression_id = expr_id;
  ev.note_id = note_id;
  ev.port_index = 0;
  ev.channel = channel;
  ev.key = key;
  ev.value = value;
  (void)out_events->try_push(out_events, &ev.header);
}

inline void pushClapMidi3(const clap_output_events_t* out_events,
                          uint32_t sample_time,
                          uint8_t status,
                          uint8_t d1,
                          uint8_t d2) noexcept {
  clap_event_midi_t ev{};
  ev.header.size = sizeof(ev);
  ev.header.time = sample_time;
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = CLAP_EVENT_MIDI;
  ev.port_index = 0;
  ev.data[0] = status;
  ev.data[1] = static_cast<uint8_t>(d1 & 0x7Fu);
  ev.data[2] = static_cast<uint8_t>(d2 & 0x7Fu);
  (void)out_events->try_push(out_events, &ev.header);
}

inline void pushClapPitchBend(const clap_output_events_t* out_events,
                              uint32_t sample_time,
                              uint8_t channel,
                              double tuning_st,
                              double bend_range_st) noexcept {
  const double safe_range = std::max(1.0, bend_range_st);
  const double norm = std::clamp(tuning_st / safe_range, -1.0, 1.0);
  const int pb14 = std::clamp(static_cast<int>(std::llround(8192.0 + norm * 8191.0)), 0, 16383);
  pushClapMidi3(out_events,
                sample_time,
                static_cast<uint8_t>(0xE0u | (channel & 0x0Fu)),
                static_cast<uint8_t>(pb14 & 0x7Fu),
                static_cast<uint8_t>((pb14 >> 7) & 0x7Fu));
}

// Strictly RT zero-alloc DI -> CLAP Note + Note Expression (MPE) + Hyperpop Bass Articulation emitter.
// Active ONLY when kParamMidiOutEnable >= 0.5 and plugin is not bypassed.
void emitDiMidiScaffoldingRT(NovaRiffClapPlugin* self,
                             const float* ch0,
                             uint32_t frames,
                             const clap_output_events_t* out_events) noexcept {
  if (!self || !ch0 || frames == 0u || !out_events || !out_events->try_push) return;
  const bool enabled = self->params[1].load(std::memory_order_relaxed) >= 0.5;
  const bool bypassed = self->params[5].load(std::memory_order_relaxed) >= 0.5;
  DiMidiTracker& mt = self->midi_tracker;

  auto allocNoteId = [&]() noexcept -> int32_t {
    const int32_t id = mt.next_note_id++;
    if (mt.next_note_id <= 0) mt.next_note_id = 1;
    return id;
  };

  if (!enabled || bypassed) {
    if (mt.note_active) {
      pushClapNote(out_events, 0u, CLAP_EVENT_NOTE_OFF, mt.active_note_id, 0, mt.active_key, 0.0);
    }
    if (mt.slap_note_active) {
      pushClapNote(out_events, 0u, CLAP_EVENT_NOTE_OFF, mt.slap_note_id, 9, 36, 0.0);
    }
    if (mt.harmonic_note_active) {
      pushClapNote(out_events, 0u, CLAP_EVENT_NOTE_OFF, mt.harmonic_note_id, 1, mt.harmonic_key, 0.0);
    }
    mt.reset();
    self->art_classifier.reset();
    return;
  }

  const bool is_bass = self->params[0].load(std::memory_order_relaxed) >= 0.5;
  const float sens = static_cast<float>(std::clamp(self->params[2].load(std::memory_order_relaxed), 0.0, 1.0));
  const double bend_range = std::clamp(self->params[3].load(std::memory_order_relaxed), 1.0, 48.0);
  const bool slap_cc_mode = self->params[8].load(std::memory_order_relaxed) >= 0.5;
  const bool hyperpop_on = self->params[9].load(std::memory_order_relaxed) >= 0.5;
  const uint32_t sr = std::max<uint32_t>(8000u, self->sample_rate);

  self->art_classifier.setInstrumentBass(is_bass);
  self->art_classifier.setSensitivity(sens);
  self->art_classifier.setBendRange(static_cast<float>(bend_range));

  // Auto-release active percussive slap trigger note after ~35 ms
  if (mt.slap_note_active) {
    if (mt.slap_hold_remaining <= frames) {
      pushClapNote(out_events, mt.slap_hold_remaining, CLAP_EVENT_NOTE_OFF, mt.slap_note_id, 9, 36, 0.0);
      mt.slap_note_active = false;
      mt.slap_note_id = -1;
      mt.slap_hold_remaining = 0;
    } else {
      mt.slap_hold_remaining -= frames;
    }
  }

  nova_riff::ArticulationBlockOutput art_out{};
  self->art_classifier.processBlock(ch0, frames, art_out);

  for (uint32_t k = 0; k < art_out.count; ++k) {
    const nova_riff::ArticulationEvent& ev = art_out.events[k];
    const uint32_t ts = std::min<uint32_t>(ev.sample_offset, frames - 1u);

    switch (ev.kind) {
      case nova_riff::ArticulationEventKind::NoteOn: {
        mt.active_key = ev.midi_key;
        mt.active_note_id = allocNoteId();
        mt.note_active = true;
        pushClapNote(out_events, ts, CLAP_EVENT_NOTE_ON, mt.active_note_id, 0, mt.active_key, ev.velocity);
        pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_PRESSURE, mt.active_note_id, 0, mt.active_key, ev.pressure);
        if (hyperpop_on) {
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_BRIGHTNESS, mt.active_note_id, 0, mt.active_key, ev.brightness);
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_EXPRESSION, mt.active_note_id, 0, mt.active_key, ev.expression);
        }
        break;
      }
      case nova_riff::ArticulationEventKind::NoteOff: {
        if (mt.note_active) {
          pushClapNote(out_events, ts, CLAP_EVENT_NOTE_OFF, mt.active_note_id, 0, mt.active_key, 0.0);
          mt.note_active = false;
          mt.active_key = -1;
          mt.active_note_id = -1;
        }
        if (mt.harmonic_note_active) {
          pushClapNote(out_events, ts, CLAP_EVENT_NOTE_OFF, mt.harmonic_note_id, 1, mt.harmonic_key, 0.0);
          mt.harmonic_note_active = false;
          mt.harmonic_key = -1;
          mt.harmonic_note_id = -1;
        }
        break;
      }
      case nova_riff::ArticulationEventKind::ArticulationTag: {
        if (!hyperpop_on) break;
        if (ev.articulation == nova_riff::Articulation::Slap) {
          if (slap_cc_mode) {
            const uint8_t cc_val = static_cast<uint8_t>(std::clamp(static_cast<int>(ev.velocity * 127.0f), 110, 127));
            pushClapMidi3(out_events, ts, 0xB0u, 20u, cc_val);
            if (mt.note_active) {
              pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_EXPRESSION, mt.active_note_id, 0, mt.active_key, 0.96);
            }
          } else {
            if (mt.slap_note_active) {
              pushClapNote(out_events, ts, CLAP_EVENT_NOTE_OFF, mt.slap_note_id, 9, 36, 0.0);
            }
            mt.slap_note_id = allocNoteId();
            mt.slap_note_active = true;
            mt.slap_hold_remaining = static_cast<uint32_t>(sr * 0.035f);
            pushClapNote(out_events, ts, CLAP_EVENT_NOTE_ON, mt.slap_note_id, 9, 36, std::max(0.92f, ev.velocity));
          }
        } else if (ev.articulation == nova_riff::Articulation::Pop) {
          if (mt.note_active) {
            pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_EXPRESSION, mt.active_note_id, 0, mt.active_key, 1.0);
            pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_BRIGHTNESS, mt.active_note_id, 0, mt.active_key, 0.98);
            pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_PRESSURE, mt.active_note_id, 0, mt.active_key, 0.96);
          }
          pushClapMidi3(out_events, ts, 0xB0u, 74u, 124u);
        } else if (ev.articulation == nova_riff::Articulation::PalmMute) {
          if (mt.note_active) {
            pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_BRIGHTNESS, mt.active_note_id, 0, mt.active_key, ev.brightness);
            pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_EXPRESSION, mt.active_note_id, 0, mt.active_key, ev.expression);
          }
          pushClapMidi3(out_events, ts, 0xB0u, 74u, 24u);
        } else if (ev.articulation == nova_riff::Articulation::NaturalHarmonic) {
          if (mt.harmonic_note_active) {
            pushClapNote(out_events, ts, CLAP_EVENT_NOTE_OFF, mt.harmonic_note_id, 1, mt.harmonic_key, 0.0);
          }
          mt.harmonic_key = static_cast<int16_t>(std::clamp<int>(ev.midi_key + 12, 60, 108));
          mt.harmonic_note_id = allocNoteId();
          mt.harmonic_note_active = true;
          pushClapNote(out_events, ts, CLAP_EVENT_NOTE_ON, mt.harmonic_note_id, 1, mt.harmonic_key, ev.velocity);
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_BRIGHTNESS, mt.harmonic_note_id, 1, mt.harmonic_key, 0.95);
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_VIBRATO, mt.harmonic_note_id, 1, mt.harmonic_key, 0.45);
        }
        break;
      }
      case nova_riff::ArticulationEventKind::SlideUpdate: {
        if (mt.note_active) {
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_TUNING, mt.active_note_id, 0, mt.active_key, ev.tuning_st);
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_BRIGHTNESS, mt.active_note_id, 0, mt.active_key, ev.brightness);
          pushClapExpr(out_events, ts, CLAP_NOTE_EXPRESSION_PRESSURE, mt.active_note_id, 0, mt.active_key, ev.pressure);
          pushClapPitchBend(out_events, ts, 0u, ev.tuning_st, bend_range);
        }
        break;
      }
      case nova_riff::ArticulationEventKind::None:
      default:
        break;
    }
  }
}

// ---------------------------------------------------------------------------
// Core CLAP Plugin Callbacks
// ---------------------------------------------------------------------------

bool CLAP_ABI pluginInit(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self) return false;

  if (self->host && self->host->get_extension) {
    self->host_state = static_cast<const clap_host_state_t*>(
        self->host->get_extension(self->host, CLAP_EXT_STATE));
    self->host_gui =
        static_cast<const clap_host_gui_t*>(self->host->get_extension(self->host, CLAP_EXT_GUI));
    self->host_track_info = static_cast<const clap_host_track_info_t*>(
        self->host->get_extension(self->host, CLAP_EXT_TRACK_INFO));
    if (!self->host_track_info) {
      self->host_track_info = static_cast<const clap_host_track_info_t*>(
          self->host->get_extension(self->host, CLAP_EXT_TRACK_INFO_COMPAT));
    }
    self->host_params = static_cast<const clap_host_params_t*>(
        self->host->get_extension(self->host, CLAP_EXT_PARAMS));
    self->host_transport = static_cast<const clap_host_transport_control_t*>(
        self->host->get_extension(self->host, CLAP_EXT_TRANSPORT_CONTROL));
  }

  (void)self->mapSharedMemory();
  self->refreshTrackInfoFromHost(/*allow_port_adapt=*/true);
  self->startIpcServer();
  return true;
}

void CLAP_ABI pluginDestroy(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self) return;
  self->stopIpcServer();
  self->unmapSharedMemory();
  delete self;
}

bool CLAP_ABI pluginActivate(const clap_plugin_t* plugin,
                             double sample_rate,
                             uint32_t /*min_frames_count*/,
                             uint32_t max_frames_count) {
  auto* self = asSelf(plugin);
  if (!self || sample_rate <= 0.0) return false;

  self->sample_rate = static_cast<uint32_t>(std::lround(sample_rate));
  self->max_frames = max_frames_count;
  self->running_sample_pos = 0;
  nova_riff::reset_live_di_state(self->live_di_state, sample_rate);
  self->art_classifier.init(sample_rate, self->params[0].load(std::memory_order_relaxed) >= 0.5);
  self->midi_tracker.reset();
  tryLockAudioMemoryOnce();

  if (NovaRiffShm* shm = self->shm) {
    shm->sample_rate.store(self->sample_rate, std::memory_order_relaxed);
    shm->block_size.store(max_frames_count, std::memory_order_relaxed);
    shm->writer_pid.store(self->pid, std::memory_order_relaxed);
    shm->di_peak_hold_dbfs.store(-120.0f, std::memory_order_relaxed);
    shm->di_hum_db.store(-120.0f, std::memory_order_relaxed);
    shm->di_clipped_count.store(0u, std::memory_order_relaxed);
    shm->di_flags.store(0u, std::memory_order_relaxed);
    shm->flags.fetch_or(kFlagTapActive, std::memory_order_release);
  }
  return true;
}

void CLAP_ABI pluginDeactivate(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self) return;
  if (NovaRiffShm* shm = self->shm) {
    if (shm->writer_pid.load(std::memory_order_relaxed) == self->pid) {
      shm->flags.fetch_and(~(kFlagTapActive | kFlagIsPlaying), std::memory_order_release);
      uint64_t s = shm->seq.load(std::memory_order_relaxed);
      if ((s & 1u) != 0u) ++s;
      shm->seq.store(s + 1u, std::memory_order_release);
      shm->updated_monotonic_ns = nowMonotonicNs();
      shm->seq.store(s + 2u, std::memory_order_release);
    }
  }
}

bool CLAP_ABI pluginStartProcessing(const clap_plugin_t* /*plugin*/) {
  return true;
}

void CLAP_ABI pluginStopProcessing(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self) return;
  if (NovaRiffShm* shm = self->shm) {
    if (shm->writer_pid.load(std::memory_order_relaxed) == self->pid) {
      shm->flags.fetch_and(~kFlagIsPlaying, std::memory_order_release);
      // Immediately publish fresh timestamp with kFlagIsPlaying cleared so NOVA Riff
      // halts playback on the very next frame rather than waiting for the 250ms stale timeout.
      uint64_t s = shm->seq.load(std::memory_order_relaxed);
      if ((s & 1u) != 0u) ++s;
      shm->seq.store(s + 1u, std::memory_order_release);
      shm->updated_monotonic_ns = nowMonotonicNs();
      shm->seq.store(s + 2u, std::memory_order_release);
    }
  }
}

void CLAP_ABI pluginReset(const clap_plugin_t* plugin) {
  if (auto* self = asSelf(plugin)) {
    self->running_sample_pos = 0;
    nova_riff::reset_live_di_state(self->live_di_state, static_cast<double>(self->sample_rate));
    self->art_classifier.reset();
    self->midi_tracker.reset();
  }
}

// Real-time audio thread: zero heap allocations, zero locks, zero syscalls!
clap_process_status CLAP_ABI pluginProcess(const clap_plugin_t* plugin,
                                           const clap_process_t* process) {
  auto* self = asSelf(plugin);
  if (!self || !process) {
    return CLAP_PROCESS_ERROR;
  }

  const uint32_t frames = process->frames_count;

  // Locate transport and process automation parameter events cleanly on RT thread
  const clap_event_transport_t* tr = process->transport;
  if (process->in_events && process->in_events->size && process->in_events->get) {
    const uint32_t nev = process->in_events->size(process->in_events);
    for (uint32_t e = 0; e < nev; ++e) {
      const clap_event_header_t* hdr = process->in_events->get(process->in_events, e);
      if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
      if (hdr->type == CLAP_EVENT_TRANSPORT &&
          hdr->size >= sizeof(clap_event_transport_t)) {
        tr = reinterpret_cast<const clap_event_transport_t*>(hdr);
      } else if (hdr->type == CLAP_EVENT_PARAM_VALUE &&
                 hdr->size >= sizeof(clap_event_param_value_t)) {
        applyParamEventRT(self, reinterpret_cast<const clap_event_param_value_t*>(hdr));
      }
    }
  }

  const bool has_in = (process->audio_inputs_count > 0 && process->audio_inputs != nullptr);
  const bool has_out = (process->audio_outputs_count > 0 && process->audio_outputs != nullptr);

  // 1. Capture raw channel-0 dry DI float samples + transport seqlock into /dev/shm/nova-riff-sync
  //    BEFORE touching output buffers (preserves exact input when host uses in-place buffers).
  if (NovaRiffShm* shm = self->shm) {
    float peak = 0.0f;
    if (frames > 0) {
      const uint64_t w = shm->write_count.load(std::memory_order_relaxed);
      if (has_in && process->audio_inputs[0].channel_count > 0) {
        const clap_audio_buffer_t& in = process->audio_inputs[0];
        const bool ch0_const = (in.constant_mask & 1ULL) != 0ULL;
        if (in.data32 && in.data32[0]) {
          const float* ch0 = in.data32[0];
          if (ch0_const) {
            const float s = ch0[0];
            peak = std::fabs(s);
            for (uint32_t i = 0; i < frames; ++i) {
              shm->di_ring[(w + i) & kNovaRiffRingMask] = s;
            }
          } else {
            for (uint32_t i = 0; i < frames; ++i) {
              const float s = ch0[i];
              const float a = std::fabs(s);
              if (a > peak) peak = a;
              shm->di_ring[(w + i) & kNovaRiffRingMask] = s;
            }
          }
        } else if (in.data64 && in.data64[0]) {
          const double* ch0 = in.data64[0];
          for (uint32_t i = 0; i < frames; ++i) {
            const float s = static_cast<float>(ch0[ch0_const ? 0 : i]);
            const float a = std::fabs(s);
            if (a > peak) peak = a;
            shm->di_ring[(w + i) & kNovaRiffRingMask] = s;
          }
        } else {
          for (uint32_t i = 0; i < frames; ++i) {
            shm->di_ring[(w + i) & kNovaRiffRingMask] = 0.0f;
          }
        }
      } else {
        for (uint32_t i = 0; i < frames; ++i) {
          shm->di_ring[(w + i) & kNovaRiffRingMask] = 0.0f;
        }
      }
      shm->write_count.store(w + frames, std::memory_order_release);
      shm->input_peak_bits.store(floatToBits(peak), std::memory_order_relaxed);

      // Lock-free zero-alloc live DI telemetry (peak hold, 60 Hz hum, clip counter, dull-DI flag)
      if (self->reset_di_peak_req.exchange(false, std::memory_order_acq_rel)) {
        nova_riff::reset_live_di_peak(self->live_di_state);
      }
      nova_riff::LiveDiFrameMetrics live_di{};
      if (has_in && process->audio_inputs[0].channel_count > 0 &&
          process->audio_inputs[0].data32 && process->audio_inputs[0].data32[0] &&
          (process->audio_inputs[0].constant_mask & 1ULL) == 0ULL) {
        live_di = nova_riff::analyze_live_di_frame(process->audio_inputs[0].data32[0],
                                                   frames,
                                                   static_cast<int>(self->sample_rate),
                                                   self->live_di_state);
      } else {
        float tmp_chunk[256];
        uint32_t offset = 0;
        while (offset < frames) {
          const uint32_t n = std::min<uint32_t>(256u, frames - offset);
          for (uint32_t i = 0; i < n; ++i) {
            tmp_chunk[i] = shm->di_ring[(w + offset + i) & kNovaRiffRingMask];
          }
          live_di = nova_riff::analyze_live_di_frame(tmp_chunk,
                                                     n,
                                                     static_cast<int>(self->sample_rate),
                                                     self->live_di_state);
          offset += n;
        }
      }
      shm->di_peak_hold_dbfs.store(live_di.peak_hold_dbfs, std::memory_order_relaxed);
      shm->di_hum_db.store(live_di.hum_60hz_db, std::memory_order_relaxed);
      shm->di_clipped_count.store(live_di.clipped_count, std::memory_order_relaxed);
      uint32_t dflags = 0u;
      if (live_di.dull_di_flag) dflags |= kDiFlagDull;
      if (live_di.clipped_count > 0u) dflags |= kDiFlagClipped;
      if (live_di.hum_60hz_db > -48.0f) dflags |= kDiFlagHum;
      shm->di_flags.store(dflags, std::memory_order_relaxed);
    }

    uint32_t audio_flags = kFlagTapActive;
    double ppq_pos = 0.0;
    double bpm = 120.0;
    double loop_start = 0.0;
    double loop_end = 0.0;

    if (tr) {
      constexpr double kInvBeatFactor = 1.0 / static_cast<double>(CLAP_BEATTIME_FACTOR);
      ppq_pos = static_cast<double>(tr->song_pos_beats) * kInvBeatFactor;
      bpm = (tr->tempo > 0.0) ? tr->tempo : 120.0;
      loop_start = static_cast<double>(tr->loop_start_beats) * kInvBeatFactor;
      loop_end = static_cast<double>(tr->loop_end_beats) * kInvBeatFactor;

      if ((tr->flags & CLAP_TRANSPORT_IS_PLAYING) != 0u) {
        audio_flags |= kFlagIsPlaying;
      }
      if ((tr->flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) != 0u) {
        audio_flags |= kFlagIsLooping;
      }
      if ((tr->flags & CLAP_TRANSPORT_IS_RECORDING) != 0u) {
        audio_flags |= kFlagIsRecording;
      }
    }

    // Update audio flags without clobbering kFlagHasChart owned by non-RT chart hydration
    uint32_t cur_flags = shm->flags.load(std::memory_order_relaxed);
    uint32_t desired_flags = 0;
    do {
      desired_flags = (cur_flags & ~kAudioFlagsMask) | audio_flags;
    } while (!shm->flags.compare_exchange_weak(
        cur_flags, desired_flags, std::memory_order_release, std::memory_order_relaxed));

    shm->sample_rate.store(self->sample_rate, std::memory_order_relaxed);
    shm->block_size.store(frames, std::memory_order_relaxed);
    shm->writer_pid.store(self->pid, std::memory_order_relaxed);

    const int64_t sample_pos =
        (process->steady_time >= 0) ? process->steady_time : self->running_sample_pos;
    const int64_t now_ns = nowMonotonicNs();

    // Cache Line 0 Transport Seqlock
    const uint64_t s0 = shm->seq.load(std::memory_order_relaxed);
    const uint64_t s_odd = (s0 & ~1ULL) + 1ULL;
    shm->seq.store(s_odd, std::memory_order_release);
    std::atomic_signal_fence(std::memory_order_acq_rel);

    shm->ppq_position = ppq_pos;
    shm->bpm = bpm;
    shm->ppq_loop_start = loop_start;
    shm->ppq_loop_end = loop_end;
    shm->host_sample_pos = sample_pos;
    shm->updated_monotonic_ns = now_ns;

    std::atomic_signal_fence(std::memory_order_acq_rel);
    shm->seq.store(s_odd + 1ULL, std::memory_order_release);

    shm->version.store(kNovaRiffVersion, std::memory_order_relaxed);
    shm->magic.store(kNovaRiffMagic, std::memory_order_release);
  }

  self->running_sample_pos += static_cast<int64_t>(frames);

  // Optional zero-jitter DI -> CLAP Note + Note Expression (MPE) emitter scaffolding
  if (frames > 0 && process->out_events) {
    if (has_in && process->audio_inputs[0].channel_count > 0 &&
        process->audio_inputs[0].data32 && process->audio_inputs[0].data32[0] &&
        (process->audio_inputs[0].constant_mask & 1ULL) == 0ULL) {
      emitDiMidiScaffoldingRT(self, process->audio_inputs[0].data32[0], frames, process->out_events);
    } else if (self->midi_tracker.note_active) {
      float z = 0.0f;
      emitDiMidiScaffoldingRT(self, &z, 1u, process->out_events);
    }
  }

  // 2. Bit-transparent zero-latency dry DI pass-through (exact 0.0 diff for stereo & mono)
  if (has_out && frames > 0) {
    clap_audio_buffer_t& out = process->audio_outputs[0];
    const uint32_t out_ch = out.channel_count;
    out.latency = 0;
    out.constant_mask = 0;

    if (has_in && process->audio_inputs[0].channel_count > 0) {
      const clap_audio_buffer_t& in = process->audio_inputs[0];
      const uint32_t in_ch = in.channel_count;

      if (out.data32 && in.data32) {
        for (uint32_t c = 0; c < out_ch; ++c) {
          float* dst = out.data32[c];
          if (!dst) continue;
          const uint32_t src_c = (c < in_ch) ? c : 0u;
          const float* src = in.data32[src_c];
          if (!src) {
            std::memset(dst, 0, static_cast<size_t>(frames) * sizeof(float));
            continue;
          }
          const bool src_const = (in.constant_mask & (1ULL << src_c)) != 0ULL;
          if (src_const) {
            const float v = src[0];
            for (uint32_t i = 0; i < frames; ++i) {
              dst[i] = v;
            }
          } else if (dst != src) {
            std::memcpy(dst, src, static_cast<size_t>(frames) * sizeof(float));
          }
        }
      } else if (out.data64 && in.data64) {
        for (uint32_t c = 0; c < out_ch; ++c) {
          double* dst = out.data64[c];
          if (!dst) continue;
          const uint32_t src_c = (c < in_ch) ? c : 0u;
          const double* src = in.data64[src_c];
          if (!src) {
            std::memset(dst, 0, static_cast<size_t>(frames) * sizeof(double));
            continue;
          }
          const bool src_const = (in.constant_mask & (1ULL << src_c)) != 0ULL;
          if (src_const) {
            const double v = src[0];
            for (uint32_t i = 0; i < frames; ++i) {
              dst[i] = v;
            }
          } else if (dst != src) {
            std::memcpy(dst, src, static_cast<size_t>(frames) * sizeof(double));
          }
        }
      }
    } else {
      if (out.data32) {
        for (uint32_t c = 0; c < out_ch; ++c) {
          if (out.data32[c]) {
            std::memset(out.data32[c], 0, static_cast<size_t>(frames) * sizeof(float));
          }
        }
      } else if (out.data64) {
        for (uint32_t c = 0; c < out_ch; ++c) {
          if (out.data64[c]) {
            std::memset(out.data64[c], 0, static_cast<size_t>(frames) * sizeof(double));
          }
        }
      }
    }
  }

  return CLAP_PROCESS_CONTINUE;
}

const void* CLAP_ABI pluginGetExtension(const clap_plugin_t* /*plugin*/, const char* id) {
  if (!id) return nullptr;
  if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0) return &kExtAudioPorts;
  if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS_CONFIG) == 0) return &kExtAudioPortsConfig;
  if (std::strcmp(id, CLAP_EXT_LATENCY) == 0) return &kExtLatency;
  if (std::strcmp(id, CLAP_EXT_STATE) == 0) return &kExtState;
  if (std::strcmp(id, CLAP_EXT_GUI) == 0) return &kExtGui;
  if (std::strcmp(id, CLAP_EXT_TRACK_INFO) == 0 ||
      std::strcmp(id, CLAP_EXT_TRACK_INFO_COMPAT) == 0) {
    return &kExtTrackInfo;
  }
  if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) return &kExtParams;
  if (std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS) == 0 ||
      std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS_COMPAT) == 0) {
    return &kExtRemoteControls;
  }
  if (std::strcmp(id, CLAP_EXT_NOTE_PORTS) == 0) return &kExtNotePorts;
  if (std::strcmp(id, CLAP_EXT_PROJECT_LOCATION) == 0) return &kExtProjectLocation;
  return nullptr;
}

void CLAP_ABI pluginOnMainThread(const clap_plugin_t* plugin) {
  auto* self = asSelf(plugin);
  if (!self) return;
  if (self->dirty_pending.exchange(false, std::memory_order_acq_rel)) {
    if (self->host_state && self->host_state->mark_dirty) {
      self->host_state->mark_dirty(self->host);
    }
  }
  if (self->transport_pending.exchange(false, std::memory_order_acq_rel)) {
    std::vector<PendingTransportReq> batch;
    {
      std::lock_guard<std::mutex> lock(self->state_mutex);
      batch.swap(self->pending_transport);
    }
    if (self->host_transport && self->host) {
      for (const auto& req : batch) {
        switch (req.kind) {
          case kTrTogglePlay:
            if (self->host_transport->request_toggle_play) {
              self->host_transport->request_toggle_play(self->host);
            }
            break;
          case kTrJump:
            if (self->host_transport->request_jump) {
              const clap_beattime bt = static_cast<clap_beattime>(
                  std::llround(req.a * static_cast<double>(CLAP_BEATTIME_FACTOR)));
              self->host_transport->request_jump(self->host, bt);
            }
            break;
          case kTrLoopRegion:
            if (self->host_transport->request_loop_region) {
              const clap_beattime st = static_cast<clap_beattime>(
                  std::llround(req.a * static_cast<double>(CLAP_BEATTIME_FACTOR)));
              const clap_beattime dur = static_cast<clap_beattime>(
                  std::llround(req.b * static_cast<double>(CLAP_BEATTIME_FACTOR)));
              self->host_transport->request_loop_region(self->host, st, dur);
            }
            break;
          case kTrTempo:
            if (self->host_transport->request_tempo) {
              self->host_transport->request_tempo(self->host, req.a);
            }
            break;
          case kTrEnableLoop:
            if (self->host_transport->request_enable_loop) {
              self->host_transport->request_enable_loop(self->host, req.flag);
            }
            break;
          case kTrNone:
          default:
            break;
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// CLAP Descriptor, Factory & Entry Point
// ---------------------------------------------------------------------------

const char* const kPluginFeatures[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_UTILITY,
    CLAP_PLUGIN_FEATURE_ANALYZER,
    nullptr,
};

const clap_plugin_descriptor_t kPluginDescriptor = {
    CLAP_VERSION,
    nova_riff_clap::kPluginId,
    nova_riff_clap::kPluginName,
    nova_riff_clap::kPluginVendor,
    nova_riff_clap::kPluginUrl,
    "https://github.com/calebhat/nova-riff#readme",
    "https://github.com/calebhat/nova-riff/issues",
    nova_riff_clap::kPluginVersion,
    "Zero-latency dry DI shared-memory tap and project chart bridge for NOVA Riff",
    kPluginFeatures,
};

uint32_t CLAP_ABI factoryGetPluginCount(const clap_plugin_factory_t* /*factory*/) {
  return 1;
}

const clap_plugin_descriptor_t* CLAP_ABI
factoryGetPluginDescriptor(const clap_plugin_factory_t* /*factory*/, uint32_t index) {
  return (index == 0) ? &kPluginDescriptor : nullptr;
}

const clap_plugin_t* CLAP_ABI factoryCreatePlugin(const clap_plugin_factory_t* /*factory*/,
                                                  const clap_host_t* host,
                                                  const char* plugin_id) {
  if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) {
    return nullptr;
  }
  if (std::strcmp(plugin_id, nova_riff_clap::kPluginId) != 0) {
    return nullptr;
  }

  auto* inst = new (std::nothrow) NovaRiffClapPlugin();
  if (!inst) return nullptr;

  inst->host = host;
  inst->instance_index = ++gInstanceSeq;
  inst->pid = static_cast<uint32_t>(::getpid());

  inst->plugin.desc = &kPluginDescriptor;
  inst->plugin.plugin_data = inst;
  inst->plugin.init = pluginInit;
  inst->plugin.destroy = pluginDestroy;
  inst->plugin.activate = pluginActivate;
  inst->plugin.deactivate = pluginDeactivate;
  inst->plugin.start_processing = pluginStartProcessing;
  inst->plugin.stop_processing = pluginStopProcessing;
  inst->plugin.reset = pluginReset;
  inst->plugin.process = pluginProcess;
  inst->plugin.get_extension = pluginGetExtension;
  inst->plugin.on_main_thread = pluginOnMainThread;

  return &inst->plugin;
}

const clap_plugin_factory_t kPluginFactory = {
    factoryGetPluginCount,
    factoryGetPluginDescriptor,
    factoryCreatePlugin,
};

bool CLAP_ABI entryInit(const char* /*plugin_path*/) {
  std::lock_guard<std::mutex> lock(gEntryMutex);
  ++gEntryInitCount;
  return true;
}

void CLAP_ABI entryDeinit() {
  std::lock_guard<std::mutex> lock(gEntryMutex);
  if (gEntryInitCount > 0) {
    --gEntryInitCount;
  }
}

const void* CLAP_ABI entryGetFactory(const char* factory_id) {
  if (!factory_id) return nullptr;
  if (std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID) == 0) {
    return &kPluginFactory;
  }
  return nullptr;
}

} // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION,
    entryInit,
    entryDeinit,
    entryGetFactory,
};
