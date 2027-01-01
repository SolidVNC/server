// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The monitor of a Mac, and the helper programs on its desktops.
#pragma once

#include <atomic>
#include <string>

#include "seat.h"

namespace solidvnc::server {

/**
 * Operates in the service, which has the account root.
 *
 * A service cannot start a program on a desktop of macOS. Thus launchd starts
 * a helper in each session, also in the session of the logon screen. A helper
 * connects to this object when its session gets the monitor.
 */
class MacSeat : public Seat {
public:
    /**
     * Start to listen for helpers.
     * @param path  The path of the local socket. Only root must be able to change its directory.
     * @throws std::runtime_error  The system did not open the socket.
     */
    explicit MacSeat(std::string path);
    ~MacSeat() override;
    MacSeat(const MacSeat&) = delete;
    MacSeat& operator=(const MacSeat&) = delete;

    std::string desktop() override;
    StartedHelper startHelper() override;
    bool someoneLoggedOn() override;
    bool hasMonitor(std::uint32_t login) override;
    LogonStep logOn(const SignInRequest& request, const Account& account) override;

private:
    std::string path_;
    int socket_ = -1;
};

/**
 * Do the work of a helper that launchd started. After a connection ends, the function waits for the next one,
 * because the session can get the monitor again.
 * @param path  The path of the local socket.
 * @param stop  True to end the function. A signal handler can change it.
 */
void runMacHelper(const std::string& path, const std::atomic<bool>& stop);

}  // namespace solidvnc::server
