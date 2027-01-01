// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/tray_icon.h"

#include <shellapi.h>

#include <algorithm>

#include "platform/windows.h"
#include "solidvnc/base/unicode.h"
#include "window/resource.h"

namespace solidvnc::server {
namespace {

/** Tell if the taskbar has a light color. Before Windows 10 it is usually dark. */
bool lightTaskbar() {
    HKEY key = nullptr;
    DWORD value = 0;
    DWORD size = sizeof value;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    RegQueryValueExA(key, "SystemUsesLightTheme", nullptr, nullptr, reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    return value != 0;
}

/**
 * Copy a UTF-8 text to a member of the structure, and remove the end if it is too long.
 * @param target  The member.
 * @param text    The text.
 */
template <std::size_t Size>
void copyText(char (&target)[Size], const std::string& text) {
    const std::string value = wideToSystem(utf8ToWide(text));
    const std::size_t length = std::min(value.size(), Size - 1);
    std::copy_n(value.begin(), length, target);
    target[length] = '\0';
}

/**
 * Make the structure for the icon.
 * @param window  The window of the icon.
 */
NOTIFYICONDATAA iconData(HWND window) {
    NOTIFYICONDATAA data{};
    // Windows 95 and NT 4.0 know only the first members.
    const bool old = LOBYTE(LOWORD(GetVersion())) < 5;
    data.cbSize = old ? NOTIFYICONDATAA_V1_SIZE : NOTIFYICONDATAA_V2_SIZE;
    data.hWnd = window;
    data.uID = 1;
    return data;
}

}  // namespace

TrayIcon::TrayIcon(HWND window, UINT message) : window_(window), message_(message) {}

TrayIcon::~TrayIcon() {
    NOTIFYICONDATAA data = iconData(window_);
    if (visible_) Shell_NotifyIconA(NIM_DELETE, &data);
}

bool TrayIcon::show(Condition condition, const std::string& tip) {
    NOTIFYICONDATAA data = iconData(window_);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = message_;
    const int icon = (lightTaskbar() ? IDI_READY_LIGHT : IDI_READY_DARK) + static_cast<int>(condition);
    data.hIcon = static_cast<HICON>(LoadImageA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(icon), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    copyText(data.szTip, tip);
    // After a new start of the taskbar, the old icon does not exist.
    visible_ = Shell_NotifyIconA(NIM_MODIFY, &data) || Shell_NotifyIconA(NIM_ADD, &data);
    if (data.hIcon) DestroyIcon(data.hIcon);
    return visible_;
}

void TrayIcon::tell(const std::string& text) {
    NOTIFYICONDATAA data = iconData(window_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO;
    copyText(data.szInfoTitle, "SolidVNC");
    copyText(data.szInfo, text);
    if (visible_ && data.cbSize != NOTIFYICONDATAA_V1_SIZE) Shell_NotifyIconA(NIM_MODIFY, &data);
}

}  // namespace solidvnc::server
