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

#include "nova_riff_clap.h"

#include <clap/clap.h>
#include <clap/ext/draft/project-location.h>
#include <clap/ext/draft/transport-control.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

using nova_riff::NovaRiffShm;
using nova_riff::bitsToFloat;
using nova_riff::kFlagHasAudits;
using nova_riff::kFlagHasChart;
using nova_riff::kFlagIsLooping;
using nova_riff::kFlagIsPlaying;
using nova_riff::kFlagTapActive;
using nova_riff::kNovaRiffMagic;
using nova_riff::kNovaRiffMaxAuditBytes;
using nova_riff::kNovaRiffMaxChartBytes;
using nova_riff::kNovaRiffRingMask;
using nova_riff::kNovaRiffVersion;
using nova_riff::readAuditJson;

#define REQUIRE_TRUE(cond, msg)                                                           \
  do {                                                                                    \
    if (!(cond)) {                                                                        \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " (" << #cond << ") — "    \
                << (msg) << std::endl;                                                    \
      std::exit(1);                                                                       \
    }                                                                                     \
  } while (0)

struct MockHostContext {
  clap_host_t host{};
  clap_host_state_t host_state{};
  clap_host_gui_t host_gui{};
  clap_host_transport_control_t host_transport{};
  std::atomic<int> request_callback_count{0};
  std::atomic<int> mark_dirty_count{0};
  std::atomic<int> request_restart_count{0};
  std::atomic<int> request_process_count{0};
  std::atomic<int> toggle_play_count{0};
  std::atomic<int> loop_region_count{0};

  static MockHostContext* fromHost(const clap_host_t* h) noexcept {
    return h ? static_cast<MockHostContext*>(h->host_data) : nullptr;
  }

  static const void* CLAP_ABI getExtension(const clap_host_t* h, const char* ext_id) {
    auto* ctx = fromHost(h);
    if (!ctx || !ext_id) return nullptr;
    if (std::strcmp(ext_id, CLAP_EXT_STATE) == 0) return &ctx->host_state;
    if (std::strcmp(ext_id, CLAP_EXT_GUI) == 0) return &ctx->host_gui;
    if (std::strcmp(ext_id, CLAP_EXT_TRANSPORT_CONTROL) == 0) return &ctx->host_transport;
    return nullptr;
  }

  static void CLAP_ABI requestRestart(const clap_host_t* h) {
    if (auto* ctx = fromHost(h)) ctx->request_restart_count.fetch_add(1);
  }

  static void CLAP_ABI requestProcess(const clap_host_t* h) {
    if (auto* ctx = fromHost(h)) ctx->request_process_count.fetch_add(1);
  }

  static void CLAP_ABI requestCallback(const clap_host_t* h) {
    if (auto* ctx = fromHost(h)) ctx->request_callback_count.fetch_add(1);
  }

  static void CLAP_ABI markDirty(const clap_host_t* h) {
    if (auto* ctx = fromHost(h)) ctx->mark_dirty_count.fetch_add(1);
  }

  static void CLAP_ABI trStart(const clap_host_t*) {}
  static void CLAP_ABI trStop(const clap_host_t*) {}
  static void CLAP_ABI trContinue(const clap_host_t*) {}
  static void CLAP_ABI trPause(const clap_host_t*) {}
  static void CLAP_ABI trTogglePlay(const clap_host_t* h) {
    if (auto* ctx = fromHost(h)) ctx->toggle_play_count.fetch_add(1);
  }
  static void CLAP_ABI trJump(const clap_host_t*, clap_beattime) {}
  static void CLAP_ABI trLoopRegion(const clap_host_t* h, clap_beattime, clap_beattime) {
    if (auto* ctx = fromHost(h)) ctx->loop_region_count.fetch_add(1);
  }
  static void CLAP_ABI trToggleLoop(const clap_host_t*) {}
  static void CLAP_ABI trEnableLoop(const clap_host_t*, bool) {}
  static void CLAP_ABI trRecord(const clap_host_t*, bool) {}
  static void CLAP_ABI trToggleRecord(const clap_host_t*) {}
  static void CLAP_ABI trTempo(const clap_host_t*, double) {}
  static void CLAP_ABI trTimeSig(const clap_host_t*, uint16_t, uint16_t) {}

  static void CLAP_ABI guiResizeHintsChanged(const clap_host_t*) {}
  static bool CLAP_ABI guiRequestResize(const clap_host_t*, uint32_t, uint32_t) { return true; }
  static bool CLAP_ABI guiRequestShow(const clap_host_t*) { return true; }
  static bool CLAP_ABI guiRequestHide(const clap_host_t*) { return true; }
  static void CLAP_ABI guiClosed(const clap_host_t*, bool) {}

  MockHostContext() {
    host.clap_version = CLAP_VERSION;
    host.host_data = this;
    host.name = "NOVA Riff CLAP Verifier Host";
    host.vendor = "NOVA Open Studio";
    host.url = "https://github.com/calebhat/nova-riff";
    host.version = "1.0.0";
    host.get_extension = getExtension;
    host.request_restart = requestRestart;
    host.request_process = requestProcess;
    host.request_callback = requestCallback;

    host_state.mark_dirty = markDirty;

    host_transport.request_start = trStart;
    host_transport.request_stop = trStop;
    host_transport.request_continue = trContinue;
    host_transport.request_pause = trPause;
    host_transport.request_toggle_play = trTogglePlay;
    host_transport.request_jump = trJump;
    host_transport.request_loop_region = trLoopRegion;
    host_transport.request_toggle_loop = trToggleLoop;
    host_transport.request_enable_loop = trEnableLoop;
    host_transport.request_record = trRecord;
    host_transport.request_toggle_record = trToggleRecord;
    host_transport.request_tempo = trTempo;
    host_transport.request_time_signature = trTimeSig;

    host_gui.resize_hints_changed = guiResizeHintsChanged;
    host_gui.request_resize = guiRequestResize;
    host_gui.request_show = guiRequestShow;
    host_gui.request_hide = guiRequestHide;
    host_gui.closed = guiClosed;
  }
};

struct OutputEventCapture {
  std::vector<uint16_t> types;
  std::vector<int32_t> expr_ids;
  std::vector<double> expr_vals;
  std::vector<int16_t> note_channels;
  std::vector<int16_t> note_keys;
  std::vector<double> note_vels;
  std::vector<uint8_t> midi_statuses;
  std::vector<uint8_t> midi_d1;

  void clear() {
    types.clear();
    expr_ids.clear();
    expr_vals.clear();
    note_channels.clear();
    note_keys.clear();
    note_vels.clear();
    midi_statuses.clear();
    midi_d1.clear();
  }

  static bool CLAP_ABI tryPushCb(const clap_output_events_t* list,
                                 const clap_event_header_t* event) {
    auto* self = static_cast<OutputEventCapture*>(list->ctx);
    if (!self || !event) return false;
    self->types.push_back(event->type);
    if (event->type == CLAP_EVENT_NOTE_ON && event->size >= sizeof(clap_event_note_t)) {
      const auto* ne = reinterpret_cast<const clap_event_note_t*>(event);
      self->note_channels.push_back(ne->channel);
      self->note_keys.push_back(ne->key);
      self->note_vels.push_back(ne->velocity);
    } else if (event->type == CLAP_EVENT_NOTE_EXPRESSION &&
               event->size >= sizeof(clap_event_note_expression_t)) {
      const auto* ne = reinterpret_cast<const clap_event_note_expression_t*>(event);
      self->expr_ids.push_back(ne->expression_id);
      self->expr_vals.push_back(ne->value);
    } else if (event->type == CLAP_EVENT_MIDI && event->size >= sizeof(clap_event_midi_t)) {
      const auto* me = reinterpret_cast<const clap_event_midi_t*>(event);
      self->midi_statuses.push_back(me->data[0]);
      self->midi_d1.push_back(me->data[1]);
    }
    return true;
  }
};

struct SingleInputEventList {
  const clap_event_header_t* ev = nullptr;
  static uint32_t CLAP_ABI sizeCb(const clap_input_events_t* list) {
    auto* self = static_cast<const SingleInputEventList*>(list->ctx);
    return (self && self->ev) ? 1u : 0u;
  }
  static const clap_event_header_t* CLAP_ABI getCb(const clap_input_events_t* list, uint32_t idx) {
    auto* self = static_cast<const SingleInputEventList*>(list->ctx);
    return (self && idx == 0u) ? self->ev : nullptr;
  }
};

struct ChunkedMemoryStream {
  std::vector<uint8_t> buffer;
  size_t read_pos = 0;
  size_t max_write_chunk = 17;
  size_t max_read_chunk = 13;

  static int64_t CLAP_ABI writeCb(const clap_ostream_t* stream,
                                  const void* src,
                                  uint64_t size) {
    auto* self = static_cast<ChunkedMemoryStream*>(stream->ctx);
    const size_t n = std::min<size_t>(static_cast<size_t>(size), self->max_write_chunk);
    const auto* bytes = static_cast<const uint8_t*>(src);
    self->buffer.insert(self->buffer.end(), bytes, bytes + n);
    return static_cast<int64_t>(n);
  }

  static int64_t CLAP_ABI readCb(const clap_istream_t* stream, void* dst, uint64_t size) {
    auto* self = static_cast<ChunkedMemoryStream*>(stream->ctx);
    if (self->read_pos >= self->buffer.size()) {
      return 0;
    }
    const size_t avail = self->buffer.size() - self->read_pos;
    const size_t n =
        std::min<size_t>({avail, static_cast<size_t>(size), self->max_read_chunk});
    std::memcpy(dst, self->buffer.data() + self->read_pos, n);
    self->read_pos += n;
    return static_cast<int64_t>(n);
  }
};

std::string sendIpcCommand(const std::string& sock_path, const std::string& json_cmd) {
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  REQUIRE_TRUE(fd >= 0, "socket(AF_UNIX) failed");

  struct sockaddr_un addr {};
  addr.sun_family = AF_UNIX;
  REQUIRE_TRUE(sock_path.size() < sizeof(addr.sun_path), "socket path too long");
  std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);

  REQUIRE_TRUE(::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0,
               "connect() to plugin AF_UNIX IPC socket failed: " + sock_path);

  std::string payload = json_cmd;
  if (payload.empty() || payload.back() != '\n') {
    payload.push_back('\n');
  }

  const char* ptr = payload.data();
  size_t rem = payload.size();
  while (rem > 0) {
    const ssize_t w = ::send(fd, ptr, rem, MSG_NOSIGNAL);
    REQUIRE_TRUE(w > 0, "send() to IPC socket failed");
    ptr += static_cast<size_t>(w);
    rem -= static_cast<size_t>(w);
  }

  std::string resp;
  char buf[4096];
  while (resp.find('\n') == std::string::npos) {
    const ssize_t r = ::recv(fd, buf, sizeof(buf), 0);
    if (r <= 0) break;
    resp.append(buf, static_cast<size_t>(r));
  }
  ::close(fd);
  if (!resp.empty() && resp.back() == '\n') {
    resp.pop_back();
  }
  return resp;
}

std::string locateClapBinary(int argc, char** argv) {
  if (const char* env_p = std::getenv("NOVA_RIFF_CLAP_PATH"); env_p && env_p[0] != '\0') {
    if (std::filesystem::exists(env_p)) return env_p;
  }
  if (argc > 1 && argv[1] && std::filesystem::exists(argv[1])) {
    return argv[1];
  }
#ifdef NOVA_RIFF_BUILT_CLAP_PATH
  if (std::filesystem::exists(NOVA_RIFF_BUILT_CLAP_PATH)) {
    return NOVA_RIFF_BUILT_CLAP_PATH;
  }
#endif
  std::error_code ec;
  const auto exe_path = std::filesystem::read_symlink("/proc/self/exe", ec);
  if (!ec) {
    const auto sibling = exe_path.parent_path() / "NOVARiff.clap";
    if (std::filesystem::exists(sibling)) return sibling.string();
  }
  if (std::filesystem::exists("./NOVARiff.clap")) {
    return std::filesystem::canonical("./NOVARiff.clap").string();
  }
  if (std::filesystem::exists("./build/NOVARiff.clap")) {
    return std::filesystem::canonical("./build/NOVARiff.clap").string();
  }
  if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
    const auto user_clap = std::filesystem::path(home) / ".clap" / "NOVARiff.clap";
    if (std::filesystem::exists(user_clap)) return user_clap.string();
  }
  return {};
}

NovaRiffShm* openShmReadWrite(const char* shm_name) {
  const int fd = ::shm_open(shm_name, O_CREAT | O_RDWR, 0666);
  REQUIRE_TRUE(fd >= 0, "shm_open failed for " + std::string(shm_name));
  struct stat st {};
  REQUIRE_TRUE(::fstat(fd, &st) == 0, "fstat on SHM fd failed");
  if (static_cast<size_t>(st.st_size) < sizeof(NovaRiffShm)) {
    REQUIRE_TRUE(::ftruncate(fd, static_cast<off_t>(sizeof(NovaRiffShm))) == 0,
                 "ftruncate on SHM fd failed");
  }
  void* ptr = ::mmap(nullptr, sizeof(NovaRiffShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  ::close(fd);
  REQUIRE_TRUE(ptr != MAP_FAILED && ptr != nullptr, "mmap failed on SHM");
  return static_cast<NovaRiffShm*>(ptr);
}

} // namespace

int main(int argc, char** argv) {
  // 0. Frozen Contract 1 static/runtime layout verification (+ audit tail extension)
  REQUIRE_TRUE(sizeof(NovaRiffShm) == 1376640u, "sizeof(NovaRiffShm) must be 1376640");
  REQUIRE_TRUE(offsetof(NovaRiffShm, magic) == 0u, "offsetof magic");
  REQUIRE_TRUE(offsetof(NovaRiffShm, flags) == 64u, "offsetof flags");
  REQUIRE_TRUE(offsetof(NovaRiffShm, di_peak_hold_dbfs) == 92u, "offsetof di_peak_hold_dbfs");
  REQUIRE_TRUE(offsetof(NovaRiffShm, audit_generation) == 112u, "offsetof audit_generation");
  REQUIRE_TRUE(offsetof(NovaRiffShm, chart_seq) == 128u, "offsetof chart_seq");
  REQUIRE_TRUE(offsetof(NovaRiffShm, ipc_sock_path) == 144u, "offsetof ipc_sock_path");
  REQUIRE_TRUE(offsetof(NovaRiffShm, track_name) == 256u, "offsetof track_name");
  REQUIRE_TRUE(offsetof(NovaRiffShm, di_ring) == 384u, "offsetof di_ring");
  REQUIRE_TRUE(offsetof(NovaRiffShm, chart_json) == 1048960u, "offsetof chart_json");
  REQUIRE_TRUE(offsetof(NovaRiffShm, audit_json) == 1311104u, "offsetof audit_json");

  const std::string clap_path = locateClapBinary(argc, argv);
  REQUIRE_TRUE(!clap_path.empty(), "Could not locate built NOVARiff.clap binary");
  std::cout << "[INFO] Loading CLAP binary: " << clap_path << std::endl;

  void* dso = ::dlopen(clap_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!dso) {
    std::cerr << "[FAIL] dlopen error: " << ::dlerror() << std::endl;
    return 1;
  }

  const auto* entry =
      reinterpret_cast<const clap_plugin_entry_t*>(::dlsym(dso, "clap_entry"));
  REQUIRE_TRUE(entry != nullptr, "dlsym(clap_entry) returned null");
  REQUIRE_TRUE(clap_version_is_compatible(entry->clap_version), "incompatible CLAP version");
  REQUIRE_TRUE(entry->init(clap_path.c_str()), "clap_entry.init failed");

  const auto* factory = static_cast<const clap_plugin_factory_t*>(
      entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
  REQUIRE_TRUE(factory != nullptr, "CLAP_PLUGIN_FACTORY_ID not returned");
  REQUIRE_TRUE(factory->get_plugin_count(factory) == 1u, "plugin count must be 1");

  const clap_plugin_descriptor_t* desc = factory->get_plugin_descriptor(factory, 0);
  REQUIRE_TRUE(desc != nullptr, "plugin descriptor is null");
  REQUIRE_TRUE(std::strcmp(desc->id, "io.github.calebhat.nova-riff") == 0, "wrong plugin id");
  REQUIRE_TRUE(std::strcmp(desc->name, "NOVA Riff") == 0, "wrong plugin name");
  REQUIRE_TRUE(std::strcmp(desc->vendor, "NOVA Open Studio") == 0, "wrong plugin vendor");
  REQUIRE_TRUE(desc->features != nullptr && desc->features[0] != nullptr &&
                   std::strcmp(desc->features[0], "audio-effect") == 0 &&
                   std::strcmp(desc->features[1], "utility") == 0 &&
                   std::strcmp(desc->features[2], "analyzer") == 0 &&
                   desc->features[3] == nullptr,
               "unexpected plugin features array");

  const char* shm_name = std::getenv("NOVA_RIFF_SHM_NAME");
  if (!shm_name || shm_name[0] != '/') {
    shm_name = "/nova-riff-sync";
  }

  MockHostContext host_ctx;
  const clap_plugin_t* plugin =
      factory->create_plugin(factory, &host_ctx.host, "io.github.calebhat.nova-riff");
  REQUIRE_TRUE(plugin != nullptr, "create_plugin returned null");
  REQUIRE_TRUE(plugin->init(plugin), "plugin->init failed");

  // Check extensions: latency == 0, audio-ports, audio-ports-config, state, gui
  const auto* ext_latency =
      static_cast<const clap_plugin_latency_t*>(plugin->get_extension(plugin, CLAP_EXT_LATENCY));
  REQUIRE_TRUE(ext_latency != nullptr && ext_latency->get(plugin) == 0u,
               "CLAP latency must be exactly 0 samples");

  const auto* ext_ports = static_cast<const clap_plugin_audio_ports_t*>(
      plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
  const auto* ext_ports_cfg = static_cast<const clap_plugin_audio_ports_config_t*>(
      plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS_CONFIG));
  const auto* ext_state =
      static_cast<const clap_plugin_state_t*>(plugin->get_extension(plugin, CLAP_EXT_STATE));
  const auto* ext_gui =
      static_cast<const clap_plugin_gui_t*>(plugin->get_extension(plugin, CLAP_EXT_GUI));
  const auto* ext_params =
      static_cast<const clap_plugin_params_t*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
  const auto* ext_rc = static_cast<const clap_plugin_remote_controls_t*>(
      plugin->get_extension(plugin, CLAP_EXT_REMOTE_CONTROLS));
  const auto* ext_note_ports = static_cast<const clap_plugin_note_ports_t*>(
      plugin->get_extension(plugin, CLAP_EXT_NOTE_PORTS));
  const auto* ext_proj_loc = static_cast<const clap_plugin_project_location_t*>(
      plugin->get_extension(plugin, CLAP_EXT_PROJECT_LOCATION));

  REQUIRE_TRUE(ext_ports != nullptr && ext_ports_cfg != nullptr && ext_state != nullptr &&
                   ext_gui != nullptr && ext_params != nullptr && ext_rc != nullptr &&
                   ext_note_ports != nullptr && ext_proj_loc != nullptr,
               "missing required CLAP extensions (incl. params/remote-controls/note-ports/project-location)");

  // Verify clap.params + clap.remote-controls + clap.note-ports + clap.project-location
  REQUIRE_TRUE(ext_params->count(plugin) == 10u, "expected 10 CLAP parameters");
  clap_param_info_t pinfo{};
  REQUIRE_TRUE(ext_params->get_info(plugin, 1u, &pinfo) && pinfo.id == 101u,
               "param index 1 should be DI MIDI/MPE Out (101)");
  REQUIRE_TRUE(ext_params->get_info(plugin, 8u, &pinfo) && pinfo.id == 108u,
               "param index 8 should be Slap Trigger Mode (108)");
  REQUIRE_TRUE(ext_params->get_info(plugin, 9u, &pinfo) && pinfo.id == 109u,
               "param index 9 should be Hyperpop Controller (109)");
  char ptxt[64] = {};
  REQUIRE_TRUE(ext_params->value_to_text(plugin, 100u, 1.0, ptxt, sizeof(ptxt)) &&
                   std::strcmp(ptxt, "Bass") == 0,
               "Instrument Mode value_to_text(1.0) must be Bass");
  double pval = -1.0;
  REQUIRE_TRUE(ext_params->text_to_value(plugin, 100u, "Bass", &pval) && pval == 1.0,
               "Instrument Mode text_to_value('Bass') must be 1.0");
  REQUIRE_TRUE(ext_params->value_to_text(plugin, 108u, 1.0, ptxt, sizeof(ptxt)) &&
                   std::strcmp(ptxt, "MIDI CC") == 0,
               "Slap Trigger Mode value_to_text(1.0) must be MIDI CC");

  REQUIRE_TRUE(ext_rc->count(plugin) == 2u, "expected 2 remote controls pages");
  clap_remote_controls_page_t rc_page{};
  REQUIRE_TRUE(ext_rc->get(plugin, 0u, &rc_page) && rc_page.param_ids[0] == 100u &&
                   rc_page.param_ids[7] == 107u,
               "remote controls page 0 must map params 100..107");
  REQUIRE_TRUE(ext_rc->get(plugin, 1u, &rc_page) && rc_page.param_ids[0] == 108u &&
                   rc_page.param_ids[1] == 109u,
               "remote controls page 1 must map hyperpop bass params 108..109");

  REQUIRE_TRUE(ext_note_ports->count(plugin, true) == 0u &&
                   ext_note_ports->count(plugin, false) == 1u,
               "expected 0 input note ports and 1 output MIDI/MPE port");
  clap_note_port_info_t npi{};
  REQUIRE_TRUE(ext_note_ports->get(plugin, 0u, false, &npi) &&
                   (npi.supported_dialects & CLAP_NOTE_DIALECT_CLAP) != 0u &&
                   (npi.supported_dialects & CLAP_NOTE_DIALECT_MIDI_MPE) != 0u,
               "note output port must advertise CLAP + MIDI_MPE dialects");

  clap_project_location_element_t loc_path[2]{};
  loc_path[0].kind = CLAP_PROJECT_LOCATION_PROJECT;
  std::snprintf(loc_path[0].name, sizeof(loc_path[0].name), "Stage2TestProj");
  std::snprintf(loc_path[0].id, sizeof(loc_path[0].id), "proj-stage2-01");
  loc_path[1].kind = CLAP_PROJECT_LOCATION_TRACK;
  std::snprintf(loc_path[1].name, sizeof(loc_path[1].name), "Live Bass");
  ext_proj_loc->set(plugin, loc_path, 2u);

  clap_audio_port_info_t port_in{};
  clap_audio_port_info_t port_out{};
  REQUIRE_TRUE(ext_ports->count(plugin, true) == 1u && ext_ports->count(plugin, false) == 1u,
               "expected 1 main input and 1 main output port");
  REQUIRE_TRUE(ext_ports->get(plugin, 0, true, &port_in) &&
                   ext_ports->get(plugin, 0, false, &port_out),
               "audio_ports->get failed");
  REQUIRE_TRUE(port_in.channel_count == 2u && port_out.channel_count == 2u,
               "default port config should be 2ch stereo");

  NovaRiffShm* shm = openShmReadWrite(shm_name);
  REQUIRE_TRUE(shm->magic.load(std::memory_order_acquire) == kNovaRiffMagic, "SHM magic mismatch");
  REQUIRE_TRUE(shm->version.load(std::memory_order_acquire) == kNovaRiffVersion,
               "SHM version mismatch");

  // -------------------------------------------------------------------------
  // Test 1 & 2: Exact 0.0 dry pass-through diff (Stereo & Mono) +
  //             clap_event_transport_t -> /dev/shm/nova-riff-sync parity
  // -------------------------------------------------------------------------
  REQUIRE_TRUE(plugin->activate(plugin, 48000.0, 1, 512), "activate stereo failed");
  REQUIRE_TRUE(plugin->start_processing(plugin), "start_processing stereo failed");

  constexpr uint32_t kStereoFrames = 512;
  std::vector<float> in_l(kStereoFrames);
  std::vector<float> in_r(kStereoFrames);
  std::vector<float> out_l(kStereoFrames, -99.0f);
  std::vector<float> out_r(kStereoFrames, -99.0f);

  float expected_peak = 0.0f;
  for (uint32_t i = 0; i < kStereoFrames; ++i) {
    const float t = static_cast<float>(i) / 48000.0f;
    in_l[i] = 0.65f * std::sin(2.0f * 3.14159265f * 82.4069f * t) +
              0.22f * std::sin(2.0f * 3.14159265f * 164.8138f * t);
    in_r[i] = -0.48f * std::cos(2.0f * 3.14159265f * 110.0f * t) +
              0.15f * std::sin(2.0f * 3.14159265f * 330.0f * t);
    expected_peak = std::max(expected_peak, std::fabs(in_l[i]));
  }

  float* in_ptrs[2] = {in_l.data(), in_r.data()};
  float* out_ptrs[2] = {out_l.data(), out_r.data()};

  clap_audio_buffer_t in_buf{};
  in_buf.data32 = in_ptrs;
  in_buf.channel_count = 2;

  clap_audio_buffer_t out_buf{};
  out_buf.data32 = out_ptrs;
  out_buf.channel_count = 2;

  clap_event_transport_t transport{};
  transport.header.size = sizeof(clap_event_transport_t);
  transport.header.time = 0;
  transport.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  transport.header.type = CLAP_EVENT_TRANSPORT;
  transport.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE |
                    CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_IS_LOOP_ACTIVE;
  transport.song_pos_beats =
      static_cast<clap_beattime>(std::llround(32.5 * static_cast<double>(CLAP_BEATTIME_FACTOR)));
  transport.tempo = 134.0;
  transport.loop_start_beats =
      static_cast<clap_beattime>(std::llround(32.0 * static_cast<double>(CLAP_BEATTIME_FACTOR)));
  transport.loop_end_beats =
      static_cast<clap_beattime>(std::llround(48.0 * static_cast<double>(CLAP_BEATTIME_FACTOR)));

  const uint64_t prev_write_count = shm->write_count.load(std::memory_order_acquire);

  clap_process_t proc{};
  proc.steady_time = 96000;
  proc.frames_count = kStereoFrames;
  proc.transport = &transport;
  proc.audio_inputs = &in_buf;
  proc.audio_outputs = &out_buf;
  proc.audio_inputs_count = 1;
  proc.audio_outputs_count = 1;

  REQUIRE_TRUE(plugin->process(plugin, &proc) == CLAP_PROCESS_CONTINUE,
               "process() stereo failed");

  float max_stereo_diff = 0.0f;
  for (uint32_t i = 0; i < kStereoFrames; ++i) {
    max_stereo_diff = std::max(max_stereo_diff, std::fabs(out_l[i] - in_l[i]));
    max_stereo_diff = std::max(max_stereo_diff, std::fabs(out_r[i] - in_r[i]));
  }
  REQUIRE_TRUE(max_stereo_diff == 0.0f, "stereo dry pass-through diff must be exact 0.0f");
  REQUIRE_TRUE(std::memcmp(out_l.data(), in_l.data(), kStereoFrames * sizeof(float)) == 0 &&
                   std::memcmp(out_r.data(), in_r.data(), kStereoFrames * sizeof(float)) == 0,
               "stereo pass-through must be bit-identical");

  // Verify SHM transport seqlock + sample-exact DI ringbuffer parity
  const uint64_t s1 = shm->seq.load(std::memory_order_acquire);
  REQUIRE_TRUE((s1 & 1ULL) == 0ULL && s1 >= 2ULL, "SHM seq must be even after process()");
  REQUIRE_TRUE(std::abs(shm->ppq_position - 32.5) < 1e-9, "SHM ppq_position mismatch");
  REQUIRE_TRUE(std::abs(shm->bpm - 134.0) < 1e-9, "SHM bpm mismatch");
  REQUIRE_TRUE(std::abs(shm->ppq_loop_start - 32.0) < 1e-9, "SHM ppq_loop_start mismatch");
  REQUIRE_TRUE(std::abs(shm->ppq_loop_end - 48.0) < 1e-9, "SHM ppq_loop_end mismatch");
  REQUIRE_TRUE(shm->host_sample_pos == 96000, "SHM host_sample_pos mismatch");
  REQUIRE_TRUE(shm->updated_monotonic_ns > 0, "SHM updated_monotonic_ns not stamped");

  const uint32_t shm_flags = shm->flags.load(std::memory_order_acquire);
  REQUIRE_TRUE((shm_flags & kFlagIsPlaying) != 0u, "SHM kFlagIsPlaying missing");
  REQUIRE_TRUE((shm_flags & kFlagIsLooping) != 0u, "SHM kFlagIsLooping missing");
  REQUIRE_TRUE((shm_flags & kFlagTapActive) != 0u, "SHM kFlagTapActive missing");
  REQUIRE_TRUE(shm->sample_rate.load() == 48000u, "SHM sample_rate mismatch");
  REQUIRE_TRUE(shm->block_size.load() == kStereoFrames, "SHM block_size mismatch");

  const uint64_t post_write_count = shm->write_count.load(std::memory_order_acquire);
  REQUIRE_TRUE(post_write_count == prev_write_count + kStereoFrames,
               "SHM write_count increment mismatch");

  float max_ring_diff = 0.0f;
  for (uint32_t i = 0; i < kStereoFrames; ++i) {
    const float ring_sample = shm->di_ring[(prev_write_count + i) & kNovaRiffRingMask];
    max_ring_diff = std::max(max_ring_diff, std::fabs(ring_sample - in_l[i]));
  }
  REQUIRE_TRUE(max_ring_diff == 0.0f, "SHM di_ring channel-0 parity diff must be exact 0.0f");
  REQUIRE_TRUE(std::fabs(bitsToFloat(shm->input_peak_bits.load()) - expected_peak) == 0.0f,
               "SHM input_peak_bits mismatch");

  plugin->stop_processing(plugin);
  plugin->deactivate(plugin);

  // Switch to Mono (1ch) port config & verify exact 0.0 mono pass-through + DI ring capture
  REQUIRE_TRUE(ext_ports_cfg->select(plugin, 1), "select Mono port config failed");
  REQUIRE_TRUE(ext_ports->get(plugin, 0, true, &port_in) && port_in.channel_count == 1u,
               "Mono port channel_count must be 1");

  REQUIRE_TRUE(plugin->activate(plugin, 48000.0, 1, 256), "activate mono failed");
  REQUIRE_TRUE(plugin->start_processing(plugin), "start_processing mono failed");

  constexpr uint32_t kMonoFrames = 256;
  std::vector<float> mono_in(kMonoFrames);
  std::vector<float> mono_out(kMonoFrames, 42.0f);
  for (uint32_t i = 0; i < kMonoFrames; ++i) {
    const float t = static_cast<float>(i) / 48000.0f;
    mono_in[i] = 0.78f * std::sin(2.0f * 3.14159265f * 41.2034f * t);
  }
  float* mono_in_ptrs[1] = {mono_in.data()};
  float* mono_out_ptrs[1] = {mono_out.data()};

  in_buf.data32 = mono_in_ptrs;
  in_buf.channel_count = 1;
  out_buf.data32 = mono_out_ptrs;
  out_buf.channel_count = 1;

  transport.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE; // stopped
  transport.song_pos_beats =
      static_cast<clap_beattime>(std::llround(16.0 * static_cast<double>(CLAP_BEATTIME_FACTOR)));
  transport.tempo = 118.5;

  const uint64_t mono_prev_w = shm->write_count.load(std::memory_order_acquire);
  proc.steady_time = 192000;
  proc.frames_count = kMonoFrames;

  REQUIRE_TRUE(plugin->process(plugin, &proc) == CLAP_PROCESS_CONTINUE, "process() mono failed");
  float max_mono_diff = 0.0f;
  for (uint32_t i = 0; i < kMonoFrames; ++i) {
    max_mono_diff = std::max(max_mono_diff, std::fabs(mono_out[i] - mono_in[i]));
    max_mono_diff = std::max(
        max_mono_diff,
        std::fabs(shm->di_ring[(mono_prev_w + i) & kNovaRiffRingMask] - mono_in[i]));
  }
  REQUIRE_TRUE(max_mono_diff == 0.0f, "mono dry pass-through & ring diff must be exact 0.0f");
  REQUIRE_TRUE(std::memcmp(mono_out.data(), mono_in.data(), kMonoFrames * sizeof(float)) == 0,
               "mono pass-through must be bit-identical");
  REQUIRE_TRUE((shm->flags.load(std::memory_order_acquire) & kFlagIsPlaying) == 0u,
               "kFlagIsPlaying should clear when transport stops");
  REQUIRE_TRUE(std::abs(shm->bpm - 118.5) < 1e-9, "mono SHM bpm update mismatch");

  plugin->stop_processing(plugin);
  plugin->deactivate(plugin);

  // -------------------------------------------------------------------------
  // Test 3: Off-RT AF_UNIX IPC (ping, get_info, set_track_meta, set_riff_chart,
  //         get_riff_chart) + host->request_callback -> host_state->mark_dirty
  // -------------------------------------------------------------------------
  const std::string sock_path_1(shm->ipc_sock_path);
  REQUIRE_TRUE(sock_path_1.rfind("/tmp/novariff-clap-", 0) == 0,
               "SHM ipc_sock_path missing /tmp/novariff-clap- prefix");
  REQUIRE_TRUE(std::filesystem::exists(sock_path_1), "IPC socket file missing on disk");

  const std::string ping_resp = sendIpcCommand(sock_path_1, "{\"cmd\":\"ping\"}");
  REQUIRE_TRUE(ping_resp.find("\"ok\":true") != std::string::npos, "ping failed: " + ping_resp);

  const std::string meta_resp =
      sendIpcCommand(sock_path_1, "{\"cmd\":\"set_track_meta\",\"track_name\":\"Live Guitar\"}");
  REQUIRE_TRUE(meta_resp.find("\"ok\":true") != std::string::npos, "set_track_meta failed");
  REQUIRE_TRUE(std::strcmp(shm->track_name, "Live Guitar") == 0,
               "SHM track_name did not update to Live Guitar");

  const std::string info_before = sendIpcCommand(sock_path_1, "{\"cmd\":\"get_info\"}");
  REQUIRE_TRUE(info_before.find("\"plugin_format\":\"clap\"") != std::string::npos &&
                   info_before.find("\"plugin_id\":\"io.github.calebhat.nova-riff\"") !=
                       std::string::npos &&
                   info_before.find("\"has_riff_chart\":false") != std::string::npos &&
                   info_before.find("\"track_name\":\"Live Guitar\"") != std::string::npos &&
                   info_before.find("\"project_name\":\"Stage2TestProj\"") != std::string::npos &&
                   info_before.find("\"project_id\":\"proj-stage2-01\"") != std::string::npos,
               "get_info before chart unexpected: " + info_before);

  // Verify clap.transport-control IPC bridge queues and executes on_main_thread()
  const std::string tr_tog = sendIpcCommand(sock_path_1, "{\"cmd\":\"transport_toggle_play\"}");
  const std::string tr_lp = sendIpcCommand(
      sock_path_1, "{\"cmd\":\"transport_loop_region\",\"start\":8.0,\"duration\":16.0}");
  REQUIRE_TRUE(tr_tog.find("\"queued\":true") != std::string::npos &&
                   tr_lp.find("\"queued\":true") != std::string::npos,
               "transport-control IPC commands should queue cleanly");
  plugin->on_main_thread(plugin);
  REQUIRE_TRUE(host_ctx.toggle_play_count.load() == 1 && host_ctx.loop_region_count.load() == 1,
               "on_main_thread must drain queued transport-control requests");
  // Reset request_callback_count expectation before set_riff_chart check below
  host_ctx.request_callback_count.store(0);

  // Verify optional DI -> CLAP Note + Note Expression (MPE) emission scaffolding
  clap_event_param_value_t en_midi{};
  en_midi.header.size = sizeof(en_midi);
  en_midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  en_midi.header.type = CLAP_EVENT_PARAM_VALUE;
  en_midi.param_id = 101u;
  en_midi.value = 1.0;
  SingleInputEventList in_ev_wrap{&en_midi.header};
  clap_input_events_t in_ev_list{&in_ev_wrap, SingleInputEventList::sizeCb, SingleInputEventList::getCb};
  OutputEventCapture out_cap{};
  clap_output_events_t out_ev_list{&out_cap, OutputEventCapture::tryPushCb};
  ext_params->flush(plugin, &in_ev_list, &out_ev_list);
  REQUIRE_TRUE(ext_params->get_value(plugin, 101u, &pval) && pval == 1.0,
               "params->flush must enable DI MIDI/MPE Out");

  REQUIRE_TRUE(plugin->activate(plugin, 48000.0, 1, 512), "activate for MIDI scaffolding failed");
  REQUIRE_TRUE(plugin->start_processing(plugin), "start_processing for MIDI scaffolding failed");
  std::vector<float> tone_l(512), tone_out(512);
  for (uint32_t i = 0; i < 512; ++i) {
    tone_l[i] = 0.55f * std::sin(2.0f * 3.14159265f * 110.0f * (static_cast<float>(i) / 48000.0f));
  }
  float* t_in_p[1] = {tone_l.data()};
  float* t_out_p[1] = {tone_out.data()};
  clap_audio_buffer_t t_in{t_in_p, nullptr, 1, 0, 0};
  clap_audio_buffer_t t_out{t_out_p, nullptr, 1, 0, 0};
  clap_process_t t_proc{};
  t_proc.frames_count = 512;
  t_proc.transport = &transport;
  t_proc.audio_inputs = &t_in;
  t_proc.audio_outputs = &t_out;
  t_proc.audio_inputs_count = 1;
  t_proc.audio_outputs_count = 1;
  t_proc.out_events = &out_ev_list;
  for (int blk = 0; blk < 4; ++blk) {
    REQUIRE_TRUE(plugin->process(plugin, &t_proc) == CLAP_PROCESS_CONTINUE, "midi process failed");
  }
  plugin->stop_processing(plugin);
  plugin->deactivate(plugin);
  bool saw_note_on = false, saw_note_expr = false;
  for (uint16_t tp : out_cap.types) {
    if (tp == CLAP_EVENT_NOTE_ON) saw_note_on = true;
    if (tp == CLAP_EVENT_NOTE_EXPRESSION) saw_note_expr = true;
  }
  REQUIRE_TRUE(saw_note_on && saw_note_expr,
               "DI MIDI/MPE emitter must emit CLAP_EVENT_NOTE_ON and CLAP_EVENT_NOTE_EXPRESSION when enabled");

  // Stage 3: Verify Bass Hyperpop Controller events (slap note/CC, slide bend+brightness)
  auto flushParam = [&](clap_id pid, double val) {
    clap_event_param_value_t pv{};
    pv.header.size = sizeof(pv);
    pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    pv.header.type = CLAP_EVENT_PARAM_VALUE;
    pv.param_id = pid;
    pv.value = val;
    SingleInputEventList wrap{&pv.header};
    clap_input_events_t il{&wrap, SingleInputEventList::sizeCb, SingleInputEventList::getCb};
    ext_params->flush(plugin, &il, &out_ev_list);
  };
  auto runArtBuf = [&](const std::vector<float>& sig) {
    out_cap.clear();
    REQUIRE_TRUE(plugin->activate(plugin, 48000.0, 1, 256), "activate art test failed");
    REQUIRE_TRUE(plugin->start_processing(plugin), "start art test failed");
    std::vector<float> out_blk(256);
    for (size_t off = 0; off + 256 <= sig.size(); off += 256) {
      float* ip[1] = {const_cast<float*>(sig.data() + off)};
      float* op[1] = {out_blk.data()};
      clap_audio_buffer_t ib{ip, nullptr, 1, 0, 0};
      clap_audio_buffer_t ob{op, nullptr, 1, 0, 0};
      clap_process_t ap{};
      ap.frames_count = 256;
      ap.transport = &transport;
      ap.audio_inputs = &ib;
      ap.audio_outputs = &ob;
      ap.audio_inputs_count = 1;
      ap.audio_outputs_count = 1;
      ap.out_events = &out_ev_list;
      REQUIRE_TRUE(plugin->process(plugin, &ap) == CLAP_PROCESS_CONTINUE, "art process failed");
    }
    plugin->stop_processing(plugin);
    plugin->deactivate(plugin);
  };

  flushParam(100u, 1.0); // Bass
  flushParam(103u, 12.0); // 12 st bend range
  flushParam(108u, 0.0); // Slap Note Trigger mode
  flushParam(109u, 1.0); // Hyperpop Controller On

  // Slap waveform (Note Trigger mode -> ch 9 key 36 high velocity)
  std::vector<float> slap_sig(12000, 0.0f);
  for (size_t i = 0; i < 9600; ++i) {
    const double t = static_cast<double>(i) / 48000.0;
    const double atk = std::min(1.0, t / 0.0008);
    slap_sig[i] = static_cast<float>(0.65 * (atk * std::exp(-t / 0.14) *
                                                 (0.75 * std::sin(6.2831853 * 41.2 * t) +
                                                  0.22 * std::sin(6.2831853 * 82.4 * t)) +
                                             atk * std::exp(-t / 0.0045) *
                                                 (0.9 * std::sin(6.2831853 * 2700.0 * t) +
                                                  0.5 * std::sin(6.2831853 * 4100.0 * t))));
  }
  runArtBuf(slap_sig);
  bool saw_slap_note = false;
  for (size_t k = 0; k < out_cap.note_channels.size(); ++k) {
    if (out_cap.note_channels[k] == 9 && out_cap.note_keys[k] == 36 && out_cap.note_vels[k] >= 0.9) {
      saw_slap_note = true;
    }
  }
  REQUIRE_TRUE(saw_slap_note, "Slap (Note mode) must emit ch=9 key=36 high-vel trigger");

  // Slap CC mode -> MIDI CC#20
  flushParam(108u, 1.0);
  runArtBuf(slap_sig);
  bool saw_slap_cc = false;
  for (size_t k = 0; k < out_cap.midi_statuses.size(); ++k) {
    if (out_cap.midi_statuses[k] == 0xB0u && out_cap.midi_d1[k] == 20u) saw_slap_cc = true;
  }
  REQUIRE_TRUE(saw_slap_cc, "Slap (CC mode) must emit MIDI CC#20 trigger");

  // Slide waveform -> CLAP_NOTE_EXPRESSION_TUNING + BRIGHTNESS + MIDI Pitch Bend (0xE0)
  std::vector<float> slide_sig(14400, 0.0f);
  double ph = 0.0;
  for (size_t i = 0; i < slide_sig.size(); ++i) {
    const double t = static_cast<double>(i) / 48000.0;
    const double u = (t > 0.06) ? std::min(1.0, (t - 0.06) / 0.14) : 0.0;
    const double freq = 55.0 * std::pow(73.42 / 55.0, u);
    ph += 6.283185307179586 * freq / 48000.0;
    slide_sig[i] = static_cast<float>(0.55 * (1.0 - std::exp(-t / 0.004)) *
                                      (0.75 * std::sin(ph) + 0.20 * std::sin(2.0 * ph)));
  }
  runArtBuf(slide_sig);
  bool saw_tune_bend = false, saw_pb_midi = false;
  for (size_t k = 0; k < out_cap.expr_ids.size(); ++k) {
    if (out_cap.expr_ids[k] == CLAP_NOTE_EXPRESSION_TUNING && std::fabs(out_cap.expr_vals[k]) >= 0.8) {
      saw_tune_bend = true;
    }
  }
  for (uint8_t st : out_cap.midi_statuses) {
    if (st == 0xE0u) saw_pb_midi = true;
  }
  REQUIRE_TRUE(saw_tune_bend && saw_pb_midi,
               "Slide must emit continuous CLAP_NOTE_EXPRESSION_TUNING and MIDI Pitch Bend (0xE0)");

  // Turn MIDI out back off
  flushParam(108u, 0.0);
  flushParam(100u, 0.0);
  en_midi.value = 0.0;
  ext_params->flush(plugin, &in_ev_list, &out_ev_list);

  const std::string sample_chart =
      "{\"schema\":\"nova.riff.chart.v1\",\"title\":\"Open Riff Demo\",\"instrument\":\"guitar\","
      "\"strings\":6,\"tuning\":[40,45,50,55,59,64],\"bpm\":134.0,\"beats_per_bar\":4,"
      "\"key\":\"F\",\"difficulty\":4,\"speed_pct\":100,\"start_beat\":32.0,\"end_beat\":48.0,"
      "\"bar_mastery\":{\"9\":{\"score_pct\":98.5,\"locked\":true}},"
      "\"events\":[{\"id\":0,\"beat\":32.0,\"dur\":1.0,\"is_chord\":true,\"chord_name\":\"F5\","
      "\"frets\":[1,3,3,-1,-1,-1],\"fingers\":[1,3,4,0,0,0],\"pitches\":[41,48,53],"
      "\"tech\":\"palm_mute\",\"bend_cents\":0,\"slide_to_fret\":-1}]}";

  REQUIRE_TRUE(host_ctx.request_callback_count.load() == 0 &&
                   host_ctx.mark_dirty_count.load() == 0,
               "host callback counts should start at 0");

  const std::string set_resp = sendIpcCommand(
      sock_path_1, "{\"cmd\":\"set_riff_chart\",\"chart\":" + sample_chart + "}");
  REQUIRE_TRUE(set_resp.find("\"ok\":true") != std::string::npos &&
                   set_resp.find("\"has_chart\":true") != std::string::npos,
               "set_riff_chart failed: " + set_resp);

  // Verify host->request_callback was triggered and on_main_thread invokes host_state->mark_dirty
  REQUIRE_TRUE(host_ctx.request_callback_count.load() == 1,
               "set_riff_chart must call host->request_callback(host)");
  REQUIRE_TRUE(host_ctx.mark_dirty_count.load() == 0,
               "mark_dirty must wait for main-thread callback");
  plugin->on_main_thread(plugin);
  REQUIRE_TRUE(host_ctx.mark_dirty_count.load() == 1,
               "on_main_thread must call host_state->mark_dirty(host)");

  // Verify oversize chart (>= 262144 bytes) is rejected without corrupting existing chart
  const std::string huge_str(kNovaRiffMaxChartBytes + 64, 'x');
  const std::string huge_resp =
      sendIpcCommand(sock_path_1, "{\"cmd\":\"set_riff_chart\",\"chart\":\"" + huge_str + "\"}");
  REQUIRE_TRUE(huge_resp.find("\"ok\":false") != std::string::npos,
               "oversize chart must be rejected");

  const std::string get_resp_1 = sendIpcCommand(sock_path_1, "{\"cmd\":\"get_riff_chart\"}");
  REQUIRE_TRUE(get_resp_1.find("\"ok\":true") != std::string::npos &&
                   get_resp_1.find("\"has_chart\":true") != std::string::npos &&
                   get_resp_1.find(sample_chart) != std::string::npos,
               "get_riff_chart mismatch after set_riff_chart");

  REQUIRE_TRUE((shm->flags.load(std::memory_order_acquire) & kFlagHasChart) != 0u,
               "SHM kFlagHasChart missing after set_riff_chart");
  REQUIRE_TRUE(shm->chart_len.load(std::memory_order_acquire) == sample_chart.size(),
               "SHM chart_len mismatch after set_riff_chart");
  REQUIRE_TRUE(std::string_view(shm->chart_json, sample_chart.size()) == sample_chart,
               "SHM chart_json mismatch after set_riff_chart");

  // -------------------------------------------------------------------------
  // Test 4: Full clap_plugin_state_t::save -> destroy -> scrub SHM ->
  //         fresh create/init/load -> get_riff_chart & SHM byte-for-byte parity
  // -------------------------------------------------------------------------
  ChunkedMemoryStream mem_stream;
  clap_ostream_t ostream{};
  ostream.ctx = &mem_stream;
  ostream.write = ChunkedMemoryStream::writeCb;

  REQUIRE_TRUE(ext_state->save(plugin, &ostream), "clap_plugin_state_t::save failed");
  REQUIRE_TRUE(mem_stream.buffer.size() == 9u + sample_chart.size(),
               "saved CLAP state size must be 9-byte NVRC header + UTF-8 JSON bytes");
  REQUIRE_TRUE(std::memcmp(mem_stream.buffer.data(), "NVRC", 4) == 0 &&
                   mem_stream.buffer[4] == 1u,
               "saved CLAP state magic/version mismatch");
  const uint32_t saved_len = static_cast<uint32_t>(mem_stream.buffer[5]) |
                             (static_cast<uint32_t>(mem_stream.buffer[6]) << 8) |
                             (static_cast<uint32_t>(mem_stream.buffer[7]) << 16) |
                             (static_cast<uint32_t>(mem_stream.buffer[8]) << 24);
  REQUIRE_TRUE(saved_len == sample_chart.size(), "saved little-endian byte_len mismatch");
  REQUIRE_TRUE(
      std::memcmp(mem_stream.buffer.data() + 9, sample_chart.data(), sample_chart.size()) == 0,
      "saved CLAP state payload mismatch");

  // Destroy instance 1 & verify its socket is cleaned up
  plugin->destroy(plugin);
  plugin = nullptr;
  REQUIRE_TRUE(!std::filesystem::exists(sock_path_1),
               "destroy() must unlink AF_UNIX IPC socket");

  // Wipe SHM chart fields completely to prove state->load() re-hydrates SHM on project open
  const uint64_t seq_before_reload = shm->chart_seq.load(std::memory_order_acquire);
  std::memset(shm->chart_json, 0, 512);
  shm->chart_len.store(0u, std::memory_order_release);
  shm->flags.fetch_and(~kFlagHasChart, std::memory_order_release);

  MockHostContext host_ctx_2;
  const clap_plugin_t* plugin2 =
      factory->create_plugin(factory, &host_ctx_2.host, "io.github.calebhat.nova-riff");
  REQUIRE_TRUE(plugin2 != nullptr && plugin2->init(plugin2), "fresh plugin2 create/init failed");

  const auto* ext_state_2 =
      static_cast<const clap_plugin_state_t*>(plugin2->get_extension(plugin2, CLAP_EXT_STATE));
  REQUIRE_TRUE(ext_state_2 != nullptr, "plugin2 state extension missing");

  clap_istream_t istream{};
  istream.ctx = &mem_stream;
  istream.read = ChunkedMemoryStream::readCb;

  REQUIRE_TRUE(ext_state_2->load(plugin2, &istream), "clap_plugin_state_t::load failed");

  // Immediately verify SHM chart_json + flags + chart_seq + ipc_sock_path hydration!
  const uint64_t seq_after_reload = shm->chart_seq.load(std::memory_order_acquire);
  REQUIRE_TRUE((seq_after_reload & 1ULL) == 0ULL && seq_after_reload > seq_before_reload,
               "SHM chart_seq seqlock did not advance cleanly on state->load()");
  REQUIRE_TRUE((shm->flags.load(std::memory_order_acquire) & kFlagHasChart) != 0u,
               "SHM kFlagHasChart not restored on state->load()");
  REQUIRE_TRUE(shm->chart_len.load(std::memory_order_acquire) == sample_chart.size(),
               "SHM chart_len not restored on state->load()");
  REQUIRE_TRUE(std::memcmp(shm->chart_json, sample_chart.data(), sample_chart.size()) == 0 &&
                   shm->chart_json[sample_chart.size()] == '\0',
               "SHM chart_json byte-for-byte persistence failed on state->load()");

  const std::string sock_path_2(shm->ipc_sock_path);
  REQUIRE_TRUE(!sock_path_2.empty() && sock_path_2 != sock_path_1 &&
                   std::filesystem::exists(sock_path_2),
               "plugin2 did not publish its fresh ipc_sock_path to SHM");

  const std::string get_resp_2 = sendIpcCommand(sock_path_2, "{\"cmd\":\"get_riff_chart\"}");
  REQUIRE_TRUE(get_resp_2.find("\"ok\":true") != std::string::npos &&
                   get_resp_2.find("\"has_chart\":true") != std::string::npos &&
                   get_resp_2.find(sample_chart) != std::string::npos,
               "plugin2 get_riff_chart did not match restored state");

  // -------------------------------------------------------------------------
  // Test 4b: set_riff_audits / get_riff_audits IPC + SHM audit_json + NVRC v2
  //          state persistence alongside nova.riff.chart.v1 + live DI telemetry
  // -------------------------------------------------------------------------
  const std::string sample_audits =
      "[{\"bar_index\":0,\"start_beat\":32.0,\"end_beat\":36.0,\"verdict\":\"KEEP\","
      "\"technique_score\":94.5,\"di_score\":98.0,\"short_cue\":\"Tight palm mute\","
      "\"amp_rig_hint\":\"guitar_cheerleader_punk\",\"di_flag\":\"OK\"},"
      "{\"bar_index\":1,\"start_beat\":36.0,\"end_beat\":40.0,\"verdict\":\"TIGHTEN\","
      "\"technique_score\":71.0,\"di_score\":92.0,\"short_cue\":\"Lighter grip (+17c sharp)\","
      "\"amp_rig_hint\":\"guitar_cheerleader_punk\",\"di_flag\":\"OK\"}]";

  const uint64_t gen_before_audits = shm->audit_generation.load(std::memory_order_acquire);
  const std::string set_aud_resp = sendIpcCommand(
      sock_path_2, "{\"cmd\":\"set_riff_audits\",\"overlays\":" + sample_audits + "}");
  REQUIRE_TRUE(set_aud_resp.find("\"ok\":true") != std::string::npos &&
                   set_aud_resp.find("\"has_audits\":true") != std::string::npos,
               "set_riff_audits failed: " + set_aud_resp);

  const uint64_t gen_after_audits = shm->audit_generation.load(std::memory_order_acquire);
  REQUIRE_TRUE(gen_after_audits > gen_before_audits, "SHM audit_generation did not advance");
  REQUIRE_TRUE((shm->flags.load(std::memory_order_acquire) & kFlagHasAudits) != 0u,
               "SHM kFlagHasAudits missing after set_riff_audits");
  std::string shm_audits;
  uint64_t read_gen = 0;
  REQUIRE_TRUE(readAuditJson(shm, shm_audits, &read_gen) && shm_audits == sample_audits &&
                   read_gen == gen_after_audits,
               "SHM readAuditJson mismatch after set_riff_audits");

  const std::string get_aud_resp = sendIpcCommand(sock_path_2, "{\"cmd\":\"get_riff_audits\"}");
  REQUIRE_TRUE(get_aud_resp.find("\"ok\":true") != std::string::npos &&
                   get_aud_resp.find("\"has_audits\":true") != std::string::npos &&
                   get_aud_resp.find(sample_audits) != std::string::npos,
               "get_riff_audits mismatch: " + get_aud_resp);

  // Save NVRC v2 state (chart + audits), scrub SHM, load into plugin3 & verify both restore!
  ChunkedMemoryStream v2_stream;
  clap_ostream_t v2_ostream{};
  v2_ostream.ctx = &v2_stream;
  v2_ostream.write = ChunkedMemoryStream::writeCb;
  REQUIRE_TRUE(ext_state_2->save(plugin2, &v2_ostream), "NVRC v2 stateSave failed");
  REQUIRE_TRUE(v2_stream.buffer.size() == 9u + sample_chart.size() + 4u + sample_audits.size() &&
                   v2_stream.buffer[4] == 2u,
               "NVRC v2 header/size mismatch");

  // Live DI telemetry check in plugin2 process() (clipping + peak hold!)
  REQUIRE_TRUE(plugin2->activate(plugin2, 48000.0, 1, 256), "plugin2 activate failed");
  REQUIRE_TRUE(plugin2->start_processing(plugin2), "plugin2 start_processing failed");
  std::vector<float> hot_l(256, 0.998f);
  std::vector<float> hot_r(256, 0.0f);
  std::vector<float> hot_out_l(256, 0.0f);
  std::vector<float> hot_out_r(256, 0.0f);
  float* hot_in_p[2] = {hot_l.data(), hot_r.data()};
  float* hot_out_p[2] = {hot_out_l.data(), hot_out_r.data()};
  clap_audio_buffer_t hot_in{};
  hot_in.data32 = hot_in_p;
  hot_in.channel_count = 2;
  clap_audio_buffer_t hot_out{};
  hot_out.data32 = hot_out_p;
  hot_out.channel_count = 2;
  clap_process_t hot_proc{};
  hot_proc.steady_time = 256000;
  hot_proc.frames_count = 256;
  hot_proc.transport = &transport;
  hot_proc.audio_inputs = &hot_in;
  hot_proc.audio_outputs = &hot_out;
  hot_proc.audio_inputs_count = 1;
  hot_proc.audio_outputs_count = 1;
  REQUIRE_TRUE(plugin2->process(plugin2, &hot_proc) == CLAP_PROCESS_CONTINUE, "hot process failed");
  REQUIRE_TRUE(shm->di_clipped_count.load(std::memory_order_relaxed) == 256u &&
                   shm->di_peak_hold_dbfs.load(std::memory_order_relaxed) > -0.1f,
               "SHM live DI telemetry did not record clipped peak hold");
  plugin2->stop_processing(plugin2);
  plugin2->deactivate(plugin2);

  // Scrub SHM & verify plugin3 restores both chart and audits from NVRC v2 state!
  std::memset(shm->chart_json, 0, 256);
  std::memset(shm->audit_json, 0, 256);
  shm->flags.fetch_and(~(kFlagHasChart | kFlagHasAudits), std::memory_order_release);

  MockHostContext host_ctx_3;
  const clap_plugin_t* plugin3 =
      factory->create_plugin(factory, &host_ctx_3.host, "io.github.calebhat.nova-riff");
  REQUIRE_TRUE(plugin3 != nullptr && plugin3->init(plugin3), "plugin3 create/init failed");
  const auto* ext_state_3 =
      static_cast<const clap_plugin_state_t*>(plugin3->get_extension(plugin3, CLAP_EXT_STATE));
  clap_istream_t v2_istream{};
  v2_istream.ctx = &v2_stream;
  v2_istream.read = ChunkedMemoryStream::readCb;
  REQUIRE_TRUE(ext_state_3->load(plugin3, &v2_istream), "NVRC v2 stateLoad failed");
  std::string restored_audits;
  REQUIRE_TRUE(readAuditJson(shm, restored_audits) && restored_audits == sample_audits,
               "NVRC v2 stateLoad did not restore SHM audit_json");
  REQUIRE_TRUE(std::memcmp(shm->chart_json, sample_chart.data(), sample_chart.size()) == 0,
               "NVRC v2 stateLoad did not restore SHM chart_json");
  plugin3->destroy(plugin3);

  // -------------------------------------------------------------------------
  // Test 5: Optional floating clap_plugin_gui_t launcher (NOVA_RIFF_APP_BIN)
  // -------------------------------------------------------------------------
  const auto* ext_gui_2 =
      static_cast<const clap_plugin_gui_t*>(plugin2->get_extension(plugin2, CLAP_EXT_GUI));
  const char* pref_api = nullptr;
  bool pref_floating = false;
  REQUIRE_TRUE(ext_gui_2->get_preferred_api(plugin2, &pref_api, &pref_floating),
               "get_preferred_api failed");
  REQUIRE_TRUE(pref_api != nullptr && std::strcmp(pref_api, CLAP_WINDOW_API_X11) == 0 &&
                   pref_floating,
               "preferred GUI API must be floating X11");
  ::setenv("NOVA_RIFF_APP_BIN", "/bin/true", 1);
  REQUIRE_TRUE(ext_gui_2->create(plugin2, CLAP_WINDOW_API_X11, true), "gui->create failed");
  REQUIRE_TRUE(ext_gui_2->show(plugin2), "gui->show detached spawn failed");
  REQUIRE_TRUE(ext_gui_2->hide(plugin2), "gui->hide failed");
  ext_gui_2->destroy(plugin2);

  plugin2->destroy(plugin2);
  REQUIRE_TRUE(!std::filesystem::exists(sock_path_2), "plugin2 socket not cleaned up");

  ::munmap(shm, sizeof(NovaRiffShm));
  entry->deinit();
  ::dlclose(dso);

  std::cout << "[PASS] test_clap_plugin: 0.0 stereo/mono pass-through, /dev/shm/nova-riff-sync "
               "seqlock & DI ring parity, AF_UNIX IPC + mark_dirty, and NVRC v1 state round-trip "
               "all verified!"
            << std::endl;
  return 0;
}
