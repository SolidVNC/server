// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "helper_platform.h"
#include "seat.h"

namespace solidvnc::server {

/**
 * Makes sure that a helper operates on the desktop that the monitor shows.
 *
 * It starts a new helper if a different user gets the monitor, or if the old
 * helper ends.
 */
class HelperKeeper {
public:
    /**
     * Start the work.
     * @param seat      The monitor. It must exist longer than this object.
     * @param platform  Gets each new helper. It must exist longer than this object.
     * @param problem   Receives the cause if a helper does not start.
     */
    HelperKeeper(Seat& seat, HelperPlatform& platform, std::function<void(const std::string&)> problem);
    ~HelperKeeper();
    HelperKeeper(const HelperKeeper&) = delete;
    HelperKeeper& operator=(const HelperKeeper&) = delete;

private:
    /** Examine the helper until the end. */
    void run();

    Seat& seat_;
    HelperPlatform& platform_;
    const std::function<void(const std::string&)> problem_;
    std::mutex mutex_;  ///< Protects stopped_.
    std::condition_variable changed_;
    bool stopped_ = false;
    std::thread thread_;
};

}  // namespace solidvnc::server
