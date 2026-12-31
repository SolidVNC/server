// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Reads the picture stream of a Wayland desktop session from PipeWire.
#include <pipewire/pipewire.h>
#include <spa/buffer/meta.h>
#include <spa/param/video/format-utils.h>

#include <algorithm>
#include <condition_variable>
#include <mutex>

#include "desktop_session.h"

namespace solidvnc::server {
namespace {

/** Reads the stream of one session. PipeWire supplies the pictures from its own thread. */
class StreamCapture : public ScreenCapture {
public:
    /**
     * Prepare the capture.
     * @param name     The name for the report.
     * @param session  The session.
     * @param pointer  Gets the shape of the pointer.
     */
    StreamCapture(std::string name, std::shared_ptr<DesktopSession> session, std::shared_ptr<PointerStore> pointer)
        : ScreenCapture(std::move(name)), session_(std::move(session)), pointer_(std::move(pointer)) {}
    ~StreamCapture() override { close(); }

    void open() override {
        close();
        session_->open();
        pw_init(nullptr, nullptr);
        loop_ = pw_thread_loop_new("solidvnc-capture", nullptr);
        context_ = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
        pw_thread_loop_start(loop_);
        pw_thread_loop_lock(loop_);
        const int descriptor = session_->pipewire();
        core_ = descriptor >= 0 ? pw_context_connect_fd(context_, descriptor, nullptr, 0)
                                : pw_context_connect(context_, nullptr, 0);
        const bool connected = core_ && connectStream();
        pw_thread_loop_unlock(loop_);
        if (!connected) throw std::runtime_error("PipeWire does not accept the connection.");
    }

    bool grab(Image& image, std::chrono::milliseconds timeout) override {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, timeout, [this] { return fresh_ || !error_.empty(); });
        if (!error_.empty()) throw std::runtime_error("PipeWire: " + error_);
        if (!fresh_) return false;
        std::swap(image, latest_);
        fresh_ = false;
        return true;
    }

    bool reportsChanges() const override { return true; }
    std::string detail() const override { return session_->permission(); }

private:
    /** Ask for the stream in a 32-bit format, in memory that the processor can read. */
    bool connectStream() {
        static const pw_stream_events events = [] {
            pw_stream_events result{};
            result.version = PW_VERSION_STREAM_EVENTS;
            result.state_changed = [](void* self, pw_stream_state, pw_stream_state state, const char* error) {
                if (state == PW_STREAM_STATE_ERROR) static_cast<StreamCapture*>(self)->setError(error);
            };
            result.param_changed = [](void* self, std::uint32_t id, const spa_pod* param) {
                if (param && id == SPA_PARAM_Format) static_cast<StreamCapture*>(self)->setFormat(param);
            };
            result.process = [](void* self) { static_cast<StreamCapture*>(self)->receive(); };
            return result;
        }();
        stream_ = pw_stream_new(core_, "SolidVNC", pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY,
                                                                      "Capture", PW_KEY_MEDIA_ROLE, "Screen", nullptr));
        pw_stream_add_listener(stream_, &listener_, &events, this);

        std::uint8_t buffer[1024];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof buffer);
        const spa_rectangle usual{1920, 1080}, smallest{1, 1}, largest{16384, 16384};
        const spa_fraction rate{60, 1}, slowest{0, 1}, fastest{240, 1};
        const spa_pod* parameters[] = {static_cast<const spa_pod*>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(5, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx,
                SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_RGBA),
            SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&usual, &smallest, &largest),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&rate, &slowest, &fastest)))};
        const auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS);
        return pw_stream_connect(stream_, PW_DIRECTION_INPUT, session_->node(), flags, parameters, 1) >= 0;
    }

    /**
     * Keep the format that PipeWire selected.
     * @param param  The format.
     */
    void setFormat(const spa_pod* param) {
        spa_format_video_raw_parse(param, &format_);
        std::uint8_t buffer[256];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof buffer);
        const auto pointerSize = [](int side) {
            return static_cast<int>(sizeof(spa_meta_cursor) + sizeof(spa_meta_bitmap)) + side * side * 4;
        };
        const spa_pod* parameters[] = {
            static_cast<const spa_pod*>(spa_pod_builder_add_object(
                &builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_dataType,
                SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr)))),
            static_cast<const spa_pod*>(spa_pod_builder_add_object(
                &builder, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Cursor),
                SPA_PARAM_META_size,
                SPA_POD_CHOICE_RANGE_Int(pointerSize(64), pointerSize(1), pointerSize(PointerWatch::kMaxSide))))};
        pw_stream_update_params(stream_, parameters, 2);
    }

    /** Copy the newest picture, and the newest shape of the pointer. */
    void receive() {
        pw_buffer* newest = nullptr;
        while (pw_buffer* buffer = pw_stream_dequeue_buffer(stream_)) {
            readPointer(*buffer->buffer);
            // A buffer without data has only a new pointer position.
            const spa_data& data = buffer->buffer->datas[0];
            const bool hasPicture = data.data && data.chunk->size > 0;
            if (hasPicture) std::swap(newest, buffer);
            if (buffer) pw_stream_queue_buffer(stream_, buffer);
        }
        if (!newest) return;
        const spa_data& data = newest->buffer->datas[0];
        {
            const std::lock_guard lock(mutex_);
            const bool redFirst = format_.format == SPA_VIDEO_FORMAT_RGBx || format_.format == SPA_VIDEO_FORMAT_RGBA;
            latest_.copyFrom(static_cast<const char*>(data.data) + data.chunk->offset, data.chunk->stride,
                             static_cast<int>(format_.size.width), static_cast<int>(format_.size.height), redFirst);
            fresh_ = true;
            changed_.notify_one();
        }
        pw_stream_queue_buffer(stream_, newest);
    }

    /**
     * Keep the shape of the pointer, if the buffer has a new one.
     * @param buffer  The buffer.
     */
    void readPointer(const spa_buffer& buffer) {
        const spa_meta* meta = spa_buffer_find_meta(&buffer, SPA_META_Cursor);
        if (!meta || meta->size < sizeof(spa_meta_cursor)) return;
        const auto* bytes = static_cast<const std::uint8_t*>(meta->data);
        const auto& cursor = *static_cast<const spa_meta_cursor*>(meta->data);
        const std::size_t start = cursor.bitmap_offset;
        if (cursor.id == 0 || start < sizeof cursor || start + sizeof(spa_meta_bitmap) > meta->size) return;
        const auto& bitmap = *reinterpret_cast<const spa_meta_bitmap*>(bytes + start);
        PointerShape shape{static_cast<int>(bitmap.size.width), static_cast<int>(bitmap.size.height),
                           {cursor.hotspot.x, cursor.hotspot.y}, {}};
        if (shape.width < 0 || shape.height < 0 || shape.width > PointerWatch::kMaxSide || shape.height > PointerWatch::kMaxSide) return;
        const std::size_t rowBytes = std::size_t{bitmap.size.width} * 4;
        const auto stride = static_cast<std::size_t>(std::max(bitmap.stride, 0));
        const bool redFirst = bitmap.format == SPA_VIDEO_FORMAT_RGBA;
        const bool readable = (redFirst || bitmap.format == SPA_VIDEO_FORMAT_BGRA) && stride >= rowBytes &&
                              start + bitmap.offset + stride * bitmap.size.height <= meta->size;
        if (bitmap.offset == 0 || shape.width == 0 || shape.height == 0) {
            shape = PointerShape{};  // The pointer is not visible.
        } else if (!readable) {
            return;
        }
        for (int y = 0; y < shape.height; ++y) {
            const std::uint8_t* row = bytes + start + bitmap.offset + stride * static_cast<std::size_t>(y);
            for (int x = 0; x < shape.width; ++x) {
                const std::uint8_t* p = row + x * 4;
                const std::uint32_t red = p[redFirst ? 0 : 2], blue = p[redFirst ? 2 : 0];
                shape.pixels.push_back(solidPixel(std::uint32_t{p[3]} << 24 | red << 16 | std::uint32_t{p[1]} << 8 | blue));
            }
        }
        pointer_->set(std::move(shape));
    }

    /**
     * Keep an error for the next grab().
     * @param error  The text from PipeWire.
     */
    void setError(const char* error) {
        const std::lock_guard lock(mutex_);
        error_ = error ? error : "error";
        changed_.notify_one();
    }

    /** Stop the thread, and release the stream. */
    void close() {
        if (!loop_) return;
        pw_thread_loop_stop(loop_);
        if (stream_) pw_stream_destroy(stream_);
        if (core_) pw_core_disconnect(core_);
        pw_context_destroy(context_);
        pw_thread_loop_destroy(loop_);
        loop_ = nullptr;
        stream_ = nullptr;
        core_ = nullptr;
        fresh_ = false;
        error_.clear();
    }

    std::shared_ptr<DesktopSession> session_;
    std::shared_ptr<PointerStore> pointer_;
    pw_thread_loop* loop_ = nullptr;
    pw_context* context_ = nullptr;
    pw_core* core_ = nullptr;
    pw_stream* stream_ = nullptr;
    spa_hook listener_{};
    spa_video_info_raw format_{};

    std::mutex mutex_;
    std::condition_variable changed_;
    Image latest_;
    bool fresh_ = false;
    std::string error_;
};

}  // namespace

std::unique_ptr<ScreenCapture> makeStreamCapture(std::string name, std::shared_ptr<DesktopSession> session,
                                                 std::shared_ptr<PointerStore> pointer) {
    return std::make_unique<StreamCapture>(std::move(name), std::move(session), std::move(pointer));
}

}  // namespace solidvnc::server
