// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Sessions of a Wayland desktop that give a picture stream and accept input.
#pragma once

#include <gio/gio.h>

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
 * One session that the desktop controls. The capture, the input and the clipboard
 * use the same session, thus the user sees only one permission prompt. They can
 * use it from different threads.
 */
class DesktopSession {
public:
    DesktopSession();
    virtual ~DesktopSession() = default;

    /** Start the session the first time. Later calls have no effect. */
    void open();

    /** Stop the session after an error. The next call of open() starts it again. */
    void close();

    /** Get the streams, one for each monitor. Use this function only in the thread that calls open() and close(). */
    const std::vector<DesktopStream>& streams() const { return streams_; }

    /**
     * Calculate the place of each monitor in the full picture.
     * @param sizes  The size of each stream in pixels, or 0 if it is not known.
     * @return The areas in the picture.
     */
    std::vector<Rect> arrange(const std::vector<Point>& sizes);

    /**
     * Send input to the desktop. A session that is not open ignores it.
     * @param position  The position of the pointer in the full picture.
     */
    void move(Point position);

    /**
     * Press or release a key.
     * @param keysym  The X11 key symbol.
     * @param down    True to press the key.
     */
    void key(std::uint32_t keysym, bool down);

    /**
     * Press or release a button.
     * @param code  The button number of the Linux input system.
     * @param down  True to press the button.
     */
    void button(int code, bool down);

    /**
     * Turn the wheel.
     * @param steps  The number of steps. A positive number goes down.
     */
    void wheel(int steps);

    /** Get a new connection to PipeWire, or -1 to use the usual connection of the user. */
    virtual int pipewire() { return -1; }

    /** Tell how the user gave permission. */
    virtual std::string permission() const { return {}; }

    /** Stop the session if nobody looks at the screen now. The portal keeps its session, because the clipboard needs it. */
    virtual void rest() {}

    /** Tell if open() can start the session again without a question for the user. */
    virtual bool opensWithoutQuestion() const = 0;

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

    // The functions for the input, with the same parameters as above.
    virtual void sendKey(std::uint32_t keysym, bool down) = 0;
    virtual void sendButton(int code, bool down) = 0;
    virtual void sendWheel(int steps) = 0;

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
     * Call a D-Bus method that gives a file descriptor. The parameters are the same as for call().
     * @return The descriptor, which the caller must close.
     */
    int callForDescriptor(const char* service, const std::string& path, const char* interface, const char* method,
                          GVariant* parameters);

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

    std::mutex mutex_;  ///< Protects the session. The public functions lock it.

private:
    /**
     * Calculate the layout.
     * @param sizes  The parameter of arrange().
     */
    void layOut(const std::vector<Point>& sizes);

    MonitorLayout layout_;
    bool open_ = false;
};

/** A session of the desktop portal, which can also share the clipboard. */
class PortalSession : public DesktopSession {
public:
    /** A change of the clipboard. */
    struct ClipboardEvent {
        std::vector<std::string> types;        ///< The types of the new text of a different program.
        std::optional<std::uint32_t> request;  ///< A program wants the text of this program.
    };
    using ClipboardListener = std::function<void(ClipboardEvent)>;

    /** Tell if the user and the desktop permit the clipboard. */
    virtual bool hasClipboard() const = 0;

    /**
     * Select the function that gets the events. Each thread that processes signals can call it.
     * @param listener  The function, or null.
     */
    virtual void listenToClipboard(ClipboardListener listener) = 0;

    /** Process the signals of the desktop. The function does not wait. */
    virtual void processSignals() = 0;

    /**
     * Tell the desktop that this program has a new text.
     * @param types  The types of the text.
     */
    virtual void offerClipboard(const std::vector<std::string>& types) = 0;

    /**
     * Read the text of a different program.
     * @param type  The type.
     * @return A pipe, which the caller must close.
     */
    virtual int readClipboard(const char* type) = 0;

    /**
     * Start to answer a request.
     * @param request  The number of the request.
     * @return A pipe for the text, which the caller must close.
     */
    virtual int writeClipboard(std::uint32_t request) = 0;

    /**
     * End the answer to a request.
     * @param request  The number of the request.
     * @param success  True if the pipe has the full text.
     */
    virtual void finishClipboard(std::uint32_t request, bool success) = 0;
};

/** Make a session that uses the desktop portal. The user must give permission. */
std::shared_ptr<PortalSession> makePortalSession();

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
