// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Sessions of a Wayland desktop that give a picture stream and accept input.
#pragma once

#include <gio/gio.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "monitor_layout.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Releases GLib objects for std::unique_ptr. */
struct GLibDelete {
    void operator()(GDBusConnection* object) const { g_object_unref(object); }
    void operator()(GVariant* object) const { g_variant_unref(object); }
    void operator()(GError* object) const { g_error_free(object); }
};
using VariantPointer = std::unique_ptr<GVariant, GLibDelete>;

/** The picture stream of one monitor. */
struct DesktopStream {
    std::uint32_t node = 0;  ///< The number of the PipeWire node.
    Rect area;               ///< The position on the desktop. The size is 0 if the desktop does not tell it.
};

/**
 * One session that the desktop controls. The capture and the input use the same
 * session, thus the user sees only one permission prompt.
 */
class DesktopSession {
public:
    DesktopSession();
    virtual ~DesktopSession() = default;

    /** Start the session the first time. Later calls have no effect. */
    void open();

    /** Stop the session after an error. The next call of open() starts it again. */
    void close();

    /** Get the streams, one for each monitor. */
    const std::vector<DesktopStream>& streams() const { return streams_; }

    /**
     * Calculate the place of each monitor in the full picture.
     * @param sizes  The size of each stream in pixels, or 0 if it is not known.
     * @return The areas in the picture.
     */
    std::vector<Rect> arrange(const std::vector<Point>& sizes);

    /**
     * Move the pointer. Any thread can call this function.
     * @param position  The position in the full picture.
     */
    void move(Point position);

    /** Get a new connection to PipeWire, or -1 to use the usual connection of the user. */
    virtual int pipewire() { return -1; }

    /** Tell how the user gave permission. */
    virtual std::string permission() const { return {}; }

    virtual void key(std::uint32_t keysym, bool down) = 0;

    /**
     * Press or release a button.
     * @param code  The button number of the Linux input system.
     * @param down  True to press the button.
     */
    virtual void button(int code, bool down) = 0;

    /**
     * Turn the wheel.
     * @param steps  The number of steps. A positive number goes down.
     */
    virtual void wheel(int steps) = 0;

protected:
    /** Do the first start. */
    virtual void start() = 0;

    /** Stop the session. The desktop can have stopped it before. */
    virtual void stop() = 0;

    /**
     * Move the pointer on one monitor.
     * @param stream  The number of the stream.
     * @param x       The position, in units of the desktop.
     * @param y       The position, in units of the desktop.
     */
    virtual void moveOn(std::size_t stream, double x, double y) = 0;

    /**
     * Call a D-Bus method, and wait for the answer.
     * @param service     The name of the service.
     * @param path        The object.
     * @param interface   The interface of the object.
     * @param method      The name of the method.
     * @param parameters  The parameters, or null.
     */
    VariantPointer call(const char* service, const std::string& path, const char* interface,
                        const char* method, GVariant* parameters);

    /**
     * Read a property of a D-Bus object.
     * @param service    The name of the service.
     * @param path       The object.
     * @param interface  The interface of the object.
     * @param name       The name of the property.
     */
    VariantPointer property(const char* service, const std::string& path, const char* interface, const char* name);

    std::unique_ptr<GDBusConnection, GLibDelete> bus_;
    std::vector<DesktopStream> streams_;

private:
    std::mutex mutex_;      ///< Protects the layout.
    MonitorLayout layout_;
    bool open_ = false;
};

/** Make a session that uses the desktop portal. The user must give permission. */
std::shared_ptr<DesktopSession> makePortalSession();

/** Tell if an earlier permission can replace the prompt of the desktop portal. */
bool hasPortalPermission();

/** Make a session that uses the private interface of GNOME. There is no prompt. */
std::shared_ptr<DesktopSession> makeMutterSession();

/**
 * Make a capture method that reads the stream of a session.
 * @param name     The name for the report.
 * @param session  The session.
 * @param pointer  Gets the shape of the pointer.
 */
std::unique_ptr<ScreenCapture> makeStreamCapture(std::string name, std::shared_ptr<DesktopSession> session,
                                                 std::shared_ptr<PointerStore> pointer);

/**
 * Make an input method that uses a session.
 * @param name     The name for the report.
 * @param session  The session.
 */
std::unique_ptr<InputSender> makeSessionInput(std::string name, std::shared_ptr<DesktopSession> session);

}  // namespace solidvnc::server
