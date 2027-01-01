// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Reads the picture stream of a Wayland desktop session from PipeWire.
#include <pipewire/pipewire.h>
#include <spa/buffer/meta.h>
#include <spa/param/video/format-utils.h>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "desktop_session.h"
#include "solidvnc/server/joined_capture.h"

namespace solidvnc::server {
namespace {

/** A connection to PipeWire, with its thread. */
class PipeWireLoop {
public:
    /** @param descriptor  The connection from the desktop, or -1 to use the usual connection of the user. */
    explicit PipeWireLoop(int descriptor) {
        pw_init(nullptr, nullptr);
        loop_ = pw_thread_loop_new("solidvnc-capture", nullptr);
        context_ = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
        pw_thread_loop_start(loop_);
        const Lock lock(*this);
        core_ = descriptor >= 0 ? pw_context_connect_fd(context_, descriptor, nullptr, 0)
                                : pw_context_connect(context_, nullptr, 0);
    }
    ~PipeWireLoop() {
        pw_thread_loop_stop(loop_);
        if (core_) pw_core_disconnect(core_);
        pw_context_destroy(context_);
        pw_thread_loop_destroy(loop_);
    }
    PipeWireLoop(const PipeWireLoop&) = delete;
    PipeWireLoop& operator=(const PipeWireLoop&) = delete;

    /** Get the connection, or null if PipeWire does not accept it. */
    pw_core* core() const { return core_; }

    /** Stops the events of the loop for the life of this object. */
    class Lock {
    public:
        /** @param loop  The loop. */
        explicit Lock(const PipeWireLoop& loop) : loop_(loop.loop_) { pw_thread_loop_lock(loop_); }
        ~Lock() { pw_thread_loop_unlock(loop_); }
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;

    private:
        pw_thread_loop* loop_;
    };

private:
    pw_thread_loop* loop_ = nullptr;
    pw_context* context_ = nullptr;
    pw_core* core_ = nullptr;
};

/** Reads the stream of one monitor. PipeWire supplies the pictures from its own thread. */
class StreamSource : public MonitorSource {
public:
    /**
     * Connect to the stream.
     * @param loop     The connection to PipeWire.
     * @param node     The number of the stream.
     * @param pointer  Gets the shape of the pointer.
     */
    StreamSource(std::shared_ptr<PipeWireLoop> loop, std::uint32_t node, std::shared_ptr<PointerStore> pointer)
        : loop_(std::move(loop)), pointer_(std::move(pointer)) {
        const PipeWireLoop::Lock lock(*loop_);
        if (!loop_->core() || !connectStream(node)) throw std::runtime_error("PipeWire does not accept the connection.");
    }

    ~StreamSource() override {
        const PipeWireLoop::Lock lock(*loop_);
        closing_ = true;
        if (stream_) pw_stream_destroy(stream_);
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

    /** Get the size of the picture, or 0 before PipeWire tells it. */
    Point size() const {
        const std::lock_guard lock(mutex_);
        return size_;
    }

private:
    /**
     * Ask for the stream in a 32-bit format, in memory that the processor can read.
     * @param node  The number of the stream.
     */
    bool connectStream(std::uint32_t node) {
        static const pw_stream_events events = [] {
            pw_stream_events result{};
            result.version = PW_VERSION_STREAM_EVENTS;
            result.state_changed = [](void* self, pw_stream_state, pw_stream_state state, const char* error) {
                // The stream ends when the user removes the monitor or stops the permission.
                if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
                    static_cast<StreamSource*>(self)->setError(error);
                }
            };
            result.param_changed = [](void* self, std::uint32_t id, const spa_pod* param) {
                if (param && id == SPA_PARAM_Format) static_cast<StreamSource*>(self)->setFormat(param);
            };
            result.process = [](void* self) { static_cast<StreamSource*>(self)->receive(); };
            return result;
        }();
        stream_ = pw_stream_new(loop_->core(), "SolidVNC", pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY,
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
        const auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                         PW_STREAM_FLAG_DONT_RECONNECT);
        return pw_stream_connect(stream_, PW_DIRECTION_INPUT, node, flags, parameters, 1) >= 0;
    }

    /**
     * Keep the format that PipeWire selected.
     * @param param  The format.
     */
    void setFormat(const spa_pod* param) {
        spa_format_video_raw_parse(param, &format_);
        {
            const std::lock_guard lock(mutex_);
            size_ = {static_cast<int>(format_.size.width), static_cast<int>(format_.size.height)};
        }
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
            // A buffer without data has only a new pointer position. KDE marks it as "corrupted".
            const spa_data& data = buffer->buffer->datas[0];
            const bool hasPicture = data.data && data.chunk->size > 0 && !(data.chunk->flags & SPA_CHUNK_FLAG_CORRUPTED);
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
        if (closing_) return;
        const std::lock_guard lock(mutex_);
        error_ = error ? error : "The stream ended.";
        changed_.notify_one();
    }

    std::shared_ptr<PipeWireLoop> loop_;
    std::shared_ptr<PointerStore> pointer_;
    pw_stream* stream_ = nullptr;
    spa_hook listener_{};
    spa_video_info_raw format_{};
    bool closing_ = false;

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    Image latest_;
    Point size_;
    bool fresh_ = false;
    std::string error_;
};

/** Reads all streams of a session. */
class StreamCapture : public JoinedCapture {
public:
    /**
     * Prepare the capture.
     * @param name     The name for the report.
     * @param session  The session.
     * @param pointer  Gets the shape of the pointer.
     */
    StreamCapture(std::string name, std::shared_ptr<DesktopSession> session, std::shared_ptr<PointerStore> pointer)
        : JoinedCapture(std::move(name)), session_(std::move(session)), pointer_(std::move(pointer)) {}

    ~StreamCapture() override {
        clear();
        session_->rest();
    }

    void open() override {
        hasPicture_ = false;
        openTime_ = Clock::now();
        clear();
        sources_.clear();
        sizes_.clear();
        session_->open();
        try {
            const auto loop = std::make_shared<PipeWireLoop>(session_->pipewire());
            for (const DesktopStream& stream : session_->streams()) {
                auto source = std::make_unique<StreamSource>(loop, stream.node, pointer_);
                sources_.push_back(source.get());
                add(std::move(source), stream.area);
            }
            // With the sizes, the first picture has the correct positions.
            for (int i = 0; i < 100 && !arrange(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } catch (const std::exception&) {
            session_->close();
            throw;
        }
    }

    bool grab(Image& image, std::chrono::milliseconds timeout) override {
        arrange();
        try {
            const bool changed = JoinedCapture::grab(image, timeout);
            hasPicture_ = hasPicture_ || changed;
            if (!hasPicture_ && Clock::now() > openTime_ + silence_ && session_->opensWithoutQuestion()) startAgain();
            return changed;
        } catch (const std::exception&) {
            // The next open() asks the desktop for the monitors that it has then.
            session_->close();
            throw;
        }
    }

    bool reportsChanges() const override { return true; }
    std::string detail() const override { return session_->permission(); }

private:
    using Clock = std::chrono::steady_clock;

    /**
     * Get new streams, because PipeWire sometimes does not deliver the pictures of an old one. Wait longer before the
     * next time, because a desktop can also have no picture.
     */
    void startAgain() {
        session_->close();
        open();
        silence_ *= 2;
    }

    /**
     * Calculate the positions again, if a size changed.
     * @return True if all sizes are known.
     */
    bool arrange() {
        std::vector<Point> sizes;
        for (const StreamSource* source : sources_) sizes.push_back(source->size());
        if (sizes != sizes_) {
            sizes_ = sizes;
            place(session_->arrange(sizes_));
        }
        return std::ranges::none_of(sizes_, [](Point size) { return size.x == 0; });
    }

    std::shared_ptr<DesktopSession> session_;
    std::shared_ptr<PointerStore> pointer_;
    std::vector<const StreamSource*> sources_;  ///< The base class owns them.
    std::vector<Point> sizes_;
    bool hasPicture_ = false;  ///< There was a picture since open().
    Clock::time_point openTime_;
    Clock::duration silence_ = std::chrono::seconds(1);  ///< The time without a first picture, before new streams.
};

}  // namespace

std::unique_ptr<ScreenCapture> makeStreamCapture(std::string name, std::shared_ptr<DesktopSession> session,
                                                 std::shared_ptr<PointerStore> pointer) {
    return std::make_unique<StreamCapture>(std::move(name), std::move(session), std::move(pointer));
}

}  // namespace solidvnc::server
