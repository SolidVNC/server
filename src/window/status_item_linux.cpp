// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Shows the icon with the D-Bus interface StatusNotifierItem, which most Linux
// desktops have. GNOME needs an extension for it.
#include "window/status_item.h"

#include <gio/gio.h>
#include <unistd.h>

#include <mutex>
#include <thread>
#include <utility>

namespace solidvnc::server {
namespace {

constexpr char kWatcher[] = "org.kde.StatusNotifierWatcher";
constexpr char kWatcherPath[] = "/StatusNotifierWatcher";
constexpr char kItem[] = "org.kde.StatusNotifierItem";
constexpr char kItemPath[] = "/StatusNotifierItem";
constexpr int kTimeout = 5000;  ///< The maximum time for an answer, in milliseconds.

/** The part of the interface that the bars use. */
constexpr char kInterface[] = R"XML(<node><interface name="org.kde.StatusNotifierItem">
  <property name="Category" type="s" access="read"/>
  <property name="Id" type="s" access="read"/>
  <property name="Title" type="s" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="IconName" type="s" access="read"/>
  <property name="IconPixmap" type="a(iiay)" access="read"/>
  <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
  <property name="ItemIsMenu" type="b" access="read"/>
  <property name="Menu" type="o" access="read"/>
  <method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="SecondaryActivate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="ContextMenu"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="Scroll"><arg type="i" direction="in"/><arg type="s" direction="in"/></method>
  <signal name="NewIcon"/>
  <signal name="NewToolTip"/>
</interface></node>)XML";

/** Releases GLib objects. */
struct Release {
    void operator()(GVariant* object) const { g_variant_unref(object); }
    void operator()(GDBusConnection* object) const { g_object_unref(object); }
    void operator()(GDBusNodeInfo* object) const { g_dbus_node_info_unref(object); }
    void operator()(GMainContext* object) const { g_main_context_unref(object); }
    void operator()(GMainLoop* object) const { g_main_loop_unref(object); }
};
template <typename Type>
using Owner = std::unique_ptr<Type, Release>;

/** The icon. A thread answers the questions of the bar. */
class NotifierItem : public StatusItem {
public:
    /** @param handler  Receives the events. */
    explicit NotifierItem(Handler handler)
        : handler_(std::move(handler)),
          context_(g_main_context_new()),
          loop_(g_main_loop_new(context_.get(), FALSE)),
          thread_([this] { run(); }) {}

    ~NotifierItem() override {
        // The loop possibly did not start. Thus its own thread must stop it.
        g_main_context_invoke(context_.get(), stopLoop, loop_.get());
        thread_.join();
    }

    bool show(std::vector<StatusPicture> pictures, const std::string& tip) override {
        bool visible = false;
        {
            const std::scoped_lock lock(mutex_);
            pictures_ = std::move(pictures);
            tip_ = tip;
            visible = visible_;
        }
        g_main_context_invoke(context_.get(), tellChange, this);
        return visible;
    }

private:
    /** Work until the destructor stops the loop. */
    void run() {
        g_main_context_push_thread_default(context_.get());
        connection_.reset(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr));
        if (connection_) connect();
        g_main_loop_run(loop_.get());
        if (connection_) disconnect();
        g_main_context_pop_thread_default(context_.get());
    }

    /** Offer the icon, and look for the bar. */
    void connect() {
        // Without the bus, the window must not end.
        g_dbus_connection_set_exit_on_close(connection_.get(), FALSE);
        static const GDBusInterfaceVTable table{callMethod, getProperty, nullptr, {}};
        const Owner<GDBusNodeInfo> node(g_dbus_node_info_new_for_xml(kInterface, nullptr));
        object_ = g_dbus_connection_register_object(connection_.get(), kItemPath, node->interfaces[0], &table, this,
                                                    nullptr, nullptr);
        ownName_ = g_bus_own_name_on_connection(connection_.get(), name_.c_str(), G_BUS_NAME_OWNER_FLAGS_NONE, nullptr,
                                                nullptr, nullptr, nullptr);
        signal_ = g_dbus_connection_signal_subscribe(
            connection_.get(), kWatcher, kWatcher, "StatusNotifierHostRegistered", kWatcherPath, nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, gpointer self) {
                static_cast<NotifierItem*>(self)->join();
            },
            this, nullptr);
        watch_ = g_bus_watch_name_on_connection(
            connection_.get(), kWatcher, G_BUS_NAME_WATCHER_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, gpointer self) { static_cast<NotifierItem*>(self)->join(); },
            [](GDBusConnection*, const char*, gpointer self) { static_cast<NotifierItem*>(self)->setVisible(false); },
            this, nullptr);
    }

    /** Remove the icon. */
    void disconnect() {
        g_bus_unwatch_name(watch_);
        g_dbus_connection_signal_unsubscribe(connection_.get(), signal_);
        g_bus_unown_name(ownName_);
        if (object_ != 0) g_dbus_connection_unregister_object(connection_.get(), object_);
        g_dbus_connection_flush_sync(connection_.get(), nullptr, nullptr);
    }

    /** Give the icon to the bar. */
    void join() {
        const Owner<GVariant> joined(call(kWatcher, "RegisterStatusNotifierItem", g_variant_new("(s)", name_.c_str())));
        const Owner<GVariant> answer(call("org.freedesktop.DBus.Properties", "Get",
                                          g_variant_new("(ss)", kWatcher, "IsStatusNotifierHostRegistered")));
        bool hasBar = false;
        if (answer) {
            GVariant* value = nullptr;
            g_variant_get(answer.get(), "(v)", &value);
            const Owner<GVariant> owner(value);
            hasBar = g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(value);
        }
        setVisible(joined && hasBar);
    }

    /**
     * Call a method of the bar.
     * @param interface   The interface.
     * @param method      The method.
     * @param parameters  The parameters.
     * @return The answer, or null after an error.
     */
    GVariant* call(const char* interface, const char* method, GVariant* parameters) {
        return g_dbus_connection_call_sync(connection_.get(), kWatcher, kWatcherPath, interface, method, parameters,
                                           nullptr, G_DBUS_CALL_FLAGS_NONE, kTimeout, nullptr, nullptr);
    }

    /**
     * Keep the state of the bar, and tell a change.
     * @param visible  True if the bar shows the icon.
     */
    void setVisible(bool visible) {
        {
            const std::scoped_lock lock(mutex_);
            if (visible == std::exchange(visible_, visible)) return;
        }
        handler_(Event::BarChanged);
        // The person needs a different way to the window now.
        if (!visible) handler_(Event::Open);
    }

    /** Make the D-Bus value for the pictures: ARGB with the first byte A. */
    GVariant* pictureValue() const {
        GVariantBuilder list;
        g_variant_builder_init(&list, G_VARIANT_TYPE("a(iiay)"));
        for (const StatusPicture& picture : pictures_) {
            std::vector<guchar> bytes;
            for (const std::uint32_t pixel : picture.pixels) {
                for (const int shift : {24, 16, 8, 0}) bytes.push_back(static_cast<guchar>(pixel >> shift));
            }
            g_variant_builder_add(&list, "(ii@ay)", picture.side, picture.side,
                                  g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes.data(), bytes.size(), 1));
        }
        return g_variant_builder_end(&list);
    }

    /**
     * Get the value of a property.
     * @param property  The name.
     */
    GVariant* propertyValue(const std::string& property) const {
        const std::scoped_lock lock(mutex_);
        if (property == "Category") return g_variant_new_string("Communications");
        if (property == "Id") return g_variant_new_string("solidvnc-server");
        if (property == "Title") return g_variant_new_string("SolidVNC Server");
        if (property == "Status") return g_variant_new_string("Active");
        if (property == "IconPixmap") return pictureValue();
        if (property == "ToolTip") {
            return g_variant_new("(s@a(iiay)ss)", "", g_variant_new_array(G_VARIANT_TYPE("(iiay)"), nullptr, 0),
                                 tip_.c_str(), "");
        }
        if (property == "ItemIsMenu") return g_variant_new_boolean(FALSE);
        // With this path, the bar calls ContextMenu, and the window shows its own menu.
        if (property == "Menu") return g_variant_new_object_path("/NO_DBUSMENU");
        return g_variant_new_string("");
    }

    static GVariant* getProperty(GDBusConnection*, const char*, const char*, const char*, const char* property, GError**,
                                 gpointer self) {
        return static_cast<const NotifierItem*>(self)->propertyValue(property);
    }

    static void callMethod(GDBusConnection*, const char*, const char*, const char*, const char* method, GVariant*,
                           GDBusMethodInvocation* invocation, gpointer self) {
        const std::string name = method;
        if (name == "Activate") static_cast<NotifierItem*>(self)->handler_(Event::Open);
        if (name == "ContextMenu") static_cast<NotifierItem*>(self)->handler_(Event::Menu);
        g_dbus_method_invocation_return_value(invocation, nullptr);
    }

    /** Tell the bar to read the picture and the text again. This function operates in the thread of the loop. */
    static gboolean tellChange(gpointer self) {
        GDBusConnection* const connection = static_cast<NotifierItem*>(self)->connection_.get();
        for (const char* signal : {"NewIcon", "NewToolTip"}) {
            if (connection) g_dbus_connection_emit_signal(connection, nullptr, kItemPath, kItem, signal, nullptr, nullptr);
        }
        return G_SOURCE_REMOVE;
    }

    static gboolean stopLoop(gpointer loop) {
        g_main_loop_quit(static_cast<GMainLoop*>(loop));
        return G_SOURCE_REMOVE;
    }

    const Handler handler_;
    const std::string name_ = std::string(kItem) + "-" + std::to_string(getpid()) + "-1";
    const Owner<GMainContext> context_;
    const Owner<GMainLoop> loop_;

    // Only the thread uses these values.
    Owner<GDBusConnection> connection_;
    guint object_ = 0;
    guint ownName_ = 0;
    guint signal_ = 0;
    guint watch_ = 0;

    mutable std::mutex mutex_;  ///< Protects the values below.
    std::vector<StatusPicture> pictures_;
    std::string tip_;
    bool visible_ = false;

    std::thread thread_;  ///< The last member, because it uses all of the others.
};

}  // namespace

std::unique_ptr<StatusItem> StatusItem::make(Handler handler) { return std::make_unique<NotifierItem>(std::move(handler)); }

}  // namespace solidvnc::server
