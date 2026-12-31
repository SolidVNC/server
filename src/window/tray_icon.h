// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <afxwin.h>

#include <string>

#include "window/state_view.h"

namespace solidvnc::server {

/**
 * The icon in the notification area of the taskbar. On a system without this
 * area, the functions have no effect.
 */
class TrayIcon {
public:
    /**
     * Prepare the icon.
     * @param window   Gets the message when the person uses the icon.
     * @param message  The number of the message. Its second parameter is the message of the mouse.
     */
    TrayIcon(HWND window, UINT message) : window_(window), message_(message) {}
    ~TrayIcon();
    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    /**
     * Show the icon for a state.
     * @param condition  The state.
     * @param tip        The text when the pointer is on the icon.
     * @return False if the system has no notification area.
     */
    bool show(Condition condition, const std::string& tip);

    /**
     * Show a short message near the icon.
     * @param text  The message.
     */
    void tell(const std::string& text);

private:
    // A system without this area does not use the values.
    [[maybe_unused]] const HWND window_;
    [[maybe_unused]] const UINT message_;
    [[maybe_unused]] bool visible_ = false;
};

}  // namespace solidvnc::server
