// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Screen sharing on Windows 95 and later. The program finds each function that
// is not in Windows 95 when it operates.
#include "windows.h"

#include "keyboard_input.h"
#include "solidvnc/server/joined_capture.h"
#include "solidvnc/base/text.h"
#include "solidvnc/base/unicode.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace solidvnc::server {

std::runtime_error windowsError(const std::string& action) {
    const DWORD code = GetLastError();
    const std::string text = action + " gives the Windows error " + std::to_string(code) + ".";
    if (code == ERROR_ACCESS_DENIED) throw NotPermitted(text);
    if (code == ERROR_CALL_NOT_IMPLEMENTED) throw NotAvailable(text);
    return std::runtime_error(text);
}

namespace {

using std::chrono::milliseconds;

// Values that are not in the headers for old Windows.
constexpr DWORD kCaptureLayered = 0x40000000;       // CAPTUREBLT
constexpr DWORD kLayered = 0x00080000;              // WS_EX_LAYERED
constexpr DWORD kNoActivate = 0x08000000;           // WS_EX_NOACTIVATE
constexpr DWORD kExcludeFromCapture = 0x11;         // WDA_EXCLUDEFROMCAPTURE
constexpr DWORD kOpaque = 2;                        // LWA_ALPHA
constexpr DWORD kInjected = 0x10;                   // LLKHF_INJECTED
constexpr DWORD kInjectedMouse = 0x01;              // LLMHF_INJECTED
constexpr DWORD kUnicodeKey = 0x0004;                // KEYEVENTF_UNICODE
constexpr UINT kMessageWheel = 0x020A;              // WM_MOUSEWHEEL
constexpr int kKeyboardHook = 13, kMouseHook = 14;  // WH_KEYBOARD_LL, WH_MOUSE_LL

/**
 * Tell if this Windows is a version or later.
 * @param major  The major version.
 * @param build  The minimum build number, for Windows 10 and 11.
 */
bool isWindows(DWORD major, DWORD build = 0) {
    // GetVersionEx() does not tell the true version on Windows 8.1 and later.
    using GetVersion = LONG WINAPI(OSVERSIONINFOW*);
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof version;
    const auto function = findFunction<GetVersion>("ntdll.dll", "RtlGetVersion");
    if (!function || function(&version) != 0) return LOBYTE(LOWORD(::GetVersion())) >= major && build == 0;
    return version.dwMajorVersion > major || (version.dwMajorVersion == major && version.dwBuildNumber >= build);
}

/** Tell if this is Windows 95, 98 or ME. */
bool isWindows9x() { return (::GetVersion() & 0x80000000) != 0; }

/** Get the name of a window class of this program. */
constexpr char kClassName[] = "SolidVNCShareTrial";

/**
 * Process the window messages of this thread.
 * @param time  The time to wait.
 */
void pumpMessages(milliseconds time) {
    const DWORD start = GetTickCount();
    const DWORD limit = static_cast<DWORD>(time.count());
    for (;;) {
        MSG message;
        while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageA(&message);
        }
        const DWORD used = GetTickCount() - start;
        if (used >= limit) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, limit - used, QS_ALLINPUT);
    }
}

/** Get the area of all monitors. Windows 95 has only one monitor. */
Rect desktopArea() {
    // SM_XVIRTUALSCREEN, SM_YVIRTUALSCREEN, SM_CXVIRTUALSCREEN and SM_CYVIRTUALSCREEN.
    const Rect all{GetSystemMetrics(76), GetSystemMetrics(77), GetSystemMetrics(78), GetSystemMetrics(79)};
    return all.width > 0 ? all : Rect{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

/**
 * Add one monitor to a list. EnumDisplayMonitors() calls this function.
 * @param area  The area of the monitor.
 * @param list  The list, as std::vector<Rect>*.
 */
BOOL CALLBACK addMonitor(HMONITOR, HDC, RECT* area, LPARAM list) {
    reinterpret_cast<std::vector<Rect>*>(list)->push_back(
        {area->left, area->top, area->right - area->left, area->bottom - area->top});
    return TRUE;
}

/**
 * Get the areas of the monitors in the picture.
 * @param desktop  The area of all monitors.
 */
std::vector<Rect> monitorAreas(const Rect& desktop) {
    using Enumerate = BOOL WINAPI(HDC, const RECT*, decltype(&addMonitor), LPARAM);
    const auto enumerate = findFunction<Enumerate>("user32.dll", "EnumDisplayMonitors");
    std::vector<Rect> areas;
    if (!enumerate) return areas;
    enumerate(nullptr, nullptr, addMonitor, reinterpret_cast<LPARAM>(&areas));
    // The monitors can change between the two questions to Windows.
    if (joinAreas(areas) != desktop) return {};
    return areas;
}

/** Reads the screen with BitBlt, which all versions of Windows have. */
class GdiCapture : public ScreenCapture {
public:
    /**
     * @param name     The name for the report.
     * @param layered  True to include the windows that are partly transparent.
     */
    GdiCapture(std::string name, bool layered) : ScreenCapture(std::move(name)), layered_(layered) {}
    ~GdiCapture() override { close(); }

    void open() override {
        close();
        screen_ = GetDC(nullptr);
        memory_ = CreateCompatibleDC(screen_);
        area_ = desktopArea();
        BITMAPINFO format{};
        format.bmiHeader.biSize = sizeof format.bmiHeader;
        format.bmiHeader.biWidth = area_.width;
        format.bmiHeader.biHeight = -area_.height;  // the first row is at the top
        format.bmiHeader.biPlanes = 1;
        format.bmiHeader.biBitCount = 32;
        bitmap_ = CreateDIBSection(screen_, &format, DIB_RGB_COLORS, &pixels_, nullptr, 0);
        if (!bitmap_) throw windowsError("CreateDIBSection");
        previous_ = SelectObject(memory_, bitmap_);
    }

    bool grab(Image& image, milliseconds) override {
        if (desktopArea() != area_) open();
        if (!BitBlt(memory_, 0, 0, area_.width, area_.height, screen_, area_.x, area_.y, SRCCOPY | (layered_ ? kCaptureLayered : 0))) {
            throw windowsError("BitBlt");
        }
        GdiFlush();
        image.copyFrom(pixels_, area_.width * 4, area_.width, area_.height);
        image.setMonitors(monitorAreas(area_));
        return true;
    }

    std::string detail() const override {
        return std::to_string(GetDeviceCaps(screen_, BITSPIXEL)) + "-bit screen";
    }

private:
    /** Release the bitmap. */
    void close() {
        if (bitmap_) {
            SelectObject(memory_, previous_);
            DeleteObject(bitmap_);
            bitmap_ = nullptr;
        }
        if (memory_) DeleteDC(std::exchange(memory_, nullptr));
        if (screen_) ReleaseDC(nullptr, std::exchange(screen_, nullptr));
    }

    const bool layered_;
    HDC screen_ = nullptr;
    HDC memory_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    void* pixels_ = nullptr;
    Rect area_;
};

/** The conversion from VNC input to Windows input. A derived class sends the result. */
class WindowsInput : public KeyboardInput {
public:
    using KeyboardInput::KeyboardInput;

    void move(Point position) override {
        // Windows uses 65536 steps for the width and for the height of all monitors together.
        const Rect desktop = desktopArea();
        constexpr DWORD kAllMonitors = 0x4000;  // MOUSEEVENTF_VIRTUALDESK
        const auto scale = [](int value, int size) { return (value * 65536 + size / 2) / size + 1; };
        sendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | kAllMonitors, scale(position.x, desktop.width),
                  scale(position.y, desktop.height), 0);
    }

    void button(Button button, bool down) override {
        switch (button) {
            case kLeft: sendMouse(down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP, 0, 0, 0); break;
            case kMiddle: sendMouse(down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP, 0, 0, 0); break;
            case kRight: sendMouse(down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP, 0, 0, 0); break;
            default:
                if (down) sendMouse(0x0800 /* MOUSEEVENTF_WHEEL */, 0, 0, button == kWheelUp ? 120 : -120);
        }
    }

protected:
    static constexpr std::uint32_t kExtendedKey = 0x100;      ///< The code of an extended key has this bit.
    static constexpr std::uint32_t kCharacter = 0x80000000U;  ///< The code is a character, and not a key.

    Stroke find(std::uint32_t keysym) override {
        if (const SpecialKey* special = findSpecialKey(keysym)) return {codeOf(*special), {}, false};
        const char32_t character = characterOf(keysym);
        if (!character) throw std::runtime_error("Windows does not have the key " + std::to_string(keysym) + ".");
        const SHORT key = scanCharacter(character);
        if (key == -1) return {kCharacter | character, {}, false};
        return withModifiers(LOBYTE(key), HIBYTE(key));
    }

    void sendKey(std::uint32_t code, bool down) override {
        const DWORD up = down ? 0 : KEYEVENTF_KEYUP;
        if (code & kCharacter) return sendCharacter(code & ~kCharacter, up);
        BYTE key = LOBYTE(code);
        // The right Shift key has its own scan code, and is not an extended key.
        const UINT scan = key == VK_RSHIFT ? 0x36 : MapVirtualKeyA(key, 0);
        // Windows 95 knows only one number for the left key and the right key.
        if (isWindows9x() && key >= VK_LSHIFT && key <= VK_RMENU) key = static_cast<BYTE>(VK_SHIFT + (key - VK_LSHIFT) / 2);
        sendKeyEvent(key, static_cast<WORD>(scan), up | (code & kExtendedKey ? KEYEVENTF_EXTENDEDKEY : 0));
    }

    /**
     * Send a key.
     * @param key    The virtual key.
     * @param scan   The scan code.
     * @param flags  The flags of keybd_event().
     */
    virtual void sendKeyEvent(BYTE key, WORD scan, DWORD flags) = 0;

    /**
     * Send a character that the keyboard layout does not have.
     * @param character  The character.
     * @param flags      The flags of keybd_event().
     */
    virtual void sendCharacter(char32_t character, DWORD flags) {
        static_cast<void>(flags);
        throw std::runtime_error("The keyboard layout does not have the character " +
                                 std::to_string(static_cast<std::uint32_t>(character)) + ".");
    }

    virtual void sendMouse(DWORD flags, LONG x, LONG y, LONG data) = 0;

private:
    /**
     * Get the code of a special key for sendKey().
     * @param key  The key.
     */
    static std::uint32_t codeOf(const SpecialKey& key) { return key.windows | (key.extended ? kExtendedKey : 0U); }

    /**
     * Find a character in the keyboard layout of the active program.
     * @param character  The character.
     * @return The virtual key and the modifiers, or -1.
     */
    static SHORT scanCharacter(char32_t character) {
        if (character > 0xFFFF) return -1;
        const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
        const auto scanWide = findFunction<SHORT WINAPI(WCHAR, HKL)>("user32.dll", "VkKeyScanExW");
        const WCHAR wide = static_cast<WCHAR>(character);
        if (scanWide && !isWindows9x()) return scanWide(wide, layout);
        char narrow[2] = {};
        BOOL replaced = FALSE;
        if (WideCharToMultiByte(CP_ACP, 0, &wide, 1, narrow, 2, nullptr, &replaced) != 1 || replaced) return -1;
        return VkKeyScanExA(narrow[0], layout);
    }

    /**
     * Find the modifier keys that must change for a character.
     * @param key     The virtual key of the character.
     * @param needed  The modifiers: 1 is Shift, 2 is Ctrl, 4 is Alt.
     */
    Stroke withModifiers(BYTE key, BYTE needed) const {
        const auto isDown = [](int virtualKey) { return (GetAsyncKeyState(virtualKey) & 0x8000) != 0; };
        // Caps Lock changes the effect of Shift, but only for letters.
        const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0 && key >= 'A' && key <= 'Z';
        const bool wantsShift = ((needed & 1) != 0) != caps;
        Stroke stroke{key, {}, false};
        // Ctrl and Alt together are AltGr. A client that holds Ctrl alone wants a shortcut.
        const bool altGr = (needed & 6) == 6 && !(isDown(VK_CONTROL) && isDown(VK_MENU));
        if (wantsShift && !isDown(VK_SHIFT)) stroke.modifiers.push_back(VK_LSHIFT);
        if (altGr) stroke.modifiers.push_back(VK_RMENU | kExtendedKey);
        if (stroke.modifiers.empty() && !wantsShift && isDown(VK_SHIFT)) {
            stroke.modifiers = held({symbol::kShiftLeft, symbol::kShiftRight});
            stroke.release = true;
        }
        return stroke;
    }
};

/** Sends input with the functions of Windows 95. */
class EventInput : public WindowsInput {
public:
    EventInput() : WindowsInput("mouse_event") {}
    void open() override {}

protected:
    void sendKeyEvent(BYTE key, WORD scan, DWORD flags) override {
        keybd_event(key, static_cast<BYTE>(scan), flags, 0);
    }
    void sendMouse(DWORD flags, LONG x, LONG y, LONG data) override {
        mouse_event(flags, static_cast<DWORD>(x), static_cast<DWORD>(y), static_cast<DWORD>(data), 0);
    }
};

/** Sends input with SendInput, which tells if Windows refuses the input. */
class SendInputSender : public WindowsInput {
public:
    SendInputSender() : WindowsInput("SendInput") {}

    void open() override {
        send_ = findFunction<UINT WINAPI(UINT, INPUT*, int)>("user32.dll", "SendInput");
        if (!send_) throw NotAvailable("This Windows does not have SendInput.");
    }

protected:
    void sendCharacter(char32_t character, DWORD flags) override {
        // Windows wants UTF-16, thus some characters need two events.
        if (character > 0xFFFF) {
            sendKeyEvent(0, static_cast<WORD>(0xD7C0 + (character >> 10)), flags | kUnicodeKey);
            sendKeyEvent(0, static_cast<WORD>(0xDC00 | (character & 0x3FF)), flags | kUnicodeKey);
        } else {
            sendKeyEvent(0, static_cast<WORD>(character), flags | kUnicodeKey);
        }
    }

    void sendKeyEvent(BYTE key, WORD scan, DWORD flags) override {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        input.ki.wScan = scan;
        input.ki.dwFlags = flags;
        send(input);
    }
    void sendMouse(DWORD flags, LONG x, LONG y, LONG data) override {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = x;
        input.mi.dy = y;
        input.mi.mouseData = static_cast<DWORD>(data);
        input.mi.dwFlags = flags;
        send(input);
    }

private:
    /**
     * Send one event.
     * @param input  The event.
     */
    void send(INPUT& input) {
        if (send_(1, &input, sizeof input) != 1) throw windowsError("SendInput");
    }

    UINT(WINAPI* send_)(UINT, INPUT*, int) = nullptr;
};

/**
 * Covers the screen with a black window that the capture does not show.
 *
 * Windows 10 version 2004 and later can exclude a window from all captures.
 * In older versions, a layered window is not in a usual BitBlt, but only when
 * the desktop composition (Aero) is off.
 */
class CoverWindow : public SessionEffect {
public:
    CoverWindow() : SessionEffect("cover-window") {}

    void apply() override {
        const auto setAlpha = findFunction<BOOL WINAPI(HWND, COLORREF, BYTE, DWORD)>("user32.dll", "SetLayeredWindowAttributes");
        if (!setAlpha) throw NotAvailable("This Windows has no layered windows.");
        const Rect desktop = desktopArea();
        window_ = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | kLayered | kNoActivate, kClassName,
                                  "SolidVNC cover", WS_POPUP, desktop.x, desktop.y, desktop.width, desktop.height, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
        if (!window_) throw windowsError("CreateWindowEx");
        setAlpha(window_, 0, 255, kOpaque);
        excluded_ = false;
        const auto setAffinity = findFunction<BOOL WINAPI(HWND, DWORD)>("user32.dll", "SetWindowDisplayAffinity");
        // Versions before 2004 show a black area in the capture, thus do not use the function there.
        if (setAffinity && isWindows(10, 19041)) excluded_ = setAffinity(window_, kExcludeFromCapture);
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        UpdateWindow(window_);
    }

    void restore() override { DestroyWindow(std::exchange(window_, nullptr)); }

    std::string evidence() override {
        if (!window_ || !IsWindowVisible(window_)) return "";
        return excluded_ ? "a black window covers the screen, and Windows excludes it from the capture"
                         : "a black layered window covers the screen";
    }

private:
    HWND window_ = nullptr;
    bool excluded_ = false;
};

/** Stops the local input with BlockInput. Windows Vista and later need an administrator. */
class BlockInputEffect : public SessionEffect {
public:
    BlockInputEffect() : SessionEffect("BlockInput") {}

    void apply() override {
        block_ = findFunction<BOOL WINAPI(BOOL)>("user32.dll", "BlockInput");
        if (!block_) throw NotAvailable("This Windows does not have BlockInput.");
        if (!block_(TRUE)) throw windowsError("BlockInput");
        active_ = true;
    }
    void restore() override {
        block_(FALSE);
        active_ = false;
    }
    std::string evidence() override { return active_ ? "Windows accepted BlockInput" : ""; }

private:
    BOOL(WINAPI* block_)(BOOL) = nullptr;
    bool active_ = false;
};

/** Stops the local input with hooks, which remove each event that no program made. */
class HookBlock : public SessionEffect {
public:
    HookBlock() : SessionEffect("input-hooks") {}

    void apply() override {
        const HINSTANCE module = GetModuleHandleA(nullptr);
        keyboard_ = SetWindowsHookExA(kKeyboardHook, filter<kInjected, 8>, module, 0);
        mouse_ = SetWindowsHookExA(kMouseHook, filter<kInjectedMouse, 12>, module, 0);
        if (!keyboard_ || !mouse_) {
            restore();
            throw NotAvailable("This Windows has no low-level input hooks.");
        }
    }
    void restore() override {
        if (keyboard_) UnhookWindowsHookEx(std::exchange(keyboard_, nullptr));
        if (mouse_) UnhookWindowsHookEx(std::exchange(mouse_, nullptr));
    }
    std::string evidence() override {
        return keyboard_ && mouse_ ? "the hooks operate, " + std::to_string(removed_) + " local events removed" : "";
    }

private:
    /**
     * Remove one event if it comes from a real keyboard or mouse.
     * @tparam Flag    The bit that shows the input of a program.
     * @tparam Offset  The position of the flags in the event data.
     */
    template <DWORD Flag, int Offset>
    static LRESULT CALLBACK filter(int code, WPARAM message, LPARAM data) {
        const DWORD flags = *reinterpret_cast<const DWORD*>(data + Offset);
        if (code == HC_ACTION && !(flags & Flag)) {
            ++removed_;
            return 1;
        }
        return CallNextHookEx(nullptr, code, message, data);
    }

    HHOOK keyboard_ = nullptr;
    HHOOK mouse_ = nullptr;
    static inline int removed_ = 0;
};

/** Removes the desktop picture. Windows does not save the change, thus it ends at the latest at the next logon. */
class NoWallpaper : public SessionEffect {
public:
    NoWallpaper() : SessionEffect("wallpaper") {}

    void apply() override {
        saved_ = current();
        if (saved_.empty()) detail_ = "there was no picture to remove";
        else detail_ = "Windows reports no desktop picture";
        char none[] = "";
        if (!SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, none, SPIF_SENDCHANGE)) {
            throw windowsError("SystemParametersInfo");
        }
        active_ = true;
    }
    void restore() override {
        SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, saved_.data(), SPIF_SENDCHANGE);
        active_ = false;
        failed_ = current() != saved_;
    }
    std::string evidence() override { return (active_ && current().empty()) || failed_ ? detail_ : ""; }

private:
    /** Get the path of the desktop picture. */
    static std::string current() {
        // The function to read the picture is not in Windows 95 and NT 4. The registry has it in all versions.
        char path[MAX_PATH] = "";
        if (SystemParametersInfoA(0x0073 /* SPI_GETDESKWALLPAPER */, sizeof path, path, 0)) return path;
        HKEY key = nullptr;
        DWORD size = sizeof path;
        if (RegOpenKeyExA(HKEY_CURRENT_USER, "Control Panel\\Desktop", 0, KEY_READ, &key) == ERROR_SUCCESS) {
            RegQueryValueExA(key, "Wallpaper", nullptr, nullptr, reinterpret_cast<BYTE*>(path), &size);
            RegCloseKey(key);
        }
        return path;
    }

    std::string saved_, detail_;
    bool active_ = false;
    bool failed_ = false;
};

/** Stops the animations and the other effects. Windows does not save the change. */
class NoVisualEffects : public SessionEffect {
public:
    NoVisualEffects() : SessionEffect("animations") {}

    void apply() override {
        for (Setting& setting : settings_) {
            setting.known = SystemParametersInfoA(setting.get, 0, &setting.saved, 0);
            if (setting.known) set(setting, FALSE);
        }
        animation_.cbSize = sizeof animation_;
        SystemParametersInfoA(SPI_GETANIMATION, sizeof animation_, &animation_, 0);
        ANIMATIONINFO none{sizeof none, 0};
        SystemParametersInfoA(SPI_SETANIMATION, sizeof none, &none, SPIF_SENDCHANGE);
        active_ = true;
    }
    void restore() override {
        for (const Setting& setting : settings_) if (setting.known) set(setting, setting.saved);
        SystemParametersInfoA(SPI_SETANIMATION, sizeof animation_, &animation_, SPIF_SENDCHANGE);
        active_ = false;
    }
    std::string evidence() override {
        int known = 0, off = 0, same = 0;
        for (const Setting& setting : settings_) {
            BOOL value = FALSE;
            if (!setting.known || !SystemParametersInfoA(setting.get, 0, &value, 0)) continue;
            ++known;
            off += !value;
            same += !value == !setting.saved;
        }
        if (!active_) return same == known ? "" : "some effects are different";
        return off == known ? std::to_string(off + 1) + " types of effects are off" : "";
    }

private:
    /** One effect that Windows can switch on and off. */
    struct Setting {
        UINT get;
        UINT set;
        bool direct;  ///< True if the new value replaces the pointer parameter.
        BOOL saved = FALSE;
        bool known = false;
    };

    /**
     * Switch one effect.
     * @param setting  The effect.
     * @param value    True to switch it on.
     */
    static void set(const Setting& setting, BOOL value) {
        SystemParametersInfoA(setting.set, setting.direct ? 0 : static_cast<UINT>(value),
                              setting.direct ? reinterpret_cast<void*>(static_cast<INT_PTR>(value)) : nullptr, SPIF_SENDCHANGE);
    }

    Setting settings_[6] = {
        {SPI_GETDRAGFULLWINDOWS, SPI_SETDRAGFULLWINDOWS, false},
        {0x1002, 0x1003, true},  // menu animation
        {0x1004, 0x1005, true},  // combo box animation
        {0x1006, 0x1007, true},  // smooth list scrolling
        {0x1024, 0x1025, true},  // shadow of windows
        {0x1042, 0x1043, true},  // animations in windows, from Vista
    };
    ANIMATIONINFO animation_{};
    bool active_ = false;
};

/** A window that is above all other windows. */
class WindowsWindow : public TestWindow {
public:
    WindowsWindow() {
        window_ = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClassName, "sharetrial", WS_POPUP, area_.x, area_.y,
                                  area_.width, area_.height, nullptr, nullptr, GetModuleHandleA(nullptr), this);
        if (!window_) throw windowsError("CreateWindowEx");
        ShowWindow(window_, SW_SHOW);
        SetForegroundWindow(window_);
    }
    ~WindowsWindow() override { DestroyWindow(window_); }

    void draw(const std::uint32_t (&colors)[4]) override {
        std::copy(colors, colors + 4, colors_);
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
        GdiFlush();
    }
    void pump(milliseconds time) override { pumpMessages(time); }
    Rect area() const override { return area_; }

    /**
     * Process one message.
     * @return True if the message is complete.
     */
    bool handle(UINT message, WPARAM first, LPARAM second) {
        switch (message) {
            case WM_PAINT: paint(); return true;
            case WM_MOUSEMOVE:
                received.pointer = {area_.x + static_cast<short>(LOWORD(second)), area_.y + static_cast<short>(HIWORD(second))};
                return true;
            case WM_LBUTTONDOWN:
                received.buttons |= kLeft;
                SetForegroundWindow(window_);
                SetFocus(window_);
                return true;
            case WM_MBUTTONDOWN: received.buttons |= kMiddle; return true;
            case WM_RBUTTONDOWN: received.buttons |= kRight; return true;
            case kMessageWheel:
                received.buttons |= static_cast<short>(HIWORD(first)) > 0 ? kWheelUp : kWheelDown;
                return true;
            case WM_CHAR: received.text += static_cast<char>(first); return true;
            default: return false;
        }
    }

private:
    /** Draw the four areas. */
    void paint() {
        PAINTSTRUCT context;
        BeginPaint(window_, &context);
        for (int i = 0; i < 4; ++i) {
            const int x = i % 2 * area_.width / 2, y = i / 2 * area_.height / 2;
            const RECT area{x, y, x + area_.width / 2, y + area_.height / 2};
            const std::uint32_t color = colors_[i];
            const HBRUSH brush = CreateSolidBrush(RGB(color >> 16 & 255, color >> 8 & 255, color & 255));
            FillRect(context.hdc, &area, brush);
            DeleteObject(brush);
        }
        EndPaint(window_, &context);
    }

    HWND window_ = nullptr;
    Rect area_{80, 80, 480, 320};
    std::uint32_t colors_[4] = {};
};

/** Receives the messages of the windows of this program. */
LRESULT CALLBACK windowProcedure(HWND handle, UINT message, WPARAM first, LPARAM second) {
    // Windows 95 does not have the 64-bit names of these functions, but the macros select the correct ones.
    if (message == WM_NCCREATE) {
        const auto data = reinterpret_cast<const CREATESTRUCTA*>(second);
        SetWindowLongPtrA(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data->lpCreateParams));
    }
    const auto window = reinterpret_cast<WindowsWindow*>(GetWindowLongPtrA(handle, GWLP_USERDATA));
    if (window && window->handle(message, first, second)) return 0;
    return DefWindowProcA(handle, message, first, second);
}

/** Shares the clipboard of the current user. */
class WindowsClipboard : public Clipboard {
public:
    std::optional<std::string> take() override {
        // Windows 95 does not count the changes, thus look at the text there.
        static const auto count = findFunction<DWORD WINAPI()>("user32.dll", "GetClipboardSequenceNumber");
        if (count) {
            const DWORD now = count();
            if (now == std::exchange(count_, now)) return std::nullopt;
        } else {
            const DWORD now = GetTickCount();
            if (now - lastLook_ < 500) return std::nullopt;
            lastLook_ = now;
        }
        auto text = read();
        if (!text || *text == text_) return std::nullopt;
        text_ = *text;
        const bool first = std::exchange(first_, false);
        // The text from before the connection stays on the computer.
        return first ? std::nullopt : text;
    }

    void set(const std::string& text) override {
        std::string lines;
        for (const char letter : text) {
            if (letter == '\n') lines += '\r';
            lines += letter;
        }
        text_ = text;
        first_ = false;
        const bool wide = !isWindows9x();
        std::string data;
        if (wide) {
            const std::wstring converted = utf8ToWide(lines);
            data.assign(reinterpret_cast<const char*>(converted.c_str()), (converted.size() + 1) * sizeof(wchar_t));
        } else {
            data = utf8ToLatin1(lines) + '\0';
        }
        const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, data.size());
        if (!memory) throw windowsError("GlobalAlloc");
        std::copy(data.begin(), data.end(), static_cast<char*>(GlobalLock(memory)));
        GlobalUnlock(memory);
        const Access access;
        // Windows owns the memory after this call.
        if (!access || !EmptyClipboard() || !SetClipboardData(wide ? CF_UNICODETEXT : CF_TEXT, memory)) {
            const auto error = windowsError("SetClipboardData");
            GlobalFree(memory);
            throw error;
        }
    }

private:
    /** Opens the clipboard, and closes it at the end. A different program can have it open. */
    class Access {
    public:
        Access() {
            for (int i = 0; i < 10 && !(open_ = OpenClipboard(nullptr) != 0); ++i) Sleep(10);
        }
        ~Access() {
            if (open_) CloseClipboard();
        }
        Access(const Access&) = delete;
        Access& operator=(const Access&) = delete;
        explicit operator bool() const { return open_; }

    private:
        bool open_ = false;
    };

    /** Read the text. */
    static std::optional<std::string> read() {
        const Access access;
        if (!access) return std::nullopt;
        const bool wide = !isWindows9x();
        const HANDLE memory = GetClipboardData(wide ? CF_UNICODETEXT : CF_TEXT);
        const void* data = memory ? GlobalLock(memory) : nullptr;
        if (!data) return std::nullopt;
        std::string text;
        if (GlobalSize(memory) <= kMaxText) {
            text = wide ? wideToUtf8(static_cast<const wchar_t*>(data)) : latin1ToUtf8(static_cast<const char*>(data));
        }
        GlobalUnlock(memory);
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        return text;
    }

    DWORD count_ = 0;
    DWORD lastLook_ = 0;
    std::string text_;
    bool first_ = true;
};

/** Watches the pointer with a function that Windows 98 and later have. */
class WindowsPointer : public PointerWatch {
public:
    using GetInfo = BOOL WINAPI(CURSORINFO*);

    /** @param getInfo  The function GetCursorInfo(). */
    explicit WindowsPointer(GetInfo* getInfo) : getInfo_(getInfo) {}

protected:
    std::optional<PointerShape> read() override {
        CURSORINFO info{};
        info.cbSize = sizeof info;
        // The function fails while a different desktop has the monitor.
        if (!getInfo_(&info)) return std::nullopt;
        const HCURSOR handle = info.flags & CURSOR_SHOWING ? info.hCursor : nullptr;
        if (known_ && handle == handle_) return std::nullopt;
        auto shape = handle ? readCursor(handle) : PointerShape{};
        if (!shape) return std::nullopt;  // Its program removed the cursor. Look again later.
        known_ = true;
        handle_ = handle;
        return shape;
    }

private:
    /** Deletes a bitmap. */
    struct BitmapDelete {
        using pointer = HBITMAP;
        void operator()(HBITMAP bitmap) const { DeleteObject(bitmap); }
    };
    using Bitmap = std::unique_ptr<HBITMAP, BitmapDelete>;

    /**
     * Read the pixels of a cursor.
     * @param cursor  The cursor.
     */
    static std::optional<PointerShape> readCursor(HCURSOR cursor) {
        ICONINFO info{};
        if (!GetIconInfo(cursor, &info)) return std::nullopt;
        const Bitmap mask(info.hbmMask), color(info.hbmColor);
        const Point hotspot{static_cast<int>(info.xHotspot), static_cast<int>(info.yHotspot)};
        BITMAP size{};
        if (!GetObjectA(mask.get(), sizeof size, &size)) return std::nullopt;
        const int width = size.bmWidth;
        std::vector<std::uint32_t> maskPixels = readPixels(mask.get(), width, size.bmHeight);
        if (!color) {
            // The lower half of the mask has the colors.
            const auto half = maskPixels.begin() + static_cast<std::ptrdiff_t>(maskPixels.size() / 2);
            const std::vector<std::uint32_t> colors(half, maskPixels.end());
            maskPixels.erase(half, maskPixels.end());
            return shapeFromMask(width, size.bmHeight / 2, hotspot, maskPixels, colors);
        }
        std::vector<std::uint32_t> colors = readPixels(color.get(), width, size.bmHeight);
        const auto isVisible = [](std::uint32_t pixel) { return pixel >> 24 != 0; };
        if (!std::any_of(colors.begin(), colors.end(), isVisible)) {
            return shapeFromMask(width, size.bmHeight, hotspot, maskPixels, colors);
        }
        // This cursor has partial transparency, and its colors are not multiplied.
        for (std::uint32_t& pixel : colors) pixel = pixel >> 24 < 128 ? 0 : pixel | 0xFF000000;
        return PointerShape{width, size.bmHeight, hotspot, std::move(colors)};
    }

    /**
     * Read a bitmap with 32 bits for each pixel.
     * @param bitmap  The bitmap.
     * @param width   The width.
     * @param height  The height.
     */
    static std::vector<std::uint32_t> readPixels(HBITMAP bitmap, int width, int height) {
        std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * height);
        BITMAPINFO format{};
        format.bmiHeader.biSize = sizeof format.bmiHeader;
        format.bmiHeader.biWidth = width;
        format.bmiHeader.biHeight = -height;  // the first row is at the top
        format.bmiHeader.biPlanes = 1;
        format.bmiHeader.biBitCount = 32;
        const HDC screen = GetDC(nullptr);
        GetDIBits(screen, bitmap, 0, static_cast<UINT>(height), pixels.data(), &format, DIB_RGB_COLORS);
        ReleaseDC(nullptr, screen);
        return pixels;
    }

    GetInfo* const getInfo_;
    HCURSOR handle_ = nullptr;
    bool known_ = false;
};

/** Ends a message box when its time is over. */
class BoxTimer {
public:
    /** @param timeout  The time. */
    explicit BoxTimer(std::chrono::seconds timeout)
        : timer_(SetTimer(nullptr, 0, static_cast<UINT>(timeout.count() * 1000), expire)) {
        expired_ = false;
    }
    ~BoxTimer() {
        KillTimer(nullptr, timer_);
        MSG message;
        if (expired_) PeekMessageA(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
    }
    BoxTimer(const BoxTimer&) = delete;
    BoxTimer& operator=(const BoxTimer&) = delete;

    /** Tell if the time is over. */
    static bool expired() { return expired_; }

private:
    /** Close the message box of this thread. All versions of Windows accept this method. */
    static void CALLBACK expire(HWND, UINT, UINT_PTR, DWORD) {
        expired_ = true;
        PostQuitMessage(0);
    }

    static thread_local inline bool expired_ = false;
    UINT_PTR timer_;
};

/**
 * Get the name of a desktop or a window station.
 * @param object  The desktop or the window station.
 */
std::string objectName(HANDLE object) {
    char name[128] = "";
    DWORD size = 0;
    return GetUserObjectInformationA(object, UOI_NAME, name, sizeof name, &size) ? name : "no name";
}

/** The number of the icon in solidvnc-server.rc. The type 14 is RT_GROUP_ICON. */
constexpr int kQuestionIcon = 2;

/** Makes the parts for Windows. */
class WindowsPlatform : public Platform {
public:
    WindowsPlatform() {
        // Without these calls, Windows gives a scaled picture on a monitor with a high resolution. The first one is
        // for monitors with different resolutions, from Windows 10. The value -4 is for version 2 of this function.
        const auto setForMonitors = findFunction<BOOL WINAPI(HANDLE)>("user32.dll", "SetProcessDpiAwarenessContext");
        const auto setAware = findFunction<BOOL WINAPI()>("user32.dll", "SetProcessDPIAware");
        if (!setForMonitors || !setForMonitors(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) {
            if (setAware) setAware();
        }
        WNDCLASSA description{};
        description.lpfnWndProc = windowProcedure;
        description.hInstance = GetModuleHandleA(nullptr);
        description.hCursor = LoadCursorA(nullptr, reinterpret_cast<LPCSTR>(IDC_ARROW));
        description.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        description.lpszClassName = kClassName;
        if (!RegisterClassA(&description)) throw windowsError("RegisterClass");
    }

    std::vector<std::string> describe() override {
        std::vector<std::string> lines;
        using GetVersion = LONG WINAPI(OSVERSIONINFOW*);
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof version;
        const auto function = findFunction<GetVersion>("ntdll.dll", "RtlGetVersion");
        char text[160];
        if (function && function(&version) == 0) {
            std::snprintf(text, sizeof text, "Windows %lu.%lu, build %lu", version.dwMajorVersion, version.dwMinorVersion,
                          version.dwBuildNumber);
        } else {
            const DWORD old = ::GetVersion();
            std::snprintf(text, sizeof text, "Windows %s %d.%02d", old & 0x80000000 ? "9x" : "NT", LOBYTE(LOWORD(old)),
                          HIBYTE(LOWORD(old)));
        }
        lines.push_back(text);
        BOOL composed = FALSE;
        if (const auto isComposed = findFunction<HRESULT WINAPI(BOOL*)>("dwmapi.dll", "DwmIsCompositionEnabled")) {
            isComposed(&composed);
        }
        std::snprintf(text, sizeof text, "Desktop composition: %s. Remote session: %s. Screen: %dx%d, %d bits.",
                      composed ? "on" : "off", GetSystemMetrics(0x1000) ? "yes" : "no", GetSystemMetrics(SM_CXSCREEN),
                      GetSystemMetrics(SM_CYSCREEN), screenDepth());
        lines.push_back(text);
        const auto isAdministrator = findFunction<BOOL WINAPI()>("shell32.dll", "IsUserAnAdmin");
        lines.push_back(std::string("Administrator: ") + (!isAdministrator ? "not known" : isAdministrator() ? "yes" : "no"));
        return lines;
    }

    std::vector<std::unique_ptr<ScreenCapture>> captures() override {
        std::vector<std::unique_ptr<ScreenCapture>> result;
        result.push_back(makeDxgiCapture());
        result.push_back(std::make_unique<GdiCapture>("gdi-layered", true));
        result.push_back(std::make_unique<GdiCapture>("gdi", false));
        return result;
    }

    std::unique_ptr<SoundCapture> soundCapture() override { return makeWindowsSound(); }

    std::vector<std::unique_ptr<InputSender>> senders() override {
        std::vector<std::unique_ptr<InputSender>> result;
        result.push_back(std::make_unique<SendInputSender>());
        result.push_back(std::make_unique<EventInput>());
        return result;
    }

    std::vector<EffectEntry> effects() override {
        using Kind = EffectEntry::Kind;
        std::vector<EffectEntry> result;
        result.push_back({Kind::Blank, std::make_unique<CoverWindow>()});
        result.push_back({Kind::BlockInput, std::make_unique<BlockInputEffect>()});
        result.push_back({Kind::BlockInput, std::make_unique<HookBlock>()});
        result.push_back({Kind::Background, std::make_unique<NoWallpaper>()});
        result.push_back({Kind::VisualEffects, std::make_unique<NoVisualEffects>()});
        return result;
    }

    std::unique_ptr<TestWindow> testWindow() override { return std::make_unique<WindowsWindow>(); }

    std::unique_ptr<Clipboard> clipboard() override { return std::make_unique<WindowsClipboard>(); }

    std::unique_ptr<PointerWatch> pointerWatch() override {
        const auto getInfo = findFunction<WindowsPointer::GetInfo>("user32.dll", "GetCursorInfo");
        return getInfo ? std::make_unique<WindowsPointer>(getInfo) : nullptr;
    }

    bool ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) override {
        const BoxTimer timer(timeout);
        // The button No is the default, thus a person who types does not accept by accident.
        constexpr UINT kStyle = MB_YESNO | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST;
        const auto show = findFunction<int WINAPI(const MSGBOXPARAMSW*)>("user32.dll", "MessageBoxIndirectW");
        int answer = 0;
        if (show && !isWindows9x() && FindResourceA(nullptr, MAKEINTRESOURCEA(kQuestionIcon), MAKEINTRESOURCEA(14))) {
            const std::wstring wideText = utf8ToWide(text);
            const std::wstring wideTitle = utf8ToWide(title);
            MSGBOXPARAMSW box{};
            box.cbSize = sizeof box;
            box.hInstance = GetModuleHandleA(nullptr);
            box.lpszText = wideText.c_str();
            box.lpszCaption = wideTitle.c_str();
            box.dwStyle = kStyle | MB_USERICON;
            box.lpszIcon = MAKEINTRESOURCEW(kQuestionIcon);
            answer = show(&box);
        } else {
            answer = MessageBoxA(nullptr, wideToSystem(utf8ToWide(text)).c_str(), wideToSystem(utf8ToWide(title)).c_str(),
                                 kStyle | MB_ICONQUESTION);
        }
        return answer == IDYES && !BoxTimer::expired();
    }

    void notify(const std::string&, const std::string&) override {
        throw NotAvailable("The server needs the SolidVNC window to show messages.");
    }

    void lock() override {
        const auto lockComputer = findFunction<BOOL WINAPI()>("user32.dll", "LockWorkStation");
        if (!lockComputer) throw NotAvailable("This Windows does not have LockWorkStation.");
        if (!lockComputer()) throw windowsError("LockWorkStation");
    }

    void logOff() override {
        if (!ExitWindowsEx(EWX_LOGOFF, 0)) throw windowsError("ExitWindowsEx");
    }

    void processEvents() override { pumpMessages(milliseconds(0)); }

    std::string followInputDesktop() override {
        if (objectName(GetProcessWindowStation()) != "WinSta0") {
            const HWINSTA station = OpenWindowStationA("WinSta0", FALSE, MAXIMUM_ALLOWED);
            if (!station) throw windowsError("OpenWindowStation");
            if (!SetProcessWindowStation(station)) throw windowsError("SetProcessWindowStation");
        }
        const HDESK desktop = OpenInputDesktop(0, FALSE, MAXIMUM_ALLOWED);
        if (!desktop) throw windowsError("OpenInputDesktop");
        const HDESK old = GetThreadDesktop(GetCurrentThreadId());
        const std::string name = objectName(desktop);
        if (name == objectName(old)) {
            CloseDesktop(desktop);
        } else {
            if (!SetThreadDesktop(desktop)) {
                const auto error = windowsError("SetThreadDesktop");
                CloseDesktop(desktop);
                throw error;
            }
            CloseDesktop(old);
        }
        return "WinSta0\\" + name;
    }

    void pressSecureAttention() override {
        const auto send = findFunction<void WINAPI(BOOL)>("sas.dll", "SendSAS");
        if (!send) throw NotAvailable("This Windows does not have SendSAS.");
        // Windows ignores the call and gives no error if the policy does not permit it.
        send(FALSE);
    }

private:
    /** Get the number of bits for each pixel of the screen. */
    static int screenDepth() {
        const HDC screen = GetDC(nullptr);
        const int depth = GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES);
        ReleaseDC(nullptr, screen);
        return depth;
    }
};

}  // namespace

std::wstring systemToWide(const std::string& text) {
    std::wstring result(text.size(), L'\0');  // One byte gives a maximum of one character.
    const int length = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                           static_cast<int>(result.size()));
    result.resize(static_cast<std::size_t>(length));
    return result;
}

std::string wideToSystem(const std::wstring& text) {
    std::string result(text.size() * 2, '\0');  // One character gives a maximum of two bytes.
    const int length = WideCharToMultiByte(CP_ACP, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                           static_cast<int>(result.size()), nullptr, nullptr);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

std::unique_ptr<Platform> makePlatform() { return std::make_unique<WindowsPlatform>(); }

}  // namespace solidvnc::server
