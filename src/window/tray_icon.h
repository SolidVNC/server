// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <afxwin.h>

#include <memory>
#include <string>

#include "window/state_view.h"
#include "window/status_item.h"

namespace solidvnc::server {

/**
 * The icon in the notification area of the taskbar, in the menu bar of a Mac or
 * in the bar of a Linux desktop.
 */
class TrayIcon {
public:
    /**
     * Prepare the icon.
     * @param window   Gets the message when the person uses the icon.
     * @param message  The number of the message. Its second parameter is the message of the mouse.
     */
    TrayIcon(HWND window, UINT message);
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
    // One group of systems uses the first two values, and the other group uses the last one.
    [[maybe_unused]] const HWND window_;
    [[maybe_unused]] const UINT message_;
    [[maybe_unused]] bool visible_ = false;
    std::unique_ptr<StatusItem> item_;
};

}  // namespace solidvnc::server
