// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/tray_icon.h"

#include <utility>

namespace solidvnc::server {
namespace {

/**
 * Draw the state with a transparent background.
 * @param condition  The state.
 * @param side       The width and the height in pixels.
 */
StatusPicture drawPicture(Condition condition, int side) {
    constexpr Pixel kWhite = 0xFFFFFF;
    // The brightness of a white shape on black is its transparency.
    Framebuffer shape;
    shape.resize({side, side});
    shape.fill({0, 0, side, side}, 0);
    drawMonitor(shape, side, {}, kWhite);
    Framebuffer colors;
    colors.resize({side, side});
    colors.fill({0, 0, side, side}, conditionColor(condition));
    drawMonitor(colors, side, {}, conditionColor(condition));

    StatusPicture picture{side, {}};
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) picture.pixels.push_back((shape.row(y)[x] & 0xFF) << 24 | (colors.row(y)[x] & kWhite));
    }
    return picture;
}

}  // namespace

TrayIcon::TrayIcon(HWND window, UINT message) : window_(window), message_(message) {
    // A new bar is the same event as a new taskbar on Windows.
    const UINT barCreated = RegisterWindowMessage(_T("TaskbarCreated"));
    item_ = StatusItem::make([window, message, barCreated](StatusItem::Event event) {
        if (event == StatusItem::Event::BarChanged) {
            ::PostMessage(window, barCreated, 0, 0);
        } else {
            ::PostMessage(window, message, 0, event == StatusItem::Event::Menu ? WM_RBUTTONUP : WM_LBUTTONUP);
        }
    });
}

TrayIcon::~TrayIcon() = default;

bool TrayIcon::show(Condition condition, const std::string& tip) {
    std::vector<StatusPicture> pictures;
    for (const int side : {18, 22, 36, 44}) pictures.push_back(drawPicture(condition, side));
    return item_->show(std::move(pictures), tip);
}

// The server shows the messages itself on these systems.
void TrayIcon::tell(const std::string&) {}

}  // namespace solidvnc::server
