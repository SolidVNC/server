// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The functions that each operating system must supply to share its screen.
// Each system derives its own classes from the base classes in this file.
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "solidvnc/files/file_desk.h"
#include "solidvnc/server/image.h"
#include "solidvnc/server/pointer_shape.h"
#include "solidvnc/server/printer_queue.h"
#include "solidvnc/server/sound_capture.h"

namespace solidvnc::server {

/** The system does not have a function, for example because it is too old. */
class NotAvailable : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** The system has the function, but this program does not have permission. */
class NotPermitted : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** A part of the platform that has a name in the reports. */
class Named {
public:
    /** @param name  The name, for example "gdi". */
    explicit Named(std::string name) : name_(std::move(name)) {}
    virtual ~Named() = default;
    Named(const Named&) = delete;
    Named& operator=(const Named&) = delete;

    const std::string& name() const { return name_; }

private:
    std::string name_;
};

/** One method to read the screen. */
class ScreenCapture : public Named {
public:
    using Named::Named;

    /**
     * Prepare the capture. This can show a permission prompt.
     * Throws NotAvailable, NotPermitted or a different exception.
     */
    virtual void open() = 0;

    /**
     * Read the screen.
     * @param image    Gets the picture.
     * @param timeout  The maximum time to wait for a change.
     * @return False if the screen did not change.
     */
    virtual bool grab(Image& image, std::chrono::milliseconds timeout) = 0;

    /** Tell if the system reports the changed areas, so that no comparison is necessary. */
    virtual bool reportsChanges() const { return false; }

    /** Get more data for the report, for example the name of the graphics adapter. */
    virtual std::string detail() const { return {}; }
};

/** The mouse buttons, with the same values as in the VNC protocol. */
enum Button : unsigned { kLeft = 1, kMiddle = 2, kRight = 4, kWheelUp = 8, kWheelDown = 16 };

/** One method to send keyboard and mouse input to the system. */
class InputSender : public Named {
public:
    using Named::Named;

    /** Prepare the input. The exceptions are the same as in ScreenCapture::open(). */
    virtual void open() = 0;

    /**
     * Press or release a key.
     * @param keysym  The X11 key symbol, as in the VNC protocol.
     * @param down    True to press the key.
     */
    virtual void key(std::uint32_t keysym, bool down) = 0;

    /**
     * Move the pointer.
     * @param position  The new position on the screen.
     */
    virtual void move(Point position) = 0;

    /**
     * Press or release a mouse button. For the wheel, only the press has an effect.
     * @param button  The button.
     * @param down    True to press the button.
     */
    virtual void button(Button button, bool down) = 0;
};

/**
 * The clipboard of the desktop. Its text is UTF-8, and each line ends with a
 * line feed. Only one thread can use an object of this class.
 */
class Clipboard {
public:
    static constexpr std::size_t kMaxText = 1024 * 1024;  ///< Longer text stays on the computer.

    virtual ~Clipboard() = default;

    /**
     * Look for new text. The function does not wait.
     * @return The text, if a program of this computer changed it since the last call.
     */
    virtual std::optional<std::string> take() = 0;

    /**
     * Change the text.
     * @param text  The text.
     */
    virtual void set(const std::string& text) = 0;
};

/** A temporary change to the computer while a user is connected. */
class SessionEffect : public Named {
public:
    using Named::Named;

    /** Make the change. The exceptions are the same as in ScreenCapture::open(). */
    virtual void apply() = 0;

    /** Go back to the state before apply(). */
    virtual void restore() = 0;

    /**
     * Ask the system if the change is in effect.
     * @return Text for the report. Empty text tells that the change is not in effect.
     */
    virtual std::string evidence() = 0;
};

/** The group of an effect, from the session settings in the build plan. */
struct EffectEntry {
    enum class Kind { Blank, BlockInput, Background, VisualEffects };
    Kind kind;
    std::unique_ptr<SessionEffect> effect;
};

/** The input that a test window received. */
struct ReceivedInput {
    Point pointer{-1, -1};
    unsigned buttons = 0;  ///< All of the buttons that were pressed.
    std::string text;      ///< The characters that were typed.
};

/** A window with known colors, which also records its input. */
class TestWindow {
public:
    virtual ~TestWindow() = default;

    /**
     * Draw four areas with different colors.
     * @param colors  The colors: top left, top right, bottom left, bottom right.
     */
    virtual void draw(const std::uint32_t (&colors)[4]) = 0;

    /**
     * Process the window events.
     * @param time  The time to wait for events.
     */
    virtual void pump(std::chrono::milliseconds time) = 0;

    /** Get the position of the window on the screen. */
    virtual Rect area() const = 0;

    ReceivedInput received;
};

/** Makes the parts for one operating system. */
class Platform {
public:
    virtual ~Platform() = default;

    /** Describe the system, one line for each fact. */
    virtual std::vector<std::string> describe() = 0;

    /** Make the methods for the system, with the best one first. */
    virtual std::vector<std::unique_ptr<ScreenCapture>> captures() = 0;
    virtual std::vector<std::unique_ptr<InputSender>> senders() = 0;
    virtual std::vector<EffectEntry> effects() = 0;
    virtual std::unique_ptr<TestWindow> testWindow() = 0;

    /**
     * Ask the person at the computer for the permission to share the screen, if the system needs it and the person
     * did not give it before. The function can wait for one minute.
     */
    virtual void requestPermission() {}

    /** Open the clipboard. The exceptions are the same as in ScreenCapture::open(). */
    virtual std::unique_ptr<Clipboard> clipboard() { throw NotAvailable("This desktop has no clipboard for the server."); }

    /** Watch the shape of the mouse pointer. The result is null if the desktop does not tell the shape. */
    virtual std::unique_ptr<PointerWatch> pointerWatch() { return nullptr; }

    /** Start to record the sound of the computer. The exceptions are the same as in ScreenCapture::open(). */
    virtual std::unique_ptr<SoundCapture> soundCapture() {
        throw NotAvailable("The server cannot record the sound of this system.");
    }

    /** Get the access to the files of the person at the computer. Received files go to the directory for downloads. */
    virtual std::unique_ptr<FileDesk> fileDesk();

    /** Get the print system, or null if the server cannot use it. In service mode, the service itself uses it. */
    virtual std::unique_ptr<PrinterQueue> printerQueue();

    /**
     * Ask the person at the computer a question. Any thread can call this function.
     * @param title    The title of the window.
     * @param text     The question.
     * @param timeout  The maximum time to wait.
     * @return True only if the person selected Yes.
     */
    virtual bool ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) = 0;

    /**
     * Show a short message, which closes by itself. Any thread can call this function.
     * @param title  The title.
     * @param text   The message.
     */
    virtual void notify(const std::string& title, const std::string& text) = 0;

    /** Lock the computer, as the setting for the last user does. */
    virtual void lock() = 0;

    /** Log off the current user. Programs with unsaved work can stop this. */
    virtual void logOff() = 0;

    /** Get the cause if the desktop ended and does not come back, for example after a log off. If not, the text is empty. */
    virtual std::string endCause() { return {}; }

    /** Tell if the lock screen waits for the password of the user of this program. */
    virtual bool screenLocked() { return false; }

    /**
     * Type a password on the lock screen. Without a lock screen, the function has no effect.
     * @param password  The UTF-8 text.
     */
    virtual void unlock(const std::string& password) { static_cast<void>(password); }

    /**
     * Process the events of the system for this thread. Some effects need this
     * in the main thread of the program. The function does not wait.
     */
    virtual void processEvents() {}

    /**
     * Go to the desktop that has the keyboard now, for example the logon screen.
     * The function has an effect only on the current thread.
     * @return The name of the desktop.
     */
    virtual std::string followInputDesktop() { throw NotAvailable("This system has one desktop."); }

    /** Press Ctrl+Alt+Delete, which Windows does not accept from the usual input functions. */
    virtual void pressSecureAttention() { throw NotAvailable("This system does not use Ctrl+Alt+Delete."); }
};

/** Make the platform for the system that the program operates on. */
std::unique_ptr<Platform> makePlatform();

}  // namespace solidvnc::server
