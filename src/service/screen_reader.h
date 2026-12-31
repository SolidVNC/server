// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * Reads the screen with the best method that operates.
 *
 * A method can stop at any time, for example when Windows shows the logon
 * screen or when the size changes. The reader then goes to the desktop that
 * has the keyboard, and opens the method again. If that fails, it uses the
 * next method. Only one thread can use an object of this class.
 */
class ScreenReader {
public:
    /**
     * Prepare the reader.
     * @param platform  The computer. It must exist longer than this object.
     * @param directX   False to ignore the DirectX method of Windows.
     */
    ScreenReader(Platform& platform, bool directX);

    /**
     * Read the screen.
     * @param image    Gets the picture.
     * @param timeout  The maximum time to wait for a change.
     * @return False if the screen did not change, or if a method stopped. Then call the function again.
     * @throws NotAvailable  No method operates now. A later call tries all methods again.
     */
    bool read(Image& image, std::chrono::milliseconds timeout);

    /** Get the name of the method in use, or an empty text. */
    std::string method() const { return open_ ? methods_[current_]->name() : std::string(); }

private:
    /** Open the first method that operates, from first_. */
    void open();

    Platform& platform_;
    std::vector<std::unique_ptr<ScreenCapture>> methods_;
    std::size_t current_ = 0;
    std::size_t first_ = 0;
    bool open_ = false;
    bool gavePicture_ = false;
};

}  // namespace solidvnc::server
