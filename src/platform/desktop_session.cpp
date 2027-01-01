// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "desktop_session.h"

#include <gio/gunixfdlist.h>
#include <linux/input-event-codes.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>

#include "linux.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;

/** Get the file for the token of the desktop portal, or an empty text. */
std::string tokenFile() {
    const char* path = std::getenv("SHARETRIAL_TOKEN_FILE");
    return path ? path : userDataFile("solidvnc/desktop-permission");
}

/**
 * Change a GLib error to an exception.
 * @param error  The error. This function releases it.
 */
[[noreturn]] void fail(GError* error) {
    const std::unique_ptr<GError, GLibDelete> owner(error);
    const std::string text = error->message;
    if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED)) throw NotPermitted(text);
    if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE)) {
        throw NotAvailable(text);
    }
    throw std::runtime_error(text);
}

/** Waits for one D-Bus signal, and keeps its parameters. */
class SignalWait {
public:
    /**
     * Start to listen.
     * @param bus        The connection.
     * @param interface  The interface that has the signal.
     * @param signal     The name of the signal.
     * @param path       The object that sends the signal.
     */
    SignalWait(GDBusConnection* bus, const char* interface, const char* signal, const std::string& path)
        : bus_(bus),
          id_(g_dbus_connection_signal_subscribe(
              bus, nullptr, interface, signal, path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
              [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* data,
                 gpointer self) { static_cast<SignalWait*>(self)->data_.reset(g_variant_ref(data)); },
              this, nullptr)) {}
    ~SignalWait() { g_dbus_connection_signal_unsubscribe(bus_, id_); }
    SignalWait(const SignalWait&) = delete;
    SignalWait& operator=(const SignalWait&) = delete;

    /**
     * Wait for the signal.
     * @param limit  The maximum time.
     * @return The parameters of the signal.
     */
    VariantPointer wait(std::chrono::seconds limit) {
        const auto end = Clock::now() + limit;
        while (!data_) {
            g_main_context_iteration(nullptr, FALSE);
            if (Clock::now() > end) throw NotPermitted("The desktop did not answer. A permission prompt can be open.");
            g_usleep(2000);
        }
        return std::move(data_);
    }

private:
    GDBusConnection* bus_;
    guint id_;
    VariantPointer data_;
};

/**
 * Read the area of a monitor.
 * @param properties  The properties of the stream, with the type a{sv}.
 * @return The area. Numbers that the desktop does not tell are 0.
 */
Rect areaOf(GVariant* properties) {
    Rect area;
    g_variant_lookup(properties, "position", "(ii)", &area.x, &area.y);
    g_variant_lookup(properties, "size", "(ii)", &area.width, &area.height);
    return area;
}

constexpr char kPortal[] = "org.freedesktop.portal.Desktop";
constexpr char kPortalPath[] = "/org/freedesktop/portal/desktop";
constexpr char kRemote[] = "org.freedesktop.portal.RemoteDesktop";
constexpr char kCast[] = "org.freedesktop.portal.ScreenCast";
constexpr char kClipboard[] = "org.freedesktop.portal.Clipboard";

/** Uses the portal, which all Wayland desktops can supply. */
class PortalDesktop final : public PortalSession {
public:
    ~PortalDesktop() override {
        listenToClipboard(nullptr);
        close();
    }

    int pipewire() override {
        return callForDescriptor(kPortal, kPortalPath, kCast, "OpenPipeWireRemote",
                                 g_variant_new("(oa{sv})", session_.c_str(), nullptr));
    }

    std::string permission() const override { return permission_; }
    bool opensWithoutQuestion() const override { return hasPortalPermission(); }
    bool hasClipboard() const override { return clipboard_; }

    void listenToClipboard(ClipboardListener listener) override {
        const bool active = static_cast<bool>(listener);
        {
            const std::lock_guard lock(listenerMutex_);
            listener_ = std::move(listener);
        }
        for (const guint id : subscriptions_) g_dbus_connection_signal_unsubscribe(bus_.get(), id);
        subscriptions_.clear();
        if (!active) return;
        subscribe("SelectionOwnerChanged", [](GDBusConnection*, const char*, const char*, const char*, const char*,
                                              GVariant* data, gpointer self) {
            GVariant* options = nullptr;
            g_variant_get(data, "(o@a{sv})", nullptr, &options);
            const VariantPointer owner(options);
            gboolean own = FALSE;
            g_variant_lookup(options, "session_is_owner", "b", &own);
            if (!own) static_cast<PortalDesktop*>(self)->tell({readTypes(options), std::nullopt});
        });
        subscribe("SelectionTransfer", [](GDBusConnection*, const char*, const char*, const char*, const char*,
                                          GVariant* data, gpointer self) {
            std::uint32_t request = 0;
            g_variant_get(data, "(osu)", nullptr, nullptr, &request);
            static_cast<PortalDesktop*>(self)->tell({{}, request});
        });
    }

    void processSignals() override {
        while (g_main_context_iteration(nullptr, FALSE)) {}
    }

    void offerClipboard(const std::vector<std::string>& types) override {
        GVariantBuilder names;
        g_variant_builder_init(&names, G_VARIANT_TYPE_STRING_ARRAY);
        for (const std::string& type : types) g_variant_builder_add(&names, "s", type.c_str());
        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "mime_types", g_variant_builder_end(&names));
        const std::lock_guard lock(mutex_);
        call(kPortal, kPortalPath, kClipboard, "SetSelection", g_variant_new("(oa{sv})", session_.c_str(), &options));
    }

    int readClipboard(const char* type) override {
        const std::lock_guard lock(mutex_);
        return callForDescriptor(kPortal, kPortalPath, kClipboard, "SelectionRead",
                                 g_variant_new("(os)", session_.c_str(), type));
    }

    int writeClipboard(std::uint32_t request) override {
        const std::lock_guard lock(mutex_);
        return callForDescriptor(kPortal, kPortalPath, kClipboard, "SelectionWrite",
                                 g_variant_new("(ou)", session_.c_str(), request));
    }

    void finishClipboard(std::uint32_t request, bool success) override {
        const std::lock_guard lock(mutex_);
        call(kPortal, kPortalPath, kClipboard, "SelectionWriteDone",
             g_variant_new("(oub)", session_.c_str(), request, success));
    }

    void sendKey(std::uint32_t keysym, bool down) override {
        notify("NotifyKeyboardKeysym", g_variant_new("(oa{sv}iu)", session_.c_str(), nullptr, keysym, down));
    }
    void sendButton(int code, bool down) override {
        notify("NotifyPointerButton", g_variant_new("(oa{sv}iu)", session_.c_str(), nullptr, code, down));
    }
    void sendWheel(int steps) override {
        notify("NotifyPointerAxisDiscrete", g_variant_new("(oa{sv}ui)", session_.c_str(), nullptr, 0u, steps));
    }

protected:
    void start() override {
        // The token of an earlier session replaces the prompt, if the desktop accepts it.
        const std::string path = tokenFile();
        std::string token;
        std::ifstream(path) >> token;

        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "session_handle_token", g_variant_new_string(newToken().c_str()));
        VariantPointer answer = request(kRemote, "CreateSession", nullptr, &options);
        const char* handle = nullptr;
        if (!g_variant_lookup(answer.get(), "session_handle", "&s", &handle)) {
            throw std::runtime_error("The portal gives no session.");
        }
        session_ = handle;

        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(3));         // keyboard, pointer
        g_variant_builder_add(&options, "{sv}", "persist_mode", g_variant_new_uint32(2));  // until revoked
        if (!token.empty()) g_variant_builder_add(&options, "{sv}", "restore_token", g_variant_new_string(token.c_str()));
        request(kRemote, "SelectDevices", session_.c_str(), &options);

        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(1));  // monitors
        g_variant_builder_add(&options, "{sv}", "multiple", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&options, "{sv}", "cursor_mode", g_variant_new_uint32(cursorMode()));
        request(kCast, "SelectSources", session_.c_str(), &options);

        try {
            call(kPortal, kPortalPath, kClipboard, "RequestClipboard",
                 g_variant_new("(oa{sv})", session_.c_str(), nullptr));
        } catch (const std::exception&) {
            // An old portal does not share the clipboard.
        }

        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        const auto begin = Clock::now();
        answer = request(kRemote, "Start", session_.c_str(), &options, true);
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin);

        const VariantPointer streams(g_variant_lookup_value(answer.get(), "streams", G_VARIANT_TYPE("a(ua{sv})")));
        for (gsize i = 0; streams && i < g_variant_n_children(streams.get()); ++i) {
            DesktopStream stream;
            GVariant* properties = nullptr;
            g_variant_get_child(streams.get(), i, "(u@a{sv})", &stream.node, &properties);
            stream.area = areaOf(VariantPointer(properties).get());
            streams_.push_back(stream);
        }
        if (streams_.empty()) throw NotPermitted("The user did not select a screen.");
        gboolean clipboard = FALSE;
        g_variant_lookup(answer.get(), "clipboard_enabled", "b", &clipboard);
        clipboard_ = clipboard;
        std::uint32_t devices = 0;
        g_variant_lookup(answer.get(), "devices", "u", &devices);
        const char* next = nullptr;
        g_variant_lookup(answer.get(), "restore_token", "&s", &next);
        if (!path.empty() && next) keep(path, next);
        permission_ = "permission after " + std::to_string(time.count()) + " ms, " +
                      (token.empty() ? "no old token" : "old token sent") + ", " +
                      (next ? "new token received" : "NO new token") + ", devices " + std::to_string(devices) +
                      ", monitors " + std::to_string(streams_.size()) + (clipboard_ ? ", clipboard" : "");
    }

    void stop() override { call(kPortal, session_, "org.freedesktop.portal.Session", "Close", nullptr); }

    void moveOn(std::size_t stream, double x, double y) override {
        notify("NotifyPointerMotionAbsolute",
               g_variant_new("(oa{sv}udd)", session_.c_str(), nullptr, streams_[stream].node, x, y));
    }

private:
    /**
     * Listen to a signal of the clipboard.
     * @param signal    The name of the signal.
     * @param callback  The function for the signal. Its last parameter is this object.
     */
    void subscribe(const char* signal, GDBusSignalCallback callback) {
        subscriptions_.push_back(g_dbus_connection_signal_subscribe(bus_.get(), kPortal, kClipboard, signal, kPortalPath,
                                                                    nullptr, G_DBUS_SIGNAL_FLAGS_NONE, callback, this,
                                                                    nullptr));
    }

    /**
     * Give an event to the listener.
     * @param event  The event.
     */
    void tell(ClipboardEvent event) {
        const std::lock_guard lock(listenerMutex_);
        if (listener_) listener_(std::move(event));
    }

    /**
     * Read the types of the text.
     * @param options  The options of the signal, with the type a{sv}.
     */
    static std::vector<std::string> readTypes(GVariant* options) {
        VariantPointer value(g_variant_lookup_value(options, "mime_types", nullptr));
        // Some desktops put the list in a structure.
        if (value && g_variant_is_of_type(value.get(), G_VARIANT_TYPE("(as)"))) {
            value.reset(g_variant_get_child_value(value.get(), 0));
        }
        std::vector<std::string> types;
        if (!value || !g_variant_is_of_type(value.get(), G_VARIANT_TYPE_STRING_ARRAY)) return types;
        for (gsize i = 0; i < g_variant_n_children(value.get()); ++i) {
            const VariantPointer type(g_variant_get_child_value(value.get(), i));
            types.emplace_back(g_variant_get_string(type.get(), nullptr));
        }
        return types;
    }

    /** Make a name for a request or a session. All sessions of the program use one connection, thus it is unique. */
    static std::string newToken() {
        static std::atomic<unsigned> number{0};
        return "solidvnc" + std::to_string(++number);
    }

    /** Select how the stream has the pointer: with its shape apart from the picture, or not at all. */
    std::uint32_t cursorMode() {
        constexpr std::uint32_t kHidden = 1, kMetadata = 4;
        try {
            const VariantPointer modes = property(kPortal, kPortalPath, kCast, "AvailableCursorModes");
            return g_variant_get_uint32(modes.get()) & kMetadata ? kMetadata : kHidden;
        } catch (const std::exception&) {
            return kHidden;  // An old portal does not have the property.
        }
    }

    /**
     * Keep a token for the next start.
     * @param path   The file.
     * @param token  The token. It lets a program control the desktop, thus only the owner can read the file.
     */
    static void keep(const std::string& path, const std::string& token) {
        try {
            const std::filesystem::path directory = std::filesystem::path(path).parent_path();
            if (!directory.empty()) std::filesystem::create_directories(directory);
            writeFile(path, token, FileAccess::Owner);
        } catch (const std::exception&) {
            // The desktop asks again at the next start.
        }
    }

    /**
     * Send input, without a wait for the answer.
     * @param method      The method of the portal.
     * @param parameters  The parameters.
     */
    void notify(const char* method, GVariant* parameters) {
        call(kPortal, kPortalPath, kRemote, method, parameters);
    }

    /**
     * Call a portal method that answers with a signal.
     * @param interface  The portal.
     * @param method     The method.
     * @param session    The session, or null for a method that has no session.
     * @param options    The options. This function finishes the builder.
     * @param parent     True if the method has a parameter for the parent window.
     * @return The results of the portal.
     */
    VariantPointer request(const char* interface, const char* method, const char* session,
                           GVariantBuilder* options, bool parent = false) {
        // The portal makes the path of the request from the name of the caller and the token.
        const std::string token = newToken();
        std::string sender = g_dbus_connection_get_unique_name(bus_.get()) + 1;
        for (char& letter : sender) if (letter == '.') letter = '_';
        SignalWait response(bus_.get(), "org.freedesktop.portal.Request", "Response",
                            "/org/freedesktop/portal/desktop/request/" + sender + "/" + token);
        g_variant_builder_add(options, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
        GVariant* parameters = !session ? g_variant_new("(a{sv})", options)
                               : parent ? g_variant_new("(osa{sv})", session, "", options)
                                        : g_variant_new("(oa{sv})", session, options);
        call(kPortal, kPortalPath, interface, method, parameters);
        const VariantPointer data = response.wait(std::chrono::seconds(60));
        std::uint32_t code = 0;
        GVariant* results = nullptr;
        g_variant_get(data.get(), "(u@a{sv})", &code, &results);
        VariantPointer owner(results);
        if (code != 0) throw NotPermitted(std::string(method) + ": the user or the desktop refused.");
        return owner;
    }

    std::string session_;
    std::string permission_;
    std::atomic<bool> clipboard_{false};
    std::vector<guint> subscriptions_;
    std::mutex listenerMutex_;  ///< Protects the listener.
    ClipboardListener listener_;
};

constexpr char kMutterRemote[] = "org.gnome.Mutter.RemoteDesktop";
constexpr char kMutterCast[] = "org.gnome.Mutter.ScreenCast";

/** Uses the interface of the GNOME compositor that the GNOME remote desktop service also uses. */
class MutterSession final : public DesktopSession {
public:
    ~MutterSession() override { close(); }

    std::string permission() const override { return "no prompt"; }
    bool opensWithoutQuestion() const override { return true; }
    void rest() override { close(); }

    void sendKey(std::uint32_t keysym, bool down) override {
        notify("NotifyKeyboardKeysym", g_variant_new("(ub)", keysym, down));
    }
    void sendButton(int code, bool down) override { notify("NotifyPointerButton", g_variant_new("(ib)", code, down)); }
    void sendWheel(int steps) override { notify("NotifyPointerAxisDiscrete", g_variant_new("(ui)", 0u, steps)); }

protected:
    void start() override {
        const VariantPointer remote = call(kMutterRemote, "/org/gnome/Mutter/RemoteDesktop", kMutterRemote,
                                           "CreateSession", nullptr);
        const char* path = nullptr;
        g_variant_get(remote.get(), "(&o)", &path);
        session_ = path;
        const VariantPointer id = property(kMutterRemote, session_, "org.gnome.Mutter.RemoteDesktop.Session", "SessionId");

        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "remote-desktop-session-id", id.get());
        const VariantPointer cast = call(kMutterCast, "/org/gnome/Mutter/ScreenCast", kMutterCast, "CreateSession",
                                         g_variant_new("(a{sv})", &options));
        g_variant_get(cast.get(), "(&o)", &path);

        constexpr char kStream[] = "org.gnome.Mutter.ScreenCast.Stream";
        paths_.clear();
        std::vector<std::unique_ptr<SignalWait>> added;
        for (const std::string& connector : connectors()) {
            g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&options, "{sv}", "cursor-mode", g_variant_new_uint32(2));  // apart from the picture
            const VariantPointer stream = call(kMutterCast, path, "org.gnome.Mutter.ScreenCast.Session", "RecordMonitor",
                                               g_variant_new("(sa{sv})", connector.c_str(), &options));
            const char* streamPath = nullptr;
            g_variant_get(stream.get(), "(&o)", &streamPath);
            paths_.emplace_back(streamPath);
            added.push_back(std::make_unique<SignalWait>(bus_.get(), kStream, "PipeWireStreamAdded", streamPath));
        }
        notify("Start", nullptr);
        for (std::size_t i = 0; i < paths_.size(); ++i) {
            DesktopStream stream;
            g_variant_get(added[i]->wait(std::chrono::seconds(5)).get(), "(u)", &stream.node);
            stream.area = areaOf(property(kMutterCast, paths_[i], kStream, "Parameters").get());
            streams_.push_back(stream);
        }
    }

    void stop() override { notify("Stop", nullptr); }

    void moveOn(std::size_t stream, double x, double y) override {
        notify("NotifyPointerMotionAbsolute", g_variant_new("(sdd)", paths_[stream].c_str(), x, y));
    }

private:
    /** Get the name of one connector for each area of the desktop. Two monitors can show the same area. */
    std::vector<std::string> connectors() {
        const VariantPointer state = call("org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
                                          "org.gnome.Mutter.DisplayConfig", "GetCurrentState", nullptr);
        const VariantPointer areas(g_variant_get_child_value(state.get(), 2));
        std::vector<std::string> result;
        for (gsize i = 0; i < g_variant_n_children(areas.get()); ++i) {
            const VariantPointer area(g_variant_get_child_value(areas.get(), i));
            const VariantPointer monitors(g_variant_get_child_value(area.get(), 5));
            if (g_variant_n_children(monitors.get()) == 0) continue;
            const char* connector = nullptr;
            g_variant_get_child(monitors.get(), 0, "(&s&s&s&s)", &connector, nullptr, nullptr, nullptr);
            result.emplace_back(connector);
        }
        return result;
    }

    /**
     * Call a method of the session.
     * @param method      The method.
     * @param parameters  The parameters, or null.
     */
    void notify(const char* method, GVariant* parameters) {
        call(kMutterRemote, session_, "org.gnome.Mutter.RemoteDesktop.Session", method, parameters);
    }

    std::string session_;
    std::vector<std::string> paths_;  ///< The objects of the streams.
};

/** Sends input through a session. */
class SessionInput : public InputSender {
public:
    SessionInput(std::string name, std::shared_ptr<DesktopSession> session)
        : InputSender(std::move(name)), session_(std::move(session)) {}

    void open() override { session_->open(); }
    void key(std::uint32_t keysym, bool down) override { session_->key(keysym, down); }
    void move(Point position) override { session_->move(position); }

    void button(Button button, bool down) override {
        if (button >= kWheelUp) {
            if (down) session_->wheel(button == kWheelUp ? -1 : 1);
            return;
        }
        session_->button(button == kLeft ? BTN_LEFT : button == kMiddle ? BTN_MIDDLE : BTN_RIGHT, down);
    }

private:
    std::shared_ptr<DesktopSession> session_;
};

}  // namespace

DesktopSession::DesktopSession() {
    GError* error = nullptr;
    bus_.reset(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error));
    if (!bus_) fail(error);
}

void DesktopSession::open() {
    const std::lock_guard lock(mutex_);
    if (open_) return;
    streams_.clear();
    start();
    layOut(std::vector<Point>(streams_.size()));
    open_ = true;
}

void DesktopSession::close() {
    const std::lock_guard lock(mutex_);
    if (!std::exchange(open_, false)) return;
    try {
        stop();
    } catch (const std::exception&) {
        // The desktop stopped the session.
    }
}

std::vector<Rect> DesktopSession::arrange(const std::vector<Point>& sizes) {
    const std::lock_guard lock(mutex_);
    layOut(sizes);
    return layout_.areas();
}

void DesktopSession::layOut(const std::vector<Point>& sizes) {
    std::vector<MonitorPlace> places;
    for (std::size_t i = 0; i < streams_.size(); ++i) places.push_back({streams_[i].area, sizes[i].x, sizes[i].y});
    layout_ = MonitorLayout(std::move(places));
}

void DesktopSession::move(Point position) {
    const std::lock_guard lock(mutex_);
    if (!open_) return;
    const MonitorLayout::Spot spot = layout_.find(position);
    moveOn(spot.monitor, spot.x, spot.y);
}

void DesktopSession::key(std::uint32_t keysym, bool down) {
    const std::lock_guard lock(mutex_);
    if (open_) sendKey(keysym, down);
}

void DesktopSession::button(int code, bool down) {
    const std::lock_guard lock(mutex_);
    if (open_) sendButton(code, down);
}

void DesktopSession::wheel(int steps) {
    const std::lock_guard lock(mutex_);
    if (open_) sendWheel(steps);
}

int DesktopSession::callForDescriptor(const char* service, const std::string& path, const char* interface,
                                      const char* method, GVariant* parameters) {
    GError* error = nullptr;
    GUnixFDList* list = nullptr;
    const VariantPointer answer(g_dbus_connection_call_with_unix_fd_list_sync(
        bus_.get(), service, path.c_str(), interface, method, parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
        &list, nullptr, &error));
    if (!answer) fail(error);
    const int descriptor = list ? g_unix_fd_list_get(list, 0, nullptr) : -1;
    if (list) g_object_unref(list);
    if (descriptor < 0) throw std::runtime_error(std::string(method) + " gives no file.");
    return descriptor;
}

VariantPointer DesktopSession::property(const char* service, const std::string& path, const char* interface,
                                        const char* name) {
    const VariantPointer answer = call(service, path, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", interface, name));
    GVariant* value = nullptr;
    g_variant_get(answer.get(), "(v)", &value);
    return VariantPointer(value);
}

VariantPointer DesktopSession::call(const char* service, const std::string& path, const char* interface,
                                    const char* method, GVariant* parameters) {
    GError* error = nullptr;
    VariantPointer answer(g_dbus_connection_call_sync(bus_.get(), service, path.c_str(), interface, method, parameters,
                                                      nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, &error));
    if (!answer) fail(error);
    return answer;
}

bool hasPortalPermission() {
    std::string token;
    std::ifstream(tokenFile()) >> token;
    return !token.empty();
}

std::shared_ptr<PortalSession> makePortalSession() { return std::make_shared<PortalDesktop>(); }
std::shared_ptr<DesktopSession> makeMutterSession() { return std::make_shared<MutterSession>(); }

std::unique_ptr<InputSender> makeSessionInput(std::string name, std::shared_ptr<DesktopSession> session) {
    return std::make_unique<SessionInput>(std::move(name), std::move(session));
}

}  // namespace solidvnc::server
