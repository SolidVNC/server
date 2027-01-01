// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "screen_reader.h"

#include <algorithm>

namespace solidvnc::server {

ScreenReader::ScreenReader(Platform& platform, bool directX)
    : platform_(platform), methods_(platform.captures()) {
    if (!directX) std::erase_if(methods_, [](const auto& method) { return method->name() == "dxgi"; });
}

bool ScreenReader::read(Image& image, std::chrono::milliseconds timeout) {
    if (!open_) open();
    try {
        const bool changed = methods_[current_]->grab(image, timeout);
        gavePicture_ = gavePicture_ || changed;
        return changed;
    } catch (const std::exception&) {
        // A method that gave pictures can usually continue on the new desktop.
        first_ = gavePicture_ ? 0 : (current_ + 1) % methods_.size();
        open_ = false;
        return false;
    }
}

void ScreenReader::open() {
    try {
        platform_.followInputDesktop();
    } catch (const std::exception&) {
        // The system has one desktop, or this program can see only its own desktop.
    }
    std::string causes;
    for (std::size_t i = 0; i < methods_.size(); ++i) {
        current_ = (first_ + i) % methods_.size();
        try {
            methods_[current_]->open();
            open_ = true;
            gavePicture_ = false;
            return;
        } catch (const std::exception& error) {
            causes += " " + methods_[current_]->name() + ": " + error.what();
        }
    }
    first_ = 0;
    throw NotAvailable("The server cannot read the screen." + causes);
}

}  // namespace solidvnc::server
