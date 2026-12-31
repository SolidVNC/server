// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Screen sharing on an X11 desktop.
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>

#include <poll.h>
#include <sys/ipc.h>
#include <sys/shm.h>

#include <algorithm>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

#include "keyboard_input.h"
#include "linux.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

/** A connection to the X server. */
class Connection {
public:
    Connection() : display(XOpenDisplay(nullptr)) {
        if (!display) throw NotPermitted("The X server does not accept the connection.");
    }
    ~Connection() { XCloseDisplay(display); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    Window root() const { return DefaultRootWindow(display); }
    int width() const { return DisplayWidth(display, DefaultScreen(display)); }
    int height() const { return DisplayHeight(display, DefaultScreen(display)); }

    /**
     * Wait for an event.
     * @param time  The maximum time.
     * @return True if there is an event.
     */
    bool wait(milliseconds time) const {
        if (XPending(display)) return true;
        pollfd descriptor{ConnectionNumber(display), POLLIN, 0};
        poll(&descriptor, 1, static_cast<int>(std::max<long long>(time.count(), 0)));
        return XPending(display) > 0;
    }

    Display* const display;
};

/** Mixin for a part that has its own connection to the X server. */
class WithConnection {
protected:
    /** Get the connection, and open it the first time. */
    Connection& x() {
        if (!connection_) connection_ = std::make_unique<Connection>();
        return *connection_;
    }
    Display* display() { return x().display; }

private:
    std::unique_ptr<Connection> connection_;
};

/** A base class for the captures. It knows the size of the screen and the monitors. */
class RootCapture : public ScreenCapture, protected WithConnection {
public:
    using ScreenCapture::ScreenCapture;

protected:
    /** Ask for an event when the size of the screen changes. */
    void watchSize() {
        int error = 0;
        int major = 0;
        int minor = 0;
        if (!XRRQueryExtension(display(), &sizeEvent_, &error) || !XRRQueryVersion(display(), &major, &minor)) return;
        hasSize_ = true;
        hasMonitors_ = major > 1 || minor >= 5;
        XRRSelectInput(display(), x().root(), RRScreenChangeNotifyMask);
    }

    /**
     * Use an event.
     * @param event  The event.
     * @return True if it tells a new size of the screen.
     */
    bool changesSize(XEvent& event) const {
        if (!hasSize_ || event.type != sizeEvent_ + RRScreenChangeNotify) return false;
        XRRUpdateConfiguration(&event);  // Without this call, the library continues to tell the old size.
        return true;
    }

    /** Get the areas of the monitors. */
    std::vector<Rect> monitors() {
        std::vector<Rect> areas;
        int count = 0;
        const std::unique_ptr<XRRMonitorInfo, void (*)(XRRMonitorInfo*)> list(
            hasMonitors_ ? XRRGetMonitors(display(), x().root(), True, &count) : nullptr, XRRFreeMonitors);
        const int width = x().width();
        const int height = x().height();
        for (int i = 0; i < count; ++i) {
            const XRRMonitorInfo& monitor = list.get()[i];
            // The size can change between the two questions to the X server.
            if (monitor.x < 0 || monitor.y < 0 || monitor.width <= 0 || monitor.height <= 0 ||
                monitor.x + monitor.width > width || monitor.y + monitor.height > height) {
                return {};
            }
            areas.push_back({monitor.x, monitor.y, monitor.width, monitor.height});
        }
        return areas;
    }

private:
    int sizeEvent_ = 0;
    bool hasSize_ = false;
    bool hasMonitors_ = false;
};

/** Reads the screen through the network protocol. It also works with a remote X server. */
class PlainCapture : public RootCapture {
public:
    PlainCapture() : RootCapture("x11-getimage") {}
    void open() override { watchSize(); }

    bool grab(Image& image, milliseconds) override {
        while (XPending(display()) > 0) {
            XEvent event;
            XNextEvent(display(), &event);
            changesSize(event);
        }
        XImage* picture = XGetImage(display(), x().root(), 0, 0, static_cast<unsigned>(x().width()),
                                    static_cast<unsigned>(x().height()), AllPlanes, ZPixmap);
        if (!picture) throw std::runtime_error("XGetImage gives no picture.");
        const bool usable = picture->bits_per_pixel == 32;
        if (usable) image.copyFrom(picture->data, picture->bytes_per_line, picture->width, picture->height);
        image.setMonitors(monitors());
        XDestroyImage(picture);
        if (!usable) throw NotAvailable("The screen does not have 32 bits for each pixel.");
        return true;
    }
};

/** Reads the screen through shared memory, and only after the X server reports a change. */
class SharedCapture : public RootCapture {
public:
    SharedCapture() : RootCapture("x11-shm-damage") {}
    ~SharedCapture() override { close(); }

    void open() override {
        close();
        watchSize();
        int error = 0;
        if (!XShmQueryExtension(display())) throw NotAvailable("The X server has no MIT-SHM extension.");
        if (!XDamageQueryExtension(display(), &damageEvent_, &error)) {
            throw NotAvailable("The X server has no DAMAGE extension.");
        }
        const int screen = DefaultScreen(display());
        picture_ = XShmCreateImage(display(), DefaultVisual(display(), screen),
                                   static_cast<unsigned>(DefaultDepth(display(), screen)), ZPixmap,
                                   nullptr, &segment_, static_cast<unsigned>(x().width()),
                                   static_cast<unsigned>(x().height()));
        if (!picture_ || picture_->bits_per_pixel != 32) {
            throw NotAvailable("The screen does not have 32 bits for each pixel.");
        }
        segment_.shmid = shmget(IPC_PRIVATE, static_cast<std::size_t>(picture_->bytes_per_line) *
                                static_cast<std::size_t>(picture_->height), IPC_CREAT | 0600);
        segment_.shmaddr = picture_->data = static_cast<char*>(shmat(segment_.shmid, nullptr, 0));
        segment_.readOnly = False;
        XShmAttach(display(), &segment_);
        XSync(display(), False);
        // The system removes the memory after the two programs detach it.
        shmctl(segment_.shmid, IPC_RMID, nullptr);
        damage_ = XDamageCreate(display(), x().root(), XDamageReportNonEmpty);
        first_ = true;
    }

    bool grab(Image& image, milliseconds timeout) override {
        const auto end = Clock::now() + timeout;
        bool changed = std::exchange(first_, false);
        while (!changed && x().wait(std::chrono::duration_cast<milliseconds>(end - Clock::now()))) {
            XEvent event;
            XNextEvent(display(), &event);
            if (changesSize(event)) throw std::runtime_error("The size of the screen changed.");
            changed = event.type == damageEvent_ + XDamageNotify;
        }
        if (!changed) return false;
        XDamageSubtract(display(), damage_, None, None);
        if (!XShmGetImage(display(), x().root(), picture_, 0, 0, AllPlanes)) {
            throw std::runtime_error("The size of the screen changed.");
        }
        image.copyFrom(picture_->data, picture_->bytes_per_line, picture_->width, picture_->height);
        image.setMonitors(monitors());
        return true;
    }

    bool reportsChanges() const override { return true; }

private:
    /** Release the shared memory. */
    void close() {
        if (!picture_) return;
        XDamageDestroy(display(), damage_);
        XShmDetach(display(), &segment_);
        XSync(display(), False);
        shmdt(segment_.shmaddr);
        picture_->data = nullptr;
        XDestroyImage(picture_);
        picture_ = nullptr;
    }

    XImage* picture_ = nullptr;
    XShmSegmentInfo segment_{};
    Damage damage_ = 0;
    int damageEvent_ = 0;
    bool first_ = true;
};

/** Sends input with the XTEST extension. */
class TestExtensionInput : public KeyboardInput, protected WithConnection {
public:
    TestExtensionInput() : KeyboardInput("x11-xtest") {}

    void open() override {
        int number = 0;
        if (!XTestQueryExtension(display(), &number, &number, &number, &number)) {
            throw NotAvailable("The X server has no XTEST extension.");
        }
    }

    ~TestExtensionInput() override {
        // Remove the characters that this program added to the keyboard.
        for (const auto& [keysym, code] : added_) assign(code, NoSymbol);
        XFlush(display());
    }

    void move(Point position) override {
        XTestFakeMotionEvent(display(), -1, position.x, position.y, CurrentTime);
        XFlush(display());
    }

    void button(Button button, bool down) override {
        // X11 numbers the buttons 1 to 5. The VNC protocol has one bit for each.
        unsigned number = 1;
        while (1u << (number - 1) != button) ++number;
        if (button >= kWheelUp && !down) return;
        XTestFakeButtonEvent(display(), number, down, CurrentTime);
        if (button >= kWheelUp) XTestFakeButtonEvent(display(), number, False, CurrentTime);
        XFlush(display());
    }

protected:
    void sendKey(std::uint32_t code, bool down) override { XTestFakeKeyEvent(display(), code, down, CurrentTime); }
    void finishStroke() override { XFlush(display()); }

    Stroke find(std::uint32_t keysym) override {
        // The first 256 Unicode characters also have a short key symbol, which the layouts use.
        if (keysym >= 0x01000000 && keysym <= 0x010000FF) keysym &= 0xFF;
        const bool keypad = keysym >= XK_KP_Space && keysym <= XK_KP_9;
        const bool character = keysym < 0xFE00 || keysym >= 0x01000000;
        // For other keys, the client controls the modifiers. Shift+Tab must stay as it is.
        if (!character && !keypad) return {codeFor(keysym), {}, false};

        XkbStateRec state{};
        XkbGetState(display(), XkbUseCoreKbd, &state);
        const unsigned now = state.mods | static_cast<unsigned>(state.group) << 13;
        constexpr unsigned kAltGr = Mod5Mask;
        for (const unsigned change : {0U, unsigned{ShiftMask}, kAltGr, ShiftMask | kAltGr}) {
            const KeyCode code = codeWith(keysym, now ^ change);
            if (!code) continue;
            if (now & change) {
                return {code, held({symbol::kShiftLeft, symbol::kShiftRight, symbol::kAltGr, symbol::kModeSwitch}), true};
            }
            Stroke stroke{code, {}, false};
            if (change & ShiftMask) stroke.modifiers.push_back(codeFor(XK_Shift_L));
            if (change & kAltGr) stroke.modifiers.push_back(codeFor(XK_ISO_Level3_Shift));
            return stroke;
        }
        return {codeFor(keysym), {}, false};
    }

private:
    /**
     * Find a key that gives a character.
     * @param keysym  The key symbol.
     * @param state   The modifiers and the group of the layout.
     * @return The key, or 0.
     */
    KeyCode codeWith(std::uint32_t keysym, unsigned state) {
        int first = 0;
        int last = 0;
        XDisplayKeycodes(display(), &first, &last);
        for (int code = first; code <= last; ++code) {
            KeySym symbol = NoSymbol;
            unsigned used = 0;
            if (XkbLookupKeySym(display(), static_cast<KeyCode>(code), state, &used, &symbol) && symbol == keysym) {
                return static_cast<KeyCode>(code);
            }
        }
        return 0;
    }

    /**
     * Find the key for a key symbol. If the layout has none, add it to a free key.
     * @param keysym  The key symbol.
     */
    KeyCode codeFor(std::uint32_t keysym) {
        if (const KeyCode code = XKeysymToKeycode(display(), keysym)) return code;
        if (added_.size() == kMaxAdded) {
            // Use the oldest key again.
            const KeyCode code = added_.front().second;
            added_.erase(added_.begin());
            assign(code, keysym);
            added_.emplace_back(keysym, code);
            return code;
        }
        int first = 0;
        int last = 0;
        XDisplayKeycodes(display(), &first, &last);
        int width = 0;
        const std::unique_ptr<KeySym, int (*)(void*)> table(
            XGetKeyboardMapping(display(), static_cast<KeyCode>(first), last - first + 1, &width), XFree);
        for (int code = last; code >= first; --code) {
            const KeySym* symbols = table.get() + (code - first) * width;
            if (!std::all_of(symbols, symbols + width, [](KeySym symbol) { return symbol == NoSymbol; })) continue;
            assign(static_cast<KeyCode>(code), keysym);
            added_.emplace_back(keysym, static_cast<KeyCode>(code));
            return static_cast<KeyCode>(code);
        }
        throw std::runtime_error("The keyboard has no free key for this character.");
    }

    /**
     * Change the character of a key.
     * @param code    The key.
     * @param keysym  The key symbol.
     */
    void assign(KeyCode code, KeySym keysym) {
        // The same symbol with and without Shift makes the modifiers unimportant.
        KeySym symbols[] = {keysym, keysym};
        XChangeKeyboardMapping(display(), code, 2, symbols, 1);
        XSync(display(), False);
        // Without these events, this program would continue to use the old table.
        XEvent event;
        while (XCheckTypedEvent(display(), MappingNotify, &event)) XRefreshKeyboardMapping(&event.xmapping);
    }

    static constexpr std::size_t kMaxAdded = 8;

    std::vector<std::pair<std::uint32_t, KeyCode>> added_;
};

/** Watches the pointer with the extension XFIXES. */
class FixesPointer : public PointerWatch {
public:
    FixesPointer() {
        int error = 0;
        if (!XFixesQueryExtension(x_.display, &firstEvent_, &error)) {
            throw NotAvailable("The X server has no XFIXES extension.");
        }
        XFixesSelectCursorInput(x_.display, x_.root(), XFixesDisplayCursorNotifyMask);
        XFlush(x_.display);
    }

protected:
    std::optional<PointerShape> read() override {
        bool changed = std::exchange(first_, false);
        while (XPending(x_.display) > 0) {
            XEvent event;
            XNextEvent(x_.display, &event);
            if (event.type == firstEvent_ + XFixesCursorNotify) changed = true;
        }
        if (!changed) return std::nullopt;
        const std::unique_ptr<XFixesCursorImage, int (*)(void*)> image(XFixesGetCursorImage(x_.display), XFree);
        if (!image) return std::nullopt;
        PointerShape shape{image->width, image->height, {image->xhot, image->yhot}, {}};
        shape.pixels.resize(static_cast<std::size_t>(shape.width) * shape.height);
        // Each pixel uses a "long", which can have 64 bits.
        std::transform(image->pixels, image->pixels + shape.pixels.size(), shape.pixels.begin(),
                       [](unsigned long pixel) { return solidPixel(static_cast<std::uint32_t>(pixel)); });
        return shape;
    }

private:
    Connection x_;
    int firstEvent_ = 0;
    bool first_ = true;
};

/** Shares the selection with the name CLIPBOARD. */
class SelectionClipboard : public Clipboard {
public:
    SelectionClipboard() {
        int error = 0;
        if (!XFixesQueryExtension(x_.display, &firstEvent_, &error)) {
            throw NotAvailable("The X server has no XFIXES extension.");
        }
        window_ = XCreateSimpleWindow(x_.display, x_.root(), 0, 0, 1, 1, 0, 0, 0);
        XFixesSelectSelectionInput(x_.display, window_, clipboard_, XFixesSetSelectionOwnerNotifyMask);
        XFlush(x_.display);
    }

    std::optional<std::string> take() override {
        std::optional<std::string> text;
        while (XPending(x_.display) > 0) {
            XEvent event;
            XNextEvent(x_.display, &event);
            if (event.type == firstEvent_ + XFixesSelectionNotify) {
                const auto& change = reinterpret_cast<const XFixesSelectionNotifyEvent&>(event);
                // Ask the new owner for the text. The answer is an event.
                if (change.owner != window_ && change.owner != None) {
                    XConvertSelection(x_.display, clipboard_, utf8_, property_, window_, CurrentTime);
                }
            } else if (event.type == SelectionNotify && event.xselection.property == property_) {
                text = readProperty();
            } else if (event.type == SelectionRequest) {
                answer(event.xselectionrequest);
            }
        }
        XFlush(x_.display);
        return text;
    }

    void set(const std::string& text) override {
        text_ = text;
        XSetSelectionOwner(x_.display, clipboard_, window_, CurrentTime);
        XFlush(x_.display);
    }

private:
    /** Read the text that a program gave. */
    std::optional<std::string> readProperty() {
        Atom type = None;
        int bits = 0;
        unsigned long count = 0;
        unsigned long rest = 0;
        unsigned char* data = nullptr;
        XGetWindowProperty(x_.display, window_, property_, 0, static_cast<long>(kMaxText / 4), True, AnyPropertyType,
                           &type, &bits, &count, &rest, &data);
        const std::unique_ptr<unsigned char, int (*)(void*)> owner(data, XFree);
        // A program sends a very long text in parts, with a different type.
        if (!data || type != utf8_ || bits != 8 || rest != 0) return std::nullopt;
        return std::string(reinterpret_cast<const char*>(data), count);
    }

    /**
     * Give the text to a program.
     * @param request  The question of the program.
     */
    void answer(const XSelectionRequestEvent& request) {
        XEvent event{};
        event.xselection.type = SelectionNotify;
        event.xselection.requestor = request.requestor;
        event.xselection.selection = request.selection;
        event.xselection.target = request.target;
        event.xselection.time = request.time;
        event.xselection.property = request.property != None ? request.property : request.target;
        if (request.target == targets_) {
            const Atom list[] = {targets_, utf8_};
            XChangeProperty(x_.display, request.requestor, event.xselection.property, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(list), 2);
        } else if (request.target == utf8_ && text_.size() < kMaxText / 8) {
            XChangeProperty(x_.display, request.requestor, event.xselection.property, utf8_, 8, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(text_.data()), static_cast<int>(text_.size()));
        } else {
            event.xselection.property = None;
        }
        XSendEvent(x_.display, request.requestor, False, NoEventMask, &event);
    }

    Connection x_;
    const Atom clipboard_ = XInternAtom(x_.display, "CLIPBOARD", False);
    const Atom utf8_ = XInternAtom(x_.display, "UTF8_STRING", False);
    const Atom targets_ = XInternAtom(x_.display, "TARGETS", False);
    const Atom property_ = XInternAtom(x_.display, "SOLIDVNC_TEXT", False);
    Window window_ = None;
    int firstEvent_ = 0;
    std::string text_;
};

/** Makes the monitors black with the gamma tables. The captured picture does not change. */
class GammaBlank : public SessionEffect, protected WithConnection {
public:
    GammaBlank() : SessionEffect("x11-gamma") {}

    void apply() override {
        // A table that is black before the change shows a driver that does not use it.
        if (!evidence().empty()) throw NotAvailable("The graphics driver does not use the gamma tables.");
        forEachMonitor([this](RRCrtc monitor, XRRCrtcGamma* gamma) {
            saved_[monitor].assign(gamma->red, gamma->red + gamma->size);
            saved_[monitor].insert(saved_[monitor].end(), gamma->green, gamma->green + gamma->size);
            saved_[monitor].insert(saved_[monitor].end(), gamma->blue, gamma->blue + gamma->size);
            std::fill_n(gamma->red, gamma->size, 0);
            std::fill_n(gamma->green, gamma->size, 0);
            std::fill_n(gamma->blue, gamma->size, 0);
            XRRSetCrtcGamma(display(), monitor, gamma);
        });
        if (saved_.empty()) throw NotAvailable("The graphics driver has no gamma tables.");
        XSync(display(), False);
    }

    void restore() override {
        forEachMonitor([this](RRCrtc monitor, XRRCrtcGamma* gamma) {
            const std::vector<unsigned short>& saved = saved_[monitor];
            if (saved.size() != static_cast<std::size_t>(gamma->size) * 3) return;
            std::copy_n(saved.begin(), gamma->size, gamma->red);
            std::copy_n(saved.begin() + gamma->size, gamma->size, gamma->green);
            std::copy_n(saved.begin() + gamma->size * 2, gamma->size, gamma->blue);
            XRRSetCrtcGamma(display(), monitor, gamma);
        });
        saved_.clear();
        XSync(display(), False);
    }

    std::string evidence() override {
        int black = 0, total = 0;
        forEachMonitor([&](RRCrtc, XRRCrtcGamma* gamma) {
            ++total;
            black += gamma->red[gamma->size - 1] == 0 && gamma->green[gamma->size - 1] == 0;
        });
        return black && black == total ? "the gamma tables of all monitors are black" : "";
    }

private:
    /**
     * Do work for each monitor that operates.
     * @param work  Gets the monitor and its gamma table.
     */
    template <typename Work>
    void forEachMonitor(Work work) {
        XRRScreenResources* resources = XRRGetScreenResourcesCurrent(display(), x().root());
        for (int i = 0; resources && i < resources->ncrtc; ++i) {
            if (XRRGetCrtcGammaSize(display(), resources->crtcs[i]) == 0) continue;
            XRRCrtcGamma* gamma = XRRGetCrtcGamma(display(), resources->crtcs[i]);
            if (gamma) work(resources->crtcs[i], gamma);
            XRRFreeGamma(gamma);
        }
        if (resources) XRRFreeScreenResources(resources);
    }

    std::map<RRCrtc, std::vector<unsigned short>> saved_;
};

/** Disables the local keyboards and mouses. The XTEST devices continue to operate. */
class DisableDevices : public SessionEffect, protected WithConnection {
public:
    DisableDevices() : SessionEffect("x11-disable-devices") {}

    void apply() override {
        int opcode = 0, event = 0, error = 0;
        if (!XQueryExtension(display(), "XInputExtension", &opcode, &event, &error)) {
            throw NotAvailable("The X server has no XInput extension.");
        }
        for (const int device : localDevices()) {
            if (enabled(device)) disabled_.push_back(device);
            setEnabled(device, false);
        }
        if (disabled_.empty()) throw NotAvailable("There is no local keyboard or mouse to disable.");
    }

    void restore() override {
        for (const int device : disabled_) setEnabled(device, true);
        disabled_.clear();
    }

    std::string evidence() override {
        const std::vector<int> devices = localDevices();
        if (std::any_of(devices.begin(), devices.end(), [this](int device) { return enabled(device); })) return "";
        return std::to_string(devices.size()) + " local devices are disabled";
    }

private:
    /** Get the numbers of the devices that are not a part of the XTEST extension. */
    std::vector<int> localDevices() {
        std::vector<int> result;
        int count = 0;
        XIDeviceInfo* devices = XIQueryDevice(display(), XIAllDevices, &count);
        for (int i = 0; i < count; ++i) {
            const std::string name = devices[i].name;
            const bool slave = devices[i].use == XISlaveKeyboard || devices[i].use == XISlavePointer ||
                               devices[i].use == XIFloatingSlave;
            if (slave && name.find("XTEST") == std::string::npos) result.push_back(devices[i].deviceid);
        }
        XIFreeDeviceInfo(devices);
        return result;
    }

    /** Get the property that enables a device. */
    Atom property() { return XInternAtom(display(), "Device Enabled", False); }

    /**
     * Tell if a device is enabled.
     * @param device  The number of the device.
     */
    bool enabled(int device) {
        Atom type = 0;
        int format = 0;
        unsigned long count = 0, more = 0;
        unsigned char* data = nullptr;
        XIGetProperty(display(), device, property(), 0, 1, False, XA_INTEGER, &type, &format, &count, &more, &data);
        const bool result = data && count == 1 && *data;
        XFree(data);
        return result;
    }

    /**
     * Enable or disable a device.
     * @param device  The number of the device.
     * @param enable  True to enable it.
     */
    void setEnabled(int device, bool enable) {
        unsigned char value = enable;
        XIChangeProperty(display(), device, property(), XA_INTEGER, 8, PropModeReplace, &value, 1);
        XSync(display(), False);
    }

    std::vector<int> disabled_;
};

/** A window that is above all other windows. */
class X11Window : public TestWindow {
public:
    X11Window() {
        XSetWindowAttributes attributes{};
        attributes.override_redirect = True;
        attributes.event_mask = KeyPressMask | ButtonPressMask | PointerMotionMask | ExposureMask;
        window_ = XCreateWindow(x_.display, x_.root(), area_.x, area_.y, static_cast<unsigned>(area_.width),
                                static_cast<unsigned>(area_.height), 0, CopyFromParent, InputOutput,
                                CopyFromParent, CWOverrideRedirect | CWEventMask, &attributes);
        XMapRaised(x_.display, window_);
        context_ = XCreateGC(x_.display, window_, 0, nullptr);
    }

    void draw(const std::uint32_t (&colors)[4]) override {
        std::copy(colors, colors + 4, colors_);
        paint();
    }

    void pump(milliseconds time) override {
        for (const auto end = Clock::now() + time;;) {
            const auto left = std::chrono::duration_cast<milliseconds>(end - Clock::now());
            if (left.count() < 0 || !x_.wait(left)) return;
            XEvent event;
            XNextEvent(x_.display, &event);
            handle(event);
        }
    }

    Rect area() const override { return area_; }

private:
    /** Draw the four areas. */
    void paint() {
        const unsigned width = static_cast<unsigned>(area_.width / 2);
        const unsigned height = static_cast<unsigned>(area_.height / 2);
        for (int i = 0; i < 4; ++i) {
            XSetForeground(x_.display, context_, colors_[i]);
            XFillRectangle(x_.display, window_, context_, i % 2 * area_.width / 2,
                           i / 2 * area_.height / 2, width, height);
        }
        XFlush(x_.display);
    }

    /**
     * Record the input from one event.
     * @param event  The event.
     */
    void handle(XEvent& event) {
        if (event.type == Expose) paint();
        if (event.type == MotionNotify) received.pointer = {event.xmotion.x_root, event.xmotion.y_root};
        if (event.type == ButtonPress) {
            received.buttons |= 1u << (event.xbutton.button - 1);
            XSetInputFocus(x_.display, window_, RevertToParent, CurrentTime);
        }
        if (event.type == KeyPress) {
            char text[8];
            const int size = XLookupString(&event.xkey, text, sizeof text, nullptr, nullptr);
            received.text.append(text, static_cast<std::size_t>(size));
        }
    }

    Connection x_;
    Window window_ = 0;
    GC context_ = nullptr;
    Rect area_{80, 80, 480, 320};
    std::uint32_t colors_[4] = {};
};

/** Makes the parts for X11. */
class X11Platform : public LinuxPlatform {
public:
    X11Platform() {
        // Without this function, an error stops the program. An error can occur when the size of the screen changes.
        XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    }

    std::vector<std::string> describe() override {
        std::vector<std::string> lines = describeLinux();
        lines.push_back(std::string("X server: ") + ServerVendor(x_.display) + " " +
                        std::to_string(VendorRelease(x_.display)));
        return lines;
    }

    std::vector<std::unique_ptr<ScreenCapture>> captures() override {
        std::vector<std::unique_ptr<ScreenCapture>> result;
        result.push_back(std::make_unique<SharedCapture>());
        result.push_back(std::make_unique<PlainCapture>());
        return result;
    }

    std::vector<std::unique_ptr<InputSender>> senders() override {
        std::vector<std::unique_ptr<InputSender>> result;
        result.push_back(std::make_unique<TestExtensionInput>());
        return result;
    }

    std::vector<EffectEntry> effects() override {
        std::vector<EffectEntry> result;
        result.push_back({EffectEntry::Kind::Blank, std::make_unique<GammaBlank>()});
        result.push_back({EffectEntry::Kind::BlockInput, std::make_unique<DisableDevices>()});
        return result;
    }

    std::unique_ptr<TestWindow> testWindow() override { return std::make_unique<X11Window>(); }
    std::unique_ptr<Clipboard> clipboard() override { return std::make_unique<SelectionClipboard>(); }
    std::unique_ptr<PointerWatch> pointerWatch() override { return std::make_unique<FixesPointer>(); }

private:
    Connection x_;
};

}  // namespace

std::unique_ptr<Platform> makeX11Platform() { return std::make_unique<X11Platform>(); }

}  // namespace solidvnc::server
