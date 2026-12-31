// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Screen sharing on a Wayland desktop.
#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#include "desktop_session.h"
#include "keyboard_input.h"
#include "linux.h"
#include "solidvnc/server/joined_capture.h"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

/** Get the time for an input event, in milliseconds. */
std::uint32_t eventTime() {
    return static_cast<std::uint32_t>(
        std::chrono::duration_cast<milliseconds>(Clock::now().time_since_epoch()).count());
}

/** A connection to the compositor, with the names of its functions. */
class Connection {
public:
    Connection() : display(wl_display_connect(nullptr)) {
        if (!display) throw NotPermitted("The compositor does not accept the connection.");
        static const wl_registry_listener listener = {
            [](void* self, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t version) {
                static_cast<Connection*>(self)->globals_.push_back({name, interface, version});
            },
            [](void* self, wl_registry*, std::uint32_t name) {
                std::erase_if(static_cast<Connection*>(self)->globals_, [name](const Global& global) { return global.name == name; });
            }};
        registry_ = wl_display_get_registry(display);
        wl_registry_add_listener(registry_, &listener, this);
        wl_display_roundtrip(display);
    }
    ~Connection() { wl_display_disconnect(display); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    /**
     * Get a function of the compositor.
     * @param interface  The description of the function.
     * @param version    The newest version that this program knows.
     */
    template <typename Type>
    Type* get(const wl_interface& interface, std::uint32_t version) {
        const std::vector<std::uint32_t> names = find(interface);
        if (names.empty()) throw NotAvailable(std::string("The compositor does not have ") + interface.name + ".");
        return bind<Type>(names.front(), interface, version);
    }

    /**
     * Find all functions of one type.
     * @param interface  The description of the function.
     * @return Their numbers.
     */
    std::vector<std::uint32_t> find(const wl_interface& interface) const {
        std::vector<std::uint32_t> names;
        for (const Global& global : globals_) {
            if (global.interface == interface.name) names.push_back(global.name);
        }
        return names;
    }

    /**
     * Get one function of find().
     * @param name       Its number.
     * @param interface  The description of the function.
     * @param version    The newest version that this program knows.
     */
    template <typename Type>
    Type* bind(std::uint32_t name, const wl_interface& interface, std::uint32_t version) {
        const auto found = std::ranges::find(globals_, name, &Global::name);
        return static_cast<Type*>(wl_registry_bind(registry_, name, &interface, std::min(version, found->version)));
    }

    /**
     * Process the events.
     * @param time  The maximum time to wait for the first event.
     */
    void dispatch(milliseconds time) {
        while (wl_display_prepare_read(display) != 0) wl_display_dispatch_pending(display);
        wl_display_flush(display);
        pollfd descriptor{wl_display_get_fd(display), POLLIN, 0};
        if (poll(&descriptor, 1, static_cast<int>(std::max<long long>(time.count(), 0))) > 0) {
            wl_display_read_events(display);
        } else {
            wl_display_cancel_read(display);
        }
        wl_display_dispatch_pending(display);
        if (wl_display_get_error(display)) throw std::runtime_error("The compositor closed the connection.");
    }

    wl_display* const display;

private:
    struct Global {
        std::uint32_t name;
        std::string interface;
        std::uint32_t version;
    };
    wl_registry* registry_ = nullptr;
    std::vector<Global> globals_;
};

/** Memory that this program shares with the compositor. */
class SharedMemory {
public:
    /** @param bytes  The size. */
    explicit SharedMemory(std::size_t bytes) : size(bytes), descriptor(memfd_create("solidvnc", MFD_CLOEXEC)) {
        if (descriptor < 0 || ftruncate(descriptor, static_cast<off_t>(bytes)) != 0) {
            throw std::runtime_error("There is no shared memory.");
        }
        data = static_cast<char*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0));
        if (data == MAP_FAILED) throw std::runtime_error("There is no shared memory.");
    }
    ~SharedMemory() {
        munmap(data, size);
        close(descriptor);
    }
    SharedMemory(const SharedMemory&) = delete;
    SharedMemory& operator=(const SharedMemory&) = delete;

    /**
     * Make a picture buffer that starts at the start of the memory.
     * @param shm     The shared memory function of the compositor.
     * @param width   The width in pixels.
     * @param height  The height in pixels.
     * @param stride  The distance between two rows, in bytes.
     * @param format  The pixel format.
     */
    wl_buffer* buffer(wl_shm* shm, int width, int height, int stride, std::uint32_t format) const {
        wl_shm_pool* pool = wl_shm_create_pool(shm, descriptor, static_cast<std::int32_t>(size));
        wl_buffer* result = wl_shm_pool_create_buffer(pool, 0, width, height, stride, format);
        wl_shm_pool_destroy(pool);
        return result;
    }

    const std::size_t size;
    const int descriptor;
    char* data;
};

/** One monitor of the compositor. */
class Output {
public:
    /**
     * Ask for the data of the monitor.
     * @param wayland  The connection.
     * @param number   The number of the monitor in the connection.
     * @param details  The function that tells the position, which is not in the base protocol.
     */
    Output(Connection& wayland, std::uint32_t number, zxdg_output_manager_v1* details)
        : name(number), output(wayland.bind<wl_output>(number, wl_output_interface, 1)),
          details_(zxdg_output_manager_v1_get_xdg_output(details, output)) {
        static const wl_output_listener basic = [] {
            wl_output_listener result{};
            result.geometry = [](void* self, wl_output*, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                                 std::int32_t, const char*, const char*, std::int32_t turned) {
                static_cast<Output*>(self)->transform = turned;
            };
            result.mode = [](void* self, wl_output*, std::uint32_t flags, std::int32_t width, std::int32_t height,
                             std::int32_t) {
                if (flags & WL_OUTPUT_MODE_CURRENT) static_cast<Output*>(self)->mode_ = {width, height};
            };
            return result;
        }();
        wl_output_add_listener(output, &basic, this);
        static const zxdg_output_v1_listener position = [] {
            zxdg_output_v1_listener result{};
            result.logical_position = [](void* self, zxdg_output_v1*, std::int32_t x, std::int32_t y) {
                static_cast<Output*>(self)->desktop_.x = x;
                static_cast<Output*>(self)->desktop_.y = y;
            };
            result.logical_size = [](void* self, zxdg_output_v1*, std::int32_t width, std::int32_t height) {
                static_cast<Output*>(self)->desktop_.width = width;
                static_cast<Output*>(self)->desktop_.height = height;
            };
            result.done = [](void*, zxdg_output_v1*) {};
            result.name = [](void*, zxdg_output_v1*, const char*) {};
            result.description = [](void*, zxdg_output_v1*, const char*) {};
            return result;
        }();
        zxdg_output_v1_add_listener(details_, &position, this);
    }
    ~Output() {
        zxdg_output_v1_destroy(details_);
        wl_output_destroy(output);
    }
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    /** Get the position on the desktop, and the size after the rotation. */
    MonitorPlace place() const {
        const bool onItsSide = transform & 1;
        return {desktop_, onItsSide ? mode_.y : mode_.x, onItsSide ? mode_.x : mode_.y};
    }

    const std::uint32_t name;
    wl_output* const output;
    int transform = 0;  ///< A value of wl_output_transform: a rotation, and 4 for a mirror.

private:
    zxdg_output_v1* details_;
    Point mode_;
    Rect desktop_;
};

/** All monitors of the compositor. */
class Outputs {
public:
    /** @param wayland  The connection, which must stay open for the life of this object. */
    explicit Outputs(Connection& wayland)
        : wayland_(wayland),
          details_(wayland.get<zxdg_output_manager_v1>(zxdg_output_manager_v1_interface, 2)) {
        update();
        if (list_.empty()) throw NotAvailable("There is no monitor.");
    }

    /**
     * Look for changes that the compositor told.
     * @return True if a monitor changed after the last call.
     */
    bool update() {
        const std::vector<std::uint32_t> names = wayland_.find(wl_output_interface);
        std::erase_if(list_, [&names](const auto& output) { return std::ranges::count(names, output->name) == 0; });
        bool added = false;
        for (const std::uint32_t name : names) {
            if (std::ranges::any_of(list_, [name](const auto& output) { return output->name == name; })) continue;
            list_.push_back(std::make_unique<Output>(wayland_, name, details_));
            added = true;
        }
        if (added) wl_display_roundtrip(wayland_.display);
        std::vector<MonitorPlace> places;
        for (const auto& output : list_) places.push_back(output->place());
        if (places == places_) return false;
        places_ = places;
        layout_ = MonitorLayout(std::move(places));
        return true;
    }

    const std::vector<std::unique_ptr<Output>>& list() const { return list_; }
    const MonitorLayout& layout() const { return layout_; }

private:
    Connection& wayland_;
    zxdg_output_manager_v1* details_;
    std::vector<std::unique_ptr<Output>> list_;
    std::vector<MonitorPlace> places_;
    MonitorLayout layout_;
};

/** Reads one monitor with the screencopy protocol of wlroots. */
class ScreencopySource : public MonitorSource {
public:
    /**
     * Ask for the first picture.
     * @param wayland  The connection.
     * @param manager  The function that copies the screen.
     * @param shm      The shared memory function of the compositor.
     * @param output   The monitor.
     */
    ScreencopySource(Connection& wayland, zwlr_screencopy_manager_v1* manager, wl_shm* shm, const Output& output)
        : wayland_(wayland), manager_(manager), shm_(shm), output_(output) {
        request();
    }
    ~ScreencopySource() override {
        if (frame_) zwlr_screencopy_frame_v1_destroy(frame_);
        if (buffer_) wl_buffer_destroy(buffer_);
    }

    bool grab(Image& image, milliseconds timeout) override {
        for (const auto end = Clock::now() + timeout; state_ == State::Waiting;) {
            const auto left = std::chrono::duration_cast<milliseconds>(end - Clock::now());
            if (left.count() < 0) return false;
            wayland_.dispatch(left);
            if (state_ == State::Waiting && Clock::now() >= end) return false;
        }
        if (state_ == State::Failed) throw std::runtime_error("The compositor could not copy the screen.");
        const bool redFirst = format_ == WL_SHM_FORMAT_XBGR8888 || format_ == WL_SHM_FORMAT_ABGR8888;
        if (output_.transform == WL_OUTPUT_TRANSFORM_NORMAL && !upsideDown_) {
            image.copyFrom(memory_->data, stride_, width_, height_, redFirst);
        } else {
            raw_.copyFrom(memory_->data, stride_, width_, height_, redFirst);
            turn(image);
        }
        request();
        return true;
    }

private:
    enum class State { Waiting, Ready, Failed };

    /** Ask for the next picture. The first one comes immediately, the others after a change. */
    void request() {
        static const zwlr_screencopy_frame_v1_listener listener = [] {
            zwlr_screencopy_frame_v1_listener result{};
            result.buffer = [](void* self, zwlr_screencopy_frame_v1*, std::uint32_t format, std::uint32_t width,
                               std::uint32_t height, std::uint32_t stride) {
                static_cast<ScreencopySource*>(self)->copy(format, static_cast<int>(width), static_cast<int>(height),
                                                           static_cast<int>(stride));
            };
            result.flags = [](void* self, zwlr_screencopy_frame_v1*, std::uint32_t flags) {
                static_cast<ScreencopySource*>(self)->upsideDown_ = flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
            };
            result.ready = [](void* self, zwlr_screencopy_frame_v1*, std::uint32_t, std::uint32_t, std::uint32_t) {
                static_cast<ScreencopySource*>(self)->finish(State::Ready);
            };
            result.failed = [](void* self, zwlr_screencopy_frame_v1*) {
                static_cast<ScreencopySource*>(self)->finish(State::Failed);
            };
            result.damage = [](void*, zwlr_screencopy_frame_v1*, std::uint32_t, std::uint32_t, std::uint32_t,
                               std::uint32_t) {};
            return result;
        }();
        state_ = State::Waiting;
        frame_ = zwlr_screencopy_manager_v1_capture_output(manager_, 0, output_.output);
        zwlr_screencopy_frame_v1_add_listener(frame_, &listener, this);
        wl_display_flush(wayland_.display);
    }

    /**
     * Give the compositor the memory for a picture.
     * @param format  The pixel format.
     * @param width   The width in pixels.
     * @param height  The height in pixels.
     * @param stride  The distance between two rows, in bytes.
     */
    void copy(std::uint32_t format, int width, int height, int stride) {
        const bool first = !buffer_;
        if (!memory_ || format != format_ || width != width_ || height != height_ || stride != stride_) {
            if (buffer_) wl_buffer_destroy(buffer_);
            memory_ = std::make_unique<SharedMemory>(static_cast<std::size_t>(stride) * static_cast<std::size_t>(height));
            buffer_ = memory_->buffer(shm_, width, height, stride, format);
            format_ = format;
            width_ = width;
            height_ = height;
            stride_ = stride;
        }
        if (first) zwlr_screencopy_frame_v1_copy(frame_, buffer_);
        else zwlr_screencopy_frame_v1_copy_with_damage(frame_, buffer_);
    }

    /**
     * End a request.
     * @param state  The result.
     */
    void finish(State state) {
        state_ = state;
        zwlr_screencopy_frame_v1_destroy(std::exchange(frame_, nullptr));
    }

    /**
     * Change the picture from the direction of the hardware to the direction that the user sees.
     * @param image  Gets the picture.
     */
    void turn(Image& image) const {
        const bool onItsSide = output_.transform & 1;
        const int width = onItsSide ? height_ : width_, height = onItsSide ? width_ : height_;
        image.resize(width, height);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int across = output_.transform & 4 ? width - 1 - x : x;
                Point from;
                switch (output_.transform & 3) {
                    case 0: from = {across, y}; break;
                    case 1: from = {y, width - 1 - across}; break;
                    case 2: from = {width - 1 - across, height - 1 - y}; break;
                    default: from = {height - 1 - y, across}; break;
                }
                if (upsideDown_) from.y = height_ - 1 - from.y;
                image.row(y)[x] = raw_.row(from.y)[from.x];
            }
        }
    }

    Connection& wayland_;
    zwlr_screencopy_manager_v1* manager_;
    wl_shm* shm_;
    const Output& output_;
    zwlr_screencopy_frame_v1* frame_ = nullptr;
    std::unique_ptr<SharedMemory> memory_;
    wl_buffer* buffer_ = nullptr;
    std::uint32_t format_ = 0;
    int width_ = 0, height_ = 0, stride_ = 0;
    bool upsideDown_ = false;
    Image raw_;
    State state_ = State::Waiting;
};

/** Reads all monitors with the screencopy protocol of wlroots. */
class ScreencopyCapture : public JoinedCapture {
public:
    ScreencopyCapture() : JoinedCapture("wlr-screencopy") {}
    ~ScreencopyCapture() override { clear(); }

    void open() override {
        clear();
        outputs_.reset();
        wayland_ = std::make_unique<Connection>();
        manager_ = wayland_->get<zwlr_screencopy_manager_v1>(zwlr_screencopy_manager_v1_interface, 2);
        shm_ = wayland_->get<wl_shm>(wl_shm_interface, 1);
        outputs_ = std::make_unique<Outputs>(*wayland_);
        addMonitors();
    }

    bool grab(Image& image, milliseconds timeout) override {
        if (outputs_->update()) {
            clear();
            addMonitors();
        }
        return JoinedCapture::grab(image, timeout);
    }

    bool reportsChanges() const override { return true; }

private:
    /** Start to read each monitor. */
    void addMonitors() {
        for (std::size_t i = 0; i < outputs_->list().size(); ++i) {
            add(std::make_unique<ScreencopySource>(*wayland_, manager_, shm_, *outputs_->list()[i]),
                outputs_->layout().areas()[i]);
        }
    }

    std::unique_ptr<Connection> wayland_;
    std::unique_ptr<Outputs> outputs_;
    zwlr_screencopy_manager_v1* manager_ = nullptr;
    wl_shm* shm_ = nullptr;
};

/** Sends input with the virtual keyboard and virtual pointer protocols. */
class VirtualInput : public KeyboardInput {
public:
    VirtualInput() : KeyboardInput("wlr-virtual-input") {}

    void open() override {
        outputs_.reset();
        wayland_ = std::make_unique<Connection>();
        auto pointers = wayland_->get<zwlr_virtual_pointer_manager_v1>(zwlr_virtual_pointer_manager_v1_interface, 1);
        auto keyboards = wayland_->get<zwp_virtual_keyboard_manager_v1>(zwp_virtual_keyboard_manager_v1_interface, 1);
        auto seat = wayland_->get<wl_seat>(wl_seat_interface, 1);
        outputs_ = std::make_unique<Outputs>(*wayland_);
        pointer_ = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(pointers, seat);
        keyboard_ = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(keyboards, seat);
        sendKeymap();
        wl_display_roundtrip(wayland_->display);
    }

    void move(Point position) override {
        wayland_->dispatch(milliseconds(0));
        outputs_->update();
        const std::vector<MonitorPlace>& monitors = outputs_->layout().monitors();
        if (monitors.empty()) return;
        std::vector<Rect> areas;
        for (const MonitorPlace& monitor : monitors) areas.push_back(monitor.desktop);
        const Rect all = joinAreas(areas);
        // The numbers of the protocol are integers, but a monitor with a scale has positions between them.
        constexpr double kParts = 256;
        const MonitorLayout::Spot spot = outputs_->layout().find(position);
        const Rect& area = areas[spot.monitor];
        zwlr_virtual_pointer_v1_motion_absolute(
            pointer_, eventTime(), static_cast<std::uint32_t>((area.x + spot.x) * kParts),
            static_cast<std::uint32_t>((area.y + spot.y) * kParts), static_cast<std::uint32_t>(all.width * kParts),
            static_cast<std::uint32_t>(all.height * kParts));
        finishFrame();
    }

    void button(Button button, bool down) override {
        if (button >= kWheelUp) {
            if (!down) return;
            const int steps = button == kWheelUp ? -1 : 1;
            zwlr_virtual_pointer_v1_axis_source(pointer_, WL_POINTER_AXIS_SOURCE_WHEEL);
            zwlr_virtual_pointer_v1_axis_discrete(pointer_, eventTime(), WL_POINTER_AXIS_VERTICAL_SCROLL,
                                                  wl_fixed_from_int(15 * steps), steps);
        } else {
            const std::uint32_t code = button == kLeft ? BTN_LEFT : button == kMiddle ? BTN_MIDDLE : BTN_RIGHT;
            zwlr_virtual_pointer_v1_button(pointer_, eventTime(), code, down);
        }
        finishFrame();
    }

protected:
    Stroke find(std::uint32_t keysym) override {
        if (const Stroke stroke = findKey(keysym); stroke.code) return stroke;
        throw std::runtime_error("The keyboard layout does not have this key.");
    }

    void sendKey(std::uint32_t code, bool down) override {
        // The numbers of the X11 key codes are 8 more than those of Linux.
        zwp_virtual_keyboard_v1_key(keyboard_, eventTime(), code - 8, down);
        xkb_state_update_key(keys_.get(), code, down ? XKB_KEY_DOWN : XKB_KEY_UP);
        zwp_virtual_keyboard_v1_modifiers(keyboard_, xkb_state_serialize_mods(keys_.get(), XKB_STATE_MODS_DEPRESSED), 0,
                                          xkb_state_serialize_mods(keys_.get(), XKB_STATE_MODS_LOCKED), 0);
    }

    void finishStroke() override { wl_display_roundtrip(wayland_->display); }

private:
    /**
     * Find a key of the layout, and tell if Shift must change.
     * @param keysym  The X11 key symbol.
     * @return The stroke. The code is 0 if the layout does not have the key.
     */
    Stroke findKey(std::uint32_t keysym) {
        const auto shift = held({symbol::kShiftLeft, symbol::kShiftRight});
        for (xkb_keycode_t code = xkb_keymap_min_keycode(keymap_.get()); code <= xkb_keymap_max_keycode(keymap_.get()); ++code) {
            for (xkb_level_index_t level = 0; level < 2; ++level) {
                const xkb_keysym_t* symbols = nullptr;
                if (xkb_keymap_key_get_syms_by_level(keymap_.get(), code, 0, level, &symbols) != 1 ||
                    symbols[0] != keysym) continue;
                // For keys without a character, the client controls Shift.
                if (findSpecialKey(keysym) || (level == 1) == !shift.empty()) return {code, {}, false};
                if (level == 0) return {code, shift, true};
                return {code, {findKey(symbol::kShiftLeft).code}, false};
            }
        }
        return {};
    }

    /** Tell the compositor that the pointer event is complete. */
    void finishFrame() {
        zwlr_virtual_pointer_v1_frame(pointer_);
        wl_display_roundtrip(wayland_->display);
    }

    /** Give the compositor the usual keyboard layout. */
    void sendKeymap() {
        const std::unique_ptr<xkb_context, decltype(&xkb_context_unref)> context(xkb_context_new(XKB_CONTEXT_NO_FLAGS),
                                                                                xkb_context_unref);
        keymap_.reset(xkb_keymap_new_from_names(context.get(), nullptr, XKB_KEYMAP_COMPILE_NO_FLAGS));
        keys_.reset(xkb_state_new(keymap_.get()));
        const std::unique_ptr<char, decltype(&std::free)> text(
            xkb_keymap_get_as_string(keymap_.get(), XKB_KEYMAP_FORMAT_TEXT_V1), std::free);
        const std::size_t size = std::strlen(text.get()) + 1;
        const SharedMemory memory(size);
        std::memcpy(memory.data, text.get(), size);
        zwp_virtual_keyboard_v1_keymap(keyboard_, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, memory.descriptor,
                                       static_cast<std::uint32_t>(size));
        wl_display_roundtrip(wayland_->display);
    }

    std::unique_ptr<Connection> wayland_;
    std::unique_ptr<Outputs> outputs_;
    zwlr_virtual_pointer_v1* pointer_ = nullptr;
    zwp_virtual_keyboard_v1* keyboard_ = nullptr;
    std::unique_ptr<xkb_keymap, decltype(&xkb_keymap_unref)> keymap_{nullptr, xkb_keymap_unref};
    std::unique_ptr<xkb_state, decltype(&xkb_state_unref)> keys_{nullptr, xkb_state_unref};
};

/** A window that uses the full screen, because a Wayland program cannot find its position. */
class WaylandWindow : public TestWindow {
public:
    WaylandWindow() {
        compositor_ = wayland_.get<wl_compositor>(wl_compositor_interface, 4);
        shm_ = wayland_.get<wl_shm>(wl_shm_interface, 1);
        shell_ = wayland_.get<xdg_wm_base>(xdg_wm_base_interface, 1);
        static const xdg_wm_base_listener ping = {
            [](void*, xdg_wm_base* shell, std::uint32_t serial) { xdg_wm_base_pong(shell, serial); }};
        xdg_wm_base_add_listener(shell_, &ping, this);
        listenToInput(wayland_.get<wl_seat>(wl_seat_interface, 5));

        surface_ = wl_compositor_create_surface(compositor_);
        xdg_surface* role = xdg_wm_base_get_xdg_surface(shell_, surface_);
        static const xdg_surface_listener configure = {[](void* self, xdg_surface* surface, std::uint32_t serial) {
            xdg_surface_ack_configure(surface, serial);
            auto window = static_cast<WaylandWindow*>(self);
            window->ready_ = true;
            window->paint();
        }};
        xdg_surface_add_listener(role, &configure, this);
        xdg_toplevel* window = xdg_surface_get_toplevel(role);
        static const xdg_toplevel_listener size = [] {
            xdg_toplevel_listener result{};
            result.configure = [](void* self, xdg_toplevel*, std::int32_t width, std::int32_t height, wl_array*) {
                if (width > 0 && height > 0) static_cast<WaylandWindow*>(self)->area_ = {0, 0, width, height};
            };
            result.close = [](void*, xdg_toplevel*) {};
            return result;
        }();
        xdg_toplevel_add_listener(window, &size, this);
        xdg_toplevel_set_title(window, "sharetrial");
        xdg_toplevel_set_fullscreen(window, nullptr);
        wl_surface_commit(surface_);
        pump(milliseconds(1000));
    }

    void draw(const std::uint32_t (&colors)[4]) override {
        std::copy(colors, colors + 4, colors_);
        if (ready_) paint();
    }

    void pump(milliseconds time) override {
        const auto end = Clock::now() + time;
        do {
            wayland_.dispatch(std::chrono::duration_cast<milliseconds>(end - Clock::now()));
        } while (Clock::now() < end);
    }

    Rect area() const override { return area_; }

private:
    /** Draw the four areas in a new buffer. */
    void paint() {
        const int stride = area_.width * 4;
        const SharedMemory memory(static_cast<std::size_t>(stride) * static_cast<std::size_t>(area_.height));
        for (int y = 0; y < area_.height; ++y) {
            auto row = reinterpret_cast<std::uint32_t*>(memory.data + static_cast<std::ptrdiff_t>(y) * stride);
            const std::uint32_t* colors = colors_ + (y * 2 / area_.height) * 2;
            std::fill_n(row, area_.width / 2, colors[0]);
            std::fill(row + area_.width / 2, row + area_.width, colors[1]);
        }
        wl_buffer* buffer = memory.buffer(shm_, area_.width, area_.height, stride, WL_SHM_FORMAT_XRGB8888);
        static const wl_buffer_listener release = {[](void*, wl_buffer* old) { wl_buffer_destroy(old); }};
        wl_buffer_add_listener(buffer, &release, nullptr);
        wl_surface_attach(surface_, buffer, 0, 0);
        wl_surface_damage_buffer(surface_, 0, 0, area_.width, area_.height);
        wl_surface_commit(surface_);
        wl_display_flush(wayland_.display);
    }

    /**
     * Record the input of the user.
     * @param seat  The input devices of the user.
     */
    void listenToInput(wl_seat* seat) {
        // The compositor can add a pointer or a keyboard later.
        static const wl_seat_listener listener = {
            [](void* self, wl_seat* changed, std::uint32_t devices) {
                static_cast<WaylandWindow*>(self)->updateDevices(changed, devices);
            },
            [](void*, wl_seat*, const char*) {}};
        wl_seat_add_listener(seat, &listener, this);
    }

    /**
     * Start to use new input devices.
     * @param seat     The input devices of the user.
     * @param devices  The types of devices that there are now.
     */
    void updateDevices(wl_seat* seat, std::uint32_t devices) {
        if (!(devices & WL_SEAT_CAPABILITY_POINTER)) pointer_ = nullptr;
        if (!(devices & WL_SEAT_CAPABILITY_KEYBOARD)) keyboard_ = nullptr;
        if ((devices & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
            static const wl_pointer_listener listener = [] {
                wl_pointer_listener result{};
                result.enter = [](void* self, wl_pointer*, std::uint32_t, wl_surface*, wl_fixed_t x, wl_fixed_t y) {
                    static_cast<WaylandWindow*>(self)->received.pointer = {wl_fixed_to_int(x), wl_fixed_to_int(y)};
                };
                result.leave = [](void*, wl_pointer*, std::uint32_t, wl_surface*) {};
                result.motion = [](void* self, wl_pointer*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
                    static_cast<WaylandWindow*>(self)->received.pointer = {wl_fixed_to_int(x), wl_fixed_to_int(y)};
                };
                result.button = [](void* self, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button,
                                   std::uint32_t) {
                    static_cast<WaylandWindow*>(self)->received.buttons |=
                        button == BTN_LEFT ? kLeft : button == BTN_MIDDLE ? kMiddle : kRight;
                };
                result.axis = [](void* self, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t value) {
                    static_cast<WaylandWindow*>(self)->received.buttons |= value < 0 ? kWheelUp : kWheelDown;
                };
                result.frame = [](void*, wl_pointer*) {};
                result.axis_source = [](void*, wl_pointer*, std::uint32_t) {};
                result.axis_stop = [](void*, wl_pointer*, std::uint32_t, std::uint32_t) {};
                result.axis_discrete = [](void*, wl_pointer*, std::uint32_t, std::int32_t) {};
                return result;
            }();
            pointer_ = wl_seat_get_pointer(seat);
            wl_pointer_add_listener(pointer_, &listener, this);
        }
        if ((devices & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_) {
            static const wl_keyboard_listener listener = [] {
                wl_keyboard_listener result{};
                result.keymap = [](void* self, wl_keyboard*, std::uint32_t, int file, std::uint32_t size) {
                    static_cast<WaylandWindow*>(self)->loadKeymap(file, size);
                };
                result.enter = [](void*, wl_keyboard*, std::uint32_t, wl_surface*, wl_array*) {};
                result.leave = [](void*, wl_keyboard*, std::uint32_t, wl_surface*) {};
                result.key = [](void* self, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t key,
                                std::uint32_t state) {
                    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) static_cast<WaylandWindow*>(self)->typed(key);
                };
                result.modifiers = [](void* self, wl_keyboard*, std::uint32_t, std::uint32_t pressed,
                                      std::uint32_t latched, std::uint32_t locked, std::uint32_t group) {
                    xkb_state* keys = static_cast<WaylandWindow*>(self)->keys_.get();
                    if (keys) xkb_state_update_mask(keys, pressed, latched, locked, 0, 0, group);
                };
                result.repeat_info = [](void*, wl_keyboard*, std::int32_t, std::int32_t) {};
                return result;
            }();
            keyboard_ = wl_seat_get_keyboard(seat);
            wl_keyboard_add_listener(keyboard_, &listener, this);
        }
    }

    /**
     * Read the keyboard layout.
     * @param file  The file with the layout. This function closes it.
     * @param size  The size of the file.
     */
    void loadKeymap(int file, std::uint32_t size) {
        void* text = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0);
        close(file);
        if (text == MAP_FAILED) return;
        xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        xkb_keymap* keymap = xkb_keymap_new_from_string(context, static_cast<const char*>(text),
                                                        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
        keys_.reset(xkb_state_new(keymap));
        xkb_keymap_unref(keymap);
        xkb_context_unref(context);
        munmap(text, size);
    }

    /**
     * Record one typed key.
     * @param key  The key number of the Linux input system.
     */
    void typed(std::uint32_t key) {
        char text[8] = "";
        if (keys_) xkb_state_key_get_utf8(keys_.get(), key + 8, text, sizeof text);
        received.text += text;
    }

    Connection wayland_;
    wl_compositor* compositor_ = nullptr;
    wl_shm* shm_ = nullptr;
    xdg_wm_base* shell_ = nullptr;
    wl_surface* surface_ = nullptr;
    wl_pointer* pointer_ = nullptr;
    wl_keyboard* keyboard_ = nullptr;
    std::unique_ptr<xkb_state, decltype(&xkb_state_unref)> keys_{nullptr, xkb_state_unref};
    Rect area_{0, 0, 640, 480};
    std::uint32_t colors_[4] = {};
    bool ready_ = false;
};

/** Watches the pointer that the picture stream describes. */
class StreamPointer : public PointerWatch {
public:
    /** @param store  Gets the shapes from the picture stream. */
    explicit StreamPointer(std::shared_ptr<const PointerStore> store) : store_(std::move(store)) {}

protected:
    std::optional<PointerShape> read() override { return store_->get(version_); }

private:
    std::shared_ptr<const PointerStore> store_;
    unsigned version_ = 0;
};

/** Makes the parts for Wayland. */
class WaylandPlatform : public LinuxPlatform {
public:
    std::vector<std::string> describe() override { return describeLinux(); }

    std::vector<std::unique_ptr<ScreenCapture>> captures() override {
        std::vector<std::unique_ptr<ScreenCapture>> result;
        result.push_back(makeStreamCapture("portal", portal_, pointer_));
        result.push_back(makeStreamCapture("mutter", mutter_, pointer_));
        result.push_back(std::make_unique<ScreencopyCapture>());
        return result;
    }

    std::vector<std::unique_ptr<InputSender>> senders() override {
        std::vector<std::unique_ptr<InputSender>> result;
        result.push_back(makeSessionInput("portal", portal_));
        result.push_back(makeSessionInput("mutter", mutter_));
        result.push_back(std::make_unique<VirtualInput>());
        return result;
    }

    // No Wayland protocol lets a usual program make the screen black or stop the local input.
    std::vector<EffectEntry> effects() override { return {}; }

    std::unique_ptr<TestWindow> testWindow() override { return std::make_unique<WaylandWindow>(); }

    std::unique_ptr<PointerWatch> pointerWatch() override { return std::make_unique<StreamPointer>(pointer_); }

    void requestPermission() override {
        if (hasPortalPermission()) return;
        try {
            // This session ends immediately, thus the desktop does not show that a program shares the screen.
            makePortalSession()->open();
        } catch (const std::exception&) {
            // The desktop has no portal, or the person refused. The capture gives the cause to the client.
        }
    }

private:
    std::shared_ptr<DesktopSession> portal_ = makePortalSession();
    std::shared_ptr<DesktopSession> mutter_ = makeMutterSession();
    std::shared_ptr<PointerStore> pointer_ = std::make_shared<PointerStore>();
};

}  // namespace

std::unique_ptr<Platform> makeWaylandPlatform() { return std::make_unique<WaylandPlatform>(); }

}  // namespace solidvnc::server
