#include "nova_riff_highway.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace nova_riff {

namespace {
constexpr size_t kPwRingCapacity = 65536; // power of 2 (~1.36s at 48 kHz)
constexpr size_t kPwRingMask = kPwRingCapacity - 1;

std::once_flag gPwInitOnce;
} // namespace

struct PipeWireCapture::Impl {
    pw_thread_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    spa_hook stream_listener {};
    std::atomic<bool> active{false};
    std::string target_port = "capture_AUX2";

    alignas(64) std::array<float, kPwRingCapacity> ring {};
    alignas(64) std::atomic<uint64_t> write_pos{0};
    alignas(64) std::atomic<uint64_t> read_pos{0};
    std::atomic<float> last_peak{0.0f};

    static void onStateChanged(void* userdata,
                               enum pw_stream_state /*old_state*/,
                               enum pw_stream_state state,
                               const char* /*error*/) {
        auto* self = static_cast<Impl*>(userdata);
        self->active.store(state == PW_STREAM_STATE_STREAMING || state == PW_STREAM_STATE_PAUSED,
                           std::memory_order_release);
    }

    static void onProcess(void* userdata) {
        auto* self = static_cast<Impl*>(userdata);
        if (!self->stream) return;

        pw_buffer* b = pw_stream_dequeue_buffer(self->stream);
        if (!b) return;

        spa_buffer* buf = b->buffer;
        if (buf && buf->n_datas > 0 && buf->datas[0].data && buf->datas[0].chunk) {
            const uint8_t* raw = static_cast<const uint8_t*>(buf->datas[0].data) + buf->datas[0].chunk->offset;
            uint32_t bytes = buf->datas[0].chunk->size;
            uint32_t stride = buf->datas[0].chunk->stride > 0
                                  ? static_cast<uint32_t>(buf->datas[0].chunk->stride)
                                  : static_cast<uint32_t>(sizeof(float));
            size_t frames = (stride > 0) ? (bytes / stride) : 0;

            uint64_t w = self->write_pos.load(std::memory_order_relaxed);
            uint64_t r = self->read_pos.load(std::memory_order_acquire);
            float peak = 0.0f;

            for (size_t i = 0; i < frames; ++i) {
                float s = 0.0f;
                std::memcpy(&s, raw + i * stride, sizeof(float));
                if (!std::isfinite(s)) s = 0.0f;
                float a = std::fabs(s);
                if (a > peak) peak = a;
                if ((w - r) < kPwRingCapacity) {
                    self->ring[w & kPwRingMask] = s;
                    ++w;
                }
            }
            self->write_pos.store(w, std::memory_order_release);
            self->last_peak.store(peak, std::memory_order_relaxed);
        }

        pw_stream_queue_buffer(self->stream, b);
    }
};

PipeWireCapture::PipeWireCapture() : impl_(new Impl()) {}

PipeWireCapture::~PipeWireCapture() {
    stop();
    delete impl_;
    impl_ = nullptr;
}

bool PipeWireCapture::start(const std::string& instrument, uint32_t sample_rate, std::string* err) {
    stop();

    if (const char* bench = std::getenv("NOVA_BENCHMARK_RUN"); bench && std::strcmp(bench, "1") == 0) {
        if (err) *err = "PipeWire capture skipped in NOVA_BENCHMARK_RUN=1";
        return false;
    }

    std::call_once(gPwInitOnce, []() { pw_init(nullptr, nullptr); });

    // UMC404HD convention: Mono Electric Guitar on Input 3 (capture_AUX2), Electric Bass on Input 2 (capture_AUX1)
    impl_->target_port = (instrument == "bass") ? "capture_AUX1" : "capture_AUX2";
    impl_->write_pos.store(0, std::memory_order_relaxed);
    impl_->read_pos.store(0, std::memory_order_relaxed);

    impl_->loop = pw_thread_loop_new("nova-riff-pw", nullptr);
    if (!impl_->loop) {
        if (err) *err = "pw_thread_loop_new failed";
        return false;
    }

    pw_thread_loop_lock(impl_->loop);

    char latency_str[32];
    std::snprintf(latency_str, sizeof(latency_str), "128/%u", sample_rate > 0 ? sample_rate : 48000u);

    pw_properties* props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Music",
        PW_KEY_APP_NAME, "NOVA Riff",
        PW_KEY_NODE_NAME, "nova_riff_di_capture",
        PW_KEY_NODE_LATENCY, latency_str,
        PW_KEY_STREAM_CAPTURE_SINK, "false",
        nullptr);

    if (const char* target_env = std::getenv("NOVA_RIFF_PW_TARGET"); target_env && target_env[0]) {
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, target_env);
    }

    static const pw_stream_events kEvents = []() {
        pw_stream_events ev {};
        ev.version = PW_VERSION_STREAM_EVENTS;
        ev.state_changed = &Impl::onStateChanged;
        ev.process = &Impl::onProcess;
        return ev;
    }();

    impl_->stream = pw_stream_new_simple(
        pw_thread_loop_get_loop(impl_->loop),
        "nova-riff-di",
        props,
        &kEvents,
        impl_);

    if (!impl_->stream) {
        pw_thread_loop_unlock(impl_->loop);
        pw_thread_loop_destroy(impl_->loop);
        impl_->loop = nullptr;
        if (err) *err = "pw_stream_new_simple failed";
        return false;
    }

    uint8_t param_buf[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(param_buf, sizeof(param_buf));
    spa_audio_info_raw raw_info {};
    raw_info.format = SPA_AUDIO_FORMAT_F32;
    raw_info.channels = 1;
    raw_info.rate = (sample_rate > 0) ? sample_rate : 48000u;
    raw_info.position[0] = SPA_AUDIO_CHANNEL_MONO;

    const spa_pod* params[1];
    params[0] = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &raw_info);

    int rc = pw_stream_connect(
        impl_->stream,
        PW_DIRECTION_INPUT,
        PW_ID_ANY,
        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT |
                                     PW_STREAM_FLAG_MAP_BUFFERS |
                                     PW_STREAM_FLAG_RT_PROCESS),
        params,
        1);

    pw_thread_loop_unlock(impl_->loop);

    if (rc < 0) {
        stop();
        if (err) *err = "pw_stream_connect failed";
        return false;
    }

    if (pw_thread_loop_start(impl_->loop) < 0) {
        stop();
        if (err) *err = "pw_thread_loop_start failed";
        return false;
    }
    return true;
}

void PipeWireCapture::stop() {
    if (!impl_) return;
    if (impl_->loop) {
        pw_thread_loop_stop(impl_->loop);
    }
    if (impl_->stream) {
        pw_stream_destroy(impl_->stream);
        impl_->stream = nullptr;
    }
    if (impl_->loop) {
        pw_thread_loop_destroy(impl_->loop);
        impl_->loop = nullptr;
    }
    impl_->active.store(false, std::memory_order_release);
}

bool PipeWireCapture::isActive() const {
    return impl_ && impl_->active.load(std::memory_order_acquire);
}

std::string PipeWireCapture::targetPortName() const {
    return impl_ ? impl_->target_port : "capture_AUX2";
}

size_t PipeWireCapture::drainSamples(float* dst, size_t max_frames) {
    if (!impl_ || !dst || max_frames == 0) return 0;
    uint64_t r = impl_->read_pos.load(std::memory_order_relaxed);
    uint64_t w = impl_->write_pos.load(std::memory_order_acquire);
    size_t avail = static_cast<size_t>(w - r);
    size_t take = std::min(avail, max_frames);
    for (size_t i = 0; i < take; ++i) {
        dst[i] = impl_->ring[(r + i) & kPwRingMask];
    }
    impl_->read_pos.store(r + take, std::memory_order_release);
    return take;
}

float PipeWireCapture::lastPeakLinear() const {
    return impl_ ? impl_->last_peak.load(std::memory_order_relaxed) : 0.0f;
}

} // namespace nova_riff
