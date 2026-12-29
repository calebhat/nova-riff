#include "nova_riff_highway.h"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace nova_riff {

namespace {

std::atomic<uint64_t> gRpcReqSeq{1};

bool writeAllWithTimeout(int fd, std::string_view payload, int timeout_ms) {
    size_t sent = 0;
    while (sent < payload.size()) {
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLOUT;
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr <= 0) return false;
        ssize_t n = send(fd, payload.data() + sent, payload.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool readLineWithTimeout(int fd, std::string& out_line, int timeout_ms) {
    out_line.clear();
    char buf[4096];
    while (out_line.size() < 8 * 1024 * 1024) {
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLIN;
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr <= 0) return false;
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) break;
        out_line.append(buf, static_cast<size_t>(n));
        size_t nl = out_line.find('\n');
        if (nl != std::string::npos) {
            out_line.resize(nl);
            return true;
        }
    }
    return !out_line.empty();
}

bool isBenchmarkMode() {
    const char* env = std::getenv("NOVA_BENCHMARK_RUN");
    return env && (std::strcmp(env, "1") == 0 || std::strcmp(env, "true") == 0);
}

bool isSafeVerifyProject(std::string_view proj_name) {
    return proj_name.rfind("_NOVA_SWARM_VERIFY", 0) == 0;
}

int connectUnixWithTimeout(const std::string& sock_path, int timeout_ms, std::string* err) {
    if (sock_path.empty() || sock_path.size() >= sizeof(sockaddr_un::sun_path)) {
        if (err) *err = "invalid AF_UNIX socket path";
        return -1;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (err) *err = "socket(AF_UNIX) failed";
        return -1;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);

    int rc = connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        if (err) *err = "connect(AF_UNIX) failed: " + sock_path;
        close(fd);
        return -1;
    }
    if (rc < 0) {
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLOUT;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            if (err) *err = "connect(AF_UNIX) timed out";
            close(fd);
            return -1;
        }
        int so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) < 0 || so_err != 0) {
            if (err) *err = "AF_UNIX socket error";
            close(fd);
            return -1;
        }
    }
    return fd;
}

std::string resolveNovaRiffCliPath() {
    if (const char* env_bin = std::getenv("NOVA_RIFF_CLI_BIN"); env_bin && env_bin[0]) {
        return env_bin;
    }
    char exe_buf[4096] = {0};
    ssize_t len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (len > 0) {
        std::string exe_path(exe_buf, static_cast<size_t>(len));
        size_t slash = exe_path.find_last_of('/');
        if (slash != std::string::npos) {
            std::string dir = exe_path.substr(0, slash);
            std::string sibling = dir + "/nova-riff";
            if (access(sibling.c_str(), X_OK) == 0) return sibling;
            std::string repo_bin = dir + "/../../bin/nova-riff";
            if (access(repo_bin.c_str(), X_OK) == 0) return repo_bin;
        }
    }
    if (access("bin/nova-riff", X_OK) == 0) return "bin/nova-riff";
    return "nova-riff";
}

std::string trimWhitespace(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string resolveBridgeToken(const std::string& override_tok) {
    if (!override_tok.empty()) return override_tok;
    if (const char* env_tok = std::getenv("AGENT_BRIDGE_FOR_BITWIG_TOKEN"); env_tok && env_tok[0]) {
        std::string t = trimWhitespace(env_tok);
        if (!t.empty()) return t;
    }
    const char* home = std::getenv("HOME");
    if (!home || !home[0]) return {};
    const std::string candidates[2] = {
        std::string(home) + "/.config/agent-bridge-for-bitwig/bridge-token",
        std::string(home) + "/.local/share/agent-bridge-for-bitwig/bridge-token",
    };
    for (const auto& path : candidates) {
        std::ifstream in(path);
        if (!in.is_open()) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string t = trimWhitespace(ss.str());
        if (!t.empty()) return t;
    }
    return {};
}

bool udpBridgeRequest(int fd,
                      const struct sockaddr_in& target,
                      uint16_t reply_port,
                      const std::string& token,
                      const std::string& req_id,
                      const std::string& method,
                      const JsonValue& params,
                      JsonValue& out_payload,
                      int timeout_ms) {
    JsonValue pkt = JsonValue::makeObject();
    pkt.set("protocol", JsonValue::makeString("agent-bridge-for-bitwig/1"));
    pkt.set("token", JsonValue::makeString(token));
    pkt.set("id", JsonValue::makeString(req_id));
    pkt.set("method", JsonValue::makeString(method));
    pkt.set("params", params);
    pkt.set("replyPort", JsonValue::makeInt(static_cast<int>(reply_port)));
    pkt.set("timeoutMs", JsonValue::makeInt(std::clamp(timeout_ms, 50, 5000)));

    std::string wire = pkt.dump(false);
    ssize_t sent = sendto(fd, wire.data(), wire.size(), 0,
                          reinterpret_cast<const struct sockaddr*>(&target), sizeof(target));
    if (sent != static_cast<ssize_t>(wire.size())) {
        return false;
    }

    char buf[65536];
    for (int tries = 0; tries < 8; ++tries) {
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            return false;
        }
        ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
        if (n <= 0) return false;
        buf[n] = '\0';

        JsonValue doc;
        if (!JsonValue::parse(std::string_view(buf, static_cast<size_t>(n)), doc, nullptr) || !doc.isObject()) {
            continue;
        }
        const auto* proto = doc.find("protocol");
        const auto* id = doc.find("id");
        if (!proto || proto->asString("") != "agent-bridge-for-bitwig/1") continue;
        if (!id || id->asString("") != req_id) continue;
        const auto* ok = doc.find("ok");
        if (!ok || !ok->asBool(false)) return false;
        if (const auto* pl = doc.find("payload"); pl && pl->isObject()) {
            out_payload = *pl;
        } else {
            out_payload = JsonValue::makeObject();
        }
        return true;
    }
    return false;
}

} // namespace

BitwigRpcClient::BitwigRpcClient(std::string host, int port)
    : host_(std::move(host)), port_(port) {
    if (port_ == 61172) {
        if (const char* env_host = std::getenv("BITWIG_AGENT_HOST"); env_host && env_host[0]) {
            host_ = env_host;
        }
        if (const char* env_port = std::getenv("BITWIG_AGENT_PORT"); env_port && env_port[0]) {
            int p = std::atoi(env_port);
            if (p >= 1 && p <= 65535) port_ = p;
        }
    }
    if (const char* uhost = std::getenv("AGENT_BRIDGE_FOR_BITWIG_HOST"); uhost && uhost[0]) {
        udp_host_ = uhost;
    }
    if (const char* uport = std::getenv("AGENT_BRIDGE_FOR_BITWIG_PORT"); uport && uport[0]) {
        int p = std::atoi(uport);
        if (p >= 1 && p <= 65535) udp_port_ = p;
    }
}

void BitwigRpcClient::setEndpoint(std::string host, int port) {
    host_ = std::move(host);
    port_ = port;
}

void BitwigRpcClient::setUdpEndpoint(std::string host, int port, std::string token_override) {
    udp_host_ = std::move(host);
    udp_port_ = port;
    udp_token_override_ = std::move(token_override);
}

bool BitwigRpcClient::sendRpc(const std::string& method,
                              const JsonValue& params,
                              JsonValue& out_reply,
                              int timeout_ms,
                              std::string* err) const {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (err) *err = "socket(AF_INET) failed";
        return false;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    if (inet_pton(AF_INET, host_.c_str(), &addr.sin_addr) != 1) {
        if (err) *err = "invalid IPv4 host: " + host_;
        close(fd);
        return false;
    }

    int rc = connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        if (err) *err = "Bitwig bridge not listening on " + host_ + ":" + std::to_string(port_);
        close(fd);
        return false;
    }
    if (rc < 0) {
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLOUT;
        if (poll(&pfd, 1, std::min(timeout_ms, 200)) <= 0) {
            if (err) *err = "Bitwig bridge connect timeout";
            close(fd);
            return false;
        }
        int so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) < 0 || so_err != 0) {
            if (err) *err = "Bitwig bridge refused connection";
            close(fd);
            return false;
        }
    }

    uint64_t seq = gRpcReqSeq.fetch_add(1, std::memory_order_relaxed);
    JsonValue req = JsonValue::makeObject();
    req.set("id", JsonValue::makeString("nova-riff-" + std::to_string(seq)));
    req.set("protocol", JsonValue::makeString("0.5"));
    req.set("method", JsonValue::makeString(method));
    req.set("params", params);
    req.set("timeoutMs", JsonValue::makeInt(std::clamp(timeout_ms, 100, 10000)));

    std::string wire = req.dump(false) + "\n";
    if (!writeAllWithTimeout(fd, wire, timeout_ms)) {
        if (err) *err = "failed sending RPC request to Bitwig bridge";
        close(fd);
        return false;
    }

    std::string reply_line;
    bool got = readLineWithTimeout(fd, reply_line, timeout_ms);
    close(fd);
    if (!got) {
        if (err) *err = "timed out reading RPC response from Bitwig bridge";
        return false;
    }

    if (!JsonValue::parse(reply_line, out_reply, err)) {
        return false;
    }
    if (const JsonValue* e = out_reply.find("error"); e && e->isObject()) {
        if (err) {
            const auto* msg = e->find("message");
            *err = msg ? msg->asString("Bitwig RPC error") : "Bitwig RPC error";
        }
        return false;
    }
    return true;
}

BitwigRpcClient::TransportStatus BitwigRpcClient::getTransport(int timeout_ms) const {
    TransportStatus st;
    JsonValue reply;
    if (!sendRpc("transport.get", JsonValue::makeObject(), reply, timeout_ms, nullptr)) {
        return st;
    }
    const JsonValue* res = reply.find("result");
    if (!res || !res->isObject()) return st;

    st.ok = true;
    if (const auto* v = res->find("projectName")) st.project_name = v->asString("");
    if (const auto* v = res->find("playing")) st.playing = v->asBool(false);
    if (const auto* v = res->find("tempo")) st.tempo = v->asDouble(120.0);
    if (const auto* v = res->find("position")) st.position = v->asDouble(0.0);
    if (const auto* v = res->find("loopEnabled")) st.loop_enabled = v->asBool(false);
    if (const auto* lp = res->find("loop"); lp && lp->isObject()) {
        if (const auto* s = lp->find("start")) st.loop_start = s->asDouble(0.0);
        if (const auto* l = lp->find("length")) st.loop_length = l->asDouble(16.0);
    }
    return st;
}

bool BitwigRpcClient::checkMutationAllowed(std::string* err) const {
    if (!isBenchmarkMode()) return true;
    TransportStatus st = getTransport(250);
    if (!st.ok) {
        if (err) *err = "refusing Bitwig mutation in NOVA_BENCHMARK_RUN=1 (transport unreachable)";
        return false;
    }
    if (!isSafeVerifyProject(st.project_name)) {
        if (err) *err = "refusing Bitwig mutation in NOVA_BENCHMARK_RUN=1 on non-verify project";
        return false;
    }
    return true;
}

bool BitwigRpcClient::setPlaying(bool playing, std::string* err) const {
    if (!checkMutationAllowed(err)) return false;
    JsonValue params = JsonValue::makeObject();
    params.set("playing", JsonValue::makeBool(playing));
    JsonValue reply;
    return sendRpc("transport.set", params, reply, 1500, err);
}

bool BitwigRpcClient::tryUdpTogglePlaying(bool* out_new_playing, int timeout_ms, std::string* err) const {
    if (udp_port_ < 1 || udp_port_ > 65535) {
        if (err) *err = "UDP bridge disabled";
        return false;
    }
    const std::string token = resolveBridgeToken(udp_token_override_);
    if (token.empty()) {
        if (err) *err = "Agent Bridge UDP token unavailable";
        return false;
    }

    struct sockaddr_in target {};
    target.sin_family = AF_INET;
    target.sin_port = htons(static_cast<uint16_t>(udp_port_));
    if (inet_pton(AF_INET, udp_host_.c_str(), &target.sin_addr) != 1) {
        if (err) *err = "invalid Agent Bridge UDP host";
        return false;
    }

    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (err) *err = "socket(AF_INET, SOCK_DGRAM) failed";
        return false;
    }

    struct sockaddr_in local_addr {};
    local_addr.sin_family = AF_INET;
    local_addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &local_addr.sin_addr);
    if (bind(fd, reinterpret_cast<struct sockaddr*>(&local_addr), sizeof(local_addr)) < 0) {
        close(fd);
        if (err) *err = "UDP bind failed";
        return false;
    }
    socklen_t addr_len = sizeof(local_addr);
    if (getsockname(fd, reinterpret_cast<struct sockaddr*>(&local_addr), &addr_len) < 0) {
        close(fd);
        if (err) *err = "UDP getsockname failed";
        return false;
    }
    const uint16_t reply_port = ntohs(local_addr.sin_port);
    const uint64_t seq = gRpcReqSeq.fetch_add(1, std::memory_order_relaxed);

    JsonValue status_payload;
    if (!udpBridgeRequest(fd, target, reply_port, token,
                          "nova-riff-sp-" + std::to_string(seq) + "-1",
                          "status", JsonValue::makeObject(), status_payload, timeout_ms)) {
        close(fd);
        if (err) *err = "Agent Bridge UDP status unreachable";
        return false;
    }

    bool playing = false;
    if (const auto* tr = status_payload.find("transport"); tr && tr->isObject()) {
        if (const auto* pl = tr->find("playing")) {
            playing = pl->asBool(false);
        }
    }

    const bool next_playing = !playing;
    JsonValue set_params = JsonValue::makeObject();
    set_params.set("playback", JsonValue::makeString(next_playing ? "play" : "stop"));
    JsonValue ack_payload;
    bool ok = udpBridgeRequest(fd, target, reply_port, token,
                               "nova-riff-sp-" + std::to_string(seq) + "-2",
                               "transport", set_params, ack_payload, timeout_ms);
    close(fd);
    if (ok && out_new_playing) {
        *out_new_playing = next_playing;
    }
    return ok;
}

bool BitwigRpcClient::togglePlaying(bool* out_new_playing, int timeout_ms, std::string* err) const {
    if (!checkMutationAllowed(err)) return false;

    // 1. Primary path: Bitwig native agent NDJSON TCP (:61172)
    TransportStatus st = getTransport(timeout_ms);
    if (st.ok) {
        const bool next_playing = !st.playing;
        JsonValue params = JsonValue::makeObject();
        params.set("playing", JsonValue::makeBool(next_playing));
        JsonValue reply;
        if (sendRpc("transport.set", params, reply, std::max(timeout_ms, 400), err)) {
            if (out_new_playing) *out_new_playing = next_playing;
            return true;
        }
    }

    // 2. Fallback path: Agent Bridge for Bitwig UDP (:50701)
    return tryUdpTogglePlaying(out_new_playing, timeout_ms, err);
}

HostTransportSyncResult syncHostTransportToHud(HostTransportSyncState& state,
                                               bool shm_fresh,
                                               bool snap_playing,
                                               bool current_hud_playing) noexcept {
    HostTransportSyncResult res{};
    if (shm_fresh) {
        const bool falling_edge = state.prev_host_playing && !snap_playing;
        res.stop_triggered = falling_edge;
        res.host_connected = true;
        res.is_playing = snap_playing;
        state.prev_shm_fresh = true;
        state.prev_host_playing = snap_playing;
        return res;
    }

    // SHM just transitioned from active -> stale/stopped (e.g. Bitwig suspended plugin or stopped engine):
    // immediately halt local playback so NOVA Riff NEVER continues running on standalone clock behind a stopped DAW!
    if (state.prev_shm_fresh) {
        res.stop_triggered = state.prev_host_playing || current_hud_playing;
        res.host_connected = false;
        res.is_playing = false;
        state.prev_shm_fresh = false;
        state.prev_host_playing = false;
        return res;
    }

    // Pure offline standalone mode (never synced to an active SHM tap)
    res.stop_triggered = false;
    res.host_connected = false;
    res.is_playing = current_hud_playing;
    return res;
}

SpacebarToggleOutcome handleSpacebarPlayPause(const BitwigRpcClient& rpc,
                                              bool current_playing,
                                              int timeout_ms,
                                              std::string* err) {
    SpacebarToggleOutcome out{};
    bool bitwig_new_play = !current_playing;
    if (rpc.togglePlaying(&bitwig_new_play, timeout_ms, err)) {
        out.toggled_bitwig = true;
        out.new_playing = bitwig_new_play;
        return out;
    }
    out.toggled_bitwig = false;
    out.new_playing = !current_playing;
    return out;
}

bool BitwigRpcClient::setLoopAndPosition(double start_beat,
                                         double length_beats,
                                         bool move_playhead,
                                         std::string* err) const {
    if (!checkMutationAllowed(err)) return false;
    start_beat = std::max(0.0, start_beat);
    length_beats = std::max(1.0, length_beats);

    JsonValue loop_obj = JsonValue::makeObject();
    loop_obj.set("start", JsonValue::makeNumber(start_beat));
    loop_obj.set("length", JsonValue::makeNumber(length_beats));

    JsonValue params = JsonValue::makeObject();
    params.set("loopEnabled", JsonValue::makeBool(true));
    params.set("loop", std::move(loop_obj));
    if (move_playhead) {
        params.set("position", JsonValue::makeNumber(start_beat));
    }
    JsonValue reply;
    return sendRpc("transport.set", params, reply, 1500, err);
}

bool BitwigRpcClient::setTempo(double bpm, std::string* err) const {
    if (!checkMutationAllowed(err)) return false;
    JsonValue params = JsonValue::makeObject();
    params.set("tempo", JsonValue::makeNumber(std::clamp(bpm, 20.0, 666.0)));
    JsonValue reply;
    return sendRpc("transport.set", params, reply, 1500, err);
}

bool BitwigRpcClient::pushChartToVstSocket(const std::string& ipc_sock_path,
                                           const RiffChart& chart,
                                           std::string* err) {
    if (ipc_sock_path.empty()) {
        if (err) *err = "empty VST3/CLAP ipc_sock_path";
        return false;
    }
    if (isBenchmarkMode()) {
        const char* allow_env = std::getenv("NOVA_RIFF_ALLOW_BENCH_IPC");
        bool explicit_allow = allow_env && std::strcmp(allow_env, "1") == 0;
        bool looks_test_sock = (ipc_sock_path.find("test") != std::string::npos ||
                                ipc_sock_path.find("verify") != std::string::npos ||
                                ipc_sock_path.find("swarm") != std::string::npos);
        if (!explicit_allow && !looks_test_sock) {
            if (err) *err = "refusing live plugin IPC mutation while NOVA_BENCHMARK_RUN=1";
            return false;
        }
    }

    int fd = connectUnixWithTimeout(ipc_sock_path, 250, err);
    if (fd < 0) return false;

    JsonValue cmd = JsonValue::makeObject();
    cmd.set("cmd", JsonValue::makeString("set_riff_chart"));
    cmd.set("chart", chart.toJsonValue());
    std::string wire = cmd.dump(false) + "\n";

    if (!writeAllWithTimeout(fd, wire, 350)) {
        if (err) *err = "failed writing set_riff_chart to AF_UNIX socket";
        close(fd);
        return false;
    }

    std::string line;
    bool got = readLineWithTimeout(fd, line, 350);
    close(fd);
    if (!got) {
        if (err) *err = "no acknowledgment from plugin AF_UNIX socket";
        return false;
    }

    JsonValue resp;
    if (!JsonValue::parse(line, resp, err)) return false;
    if (const auto* ok = resp.find("ok"); ok && !ok->asBool(false)) {
        if (err) {
            const auto* e = resp.find("error");
            *err = e ? e->asString("set_riff_chart failed") : "set_riff_chart failed";
        }
        return false;
    }
    return true;
}

bool BitwigRpcClient::pullChartFromVstSocket(const std::string& ipc_sock_path,
                                             RiffChart& out_chart,
                                             uint64_t* out_seq,
                                             std::string* err) {
    int fd = connectUnixWithTimeout(ipc_sock_path, 250, err);
    if (fd < 0) return false;

    std::string wire = "{\"cmd\":\"get_riff_chart\"}\n";
    if (!writeAllWithTimeout(fd, wire, 300)) {
        if (err) *err = "failed writing get_riff_chart";
        close(fd);
        return false;
    }

    std::string line;
    bool got = readLineWithTimeout(fd, line, 350);
    close(fd);
    if (!got) {
        if (err) *err = "timed out reading get_riff_chart";
        return false;
    }

    JsonValue resp;
    if (!JsonValue::parse(line, resp, err)) return false;
    if (const auto* hc = resp.find("has_chart"); hc && !hc->asBool(false)) {
        if (err) *err = "plugin instance reports has_chart=false";
        return false;
    }
    if (out_seq) {
        if (const auto* cs = resp.find("chart_seq")) {
            *out_seq = static_cast<uint64_t>(std::max(0, cs->asInt(0)));
        }
    }
    const JsonValue* chart_node = resp.find("chart");
    if (!chart_node) {
        if (err) *err = "missing chart field in get_riff_chart reply";
        return false;
    }
    if (chart_node->isString()) {
        return RiffChart::parseFromJson(chart_node->str_val, out_chart, err);
    }
    return RiffChart::fromJsonValue(*chart_node, out_chart, err);
}

bool BitwigRpcClient::triggerCliDropComp(const std::string& wav_path,
                                         const std::string& track_name,
                                         double start_beat,
                                         double end_beat,
                                         bool replace_loop,
                                         std::string* out_json,
                                         std::string* err) {
    std::string cli = resolveNovaRiffCliPath();
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) {
        if (err) *err = "pipe() failed";
        return false;
    }

    char start_buf[64];
    char end_buf[64];
    std::snprintf(start_buf, sizeof(start_buf), "%.4f", start_beat);
    std::snprintf(end_buf, sizeof(end_buf), "%.4f", end_beat);
    std::string trk = track_name.empty() ? "Live Guitar" : track_name;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        if (err) *err = "fork() failed";
        return false;
    }

    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pipefd[1]);

        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(cli.c_str()));
        argv.push_back(const_cast<char*>("drop-comp"));
        argv.push_back(const_cast<char*>("--wav"));
        argv.push_back(const_cast<char*>(wav_path.c_str()));
        argv.push_back(const_cast<char*>("--track"));
        argv.push_back(const_cast<char*>(trk.c_str()));
        argv.push_back(const_cast<char*>("--start-beat"));
        argv.push_back(start_buf);
        argv.push_back(const_cast<char*>("--end-beat"));
        argv.push_back(end_buf);
        if (replace_loop) {
            argv.push_back(const_cast<char*>("--replace-loop"));
        }
        argv.push_back(const_cast<char*>("--json"));
        argv.push_back(nullptr);

        execvp(cli.c_str(), argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    std::string captured;
    char buf[2048];
    ssize_t n = 0;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
        captured.append(buf, static_cast<size_t>(n));
    }
    close(pipefd[0]);

    int wstatus = 0;
    waitpid(pid, &wstatus, 0);
    if (out_json) *out_json = captured;

    if (!WIFEXITED(wstatus) || WEXITSTATUS(wstatus) != 0) {
        if (err) *err = "nova-riff drop-comp exited with status " + std::to_string(WEXITSTATUS(wstatus));
        return false;
    }
    return true;
}

} // namespace nova_riff
