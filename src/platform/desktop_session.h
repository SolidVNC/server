// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Sessions of a Wayland desktop that give a picture stream and accept input.
#pragma once

#include <gio/gio.h>

#include <memory>
#include <string>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Releases GLib objects for std::unique_ptr. */
struct GLibDelete {
    void operator()(GDBusConnection* object) const { g_object_unref(object); }
    void operator()(GVariant* object) const { g_variant_unref(object); }
    void operator()(GError* object) const { g_error_free(object); }
};
using VariantPointer = std::unique_ptr<GVariant, GLibDelete>;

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

    /** Get the number of the PipeWire node that has the picture. */
    std::uint32_t node() const { return node_; }

    /** Get a new connection to PipeWire, or -1 to use the usual connection of the user. */
    virtual int pipewire() { return -1; }

    /** Tell how the user gave permission. */
    virtual std::string permission() const { return {}; }

    virtual void key(std::uint32_t keysym, bool down) = 0;
    virtual void move(Point position) = 0;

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

    std::unique_ptr<GDBusConnection, GLibDelete> bus_;
    std::uint32_t node_ = 0;

private:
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
