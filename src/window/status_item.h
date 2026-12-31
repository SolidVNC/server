// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The icon of a program in the bar of a Mac or of a Linux desktop. This file
// must not include MFC, because the headers of macOS have the same names.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace solidvnc::server {

/** A square picture for the bar. */
struct StatusPicture {
    int side = 0;
    std::vector<std::uint32_t> pixels;  ///< 0xAARRGGBB values. The colors are not multiplied by AA.
};

/** One icon in the bar. */
class StatusItem {
public:
    enum class Event {
        Open,        ///< The person wants the window, or the icon is gone.
        Menu,        ///< The person wants the menu.
        BarChanged,  ///< There is a bar now, or there is none. Call show() again.
    };
    using Handler = std::function<void(Event)>;

    /**
     * Make an icon that is not visible at first.
     * @param handler  Receives the events. It can be called from a different thread.
     */
    static std::unique_ptr<StatusItem> make(Handler handler);
    virtual ~StatusItem() = default;

    /**
     * Show the icon.
     * @param pictures  The same picture in some sizes.
     * @param tip       The UTF-8 text when the pointer is on the icon.
     * @return False if there is no bar.
     */
    virtual bool show(std::vector<StatusPicture> pictures, const std::string& tip) = 0;
};

}  // namespace solidvnc::server
