// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The monitor of a Windows computer, and the helper programs on its desktops.
#pragma once

#include <mutex>
#include <thread>

#include "control/pipe_windows.h"
#include "seat.h"

namespace solidvnc::server {

/**
 * Operates in the service, which has the account SYSTEM.
 *
 * On the desktop of a user, the helper has the rights of this user. Only the
 * account SYSTEM can open the desktop of the logon screen, of the lock screen
 * and of the administrator question. A helper that finds a desktop for the
 * other account ends with a code, and the service starts the other helper.
 */
class WindowsSeat : public Seat {
public:
    std::string desktop() override;
    StartedHelper startHelper() override;
    ~WindowsSeat() override;
    bool someoneLoggedOn() override;
    bool hasMonitor(std::uint32_t login) override;
    LogonStep logOn(const SignInRequest& request, const Account& account) override;
    void pressSecureAttention() override;

private:
    class Process;

    /** Get the number of the session on the monitor. */
    static DWORD session();

    /**
     * Get an access token of the user on the monitor.
     * @return The token, or null if no user is logged on.
     */
    static Handle userToken();

    /**
     * Remember which helper the desktop needs.
     * @param exitCode  The result of the helper that ended.
     */
    void helperEnded(DWORD exitCode);

    /** Stop the thread that waits for the logon screen. */
    void stopLogon();

    std::mutex logonMutex_;  ///< Protects the two values below.
    Handle logonStop_;       ///< An event that stops the thread.
    std::thread logon_;      ///< Offers a sign-in to the logon screen.

    DWORD lastSession_ = 0xFFFFFFFF;
    bool needsSystem_ = false;  ///< The monitor shows a desktop that only SYSTEM can open.
};

/**
 * Do the work of the helper program until the service stops it, or until the
 * monitor shows a desktop for the other account.
 * @param pipe    The number of the handle from the command line.
 * @param system  True if this helper has the account SYSTEM.
 * @return The exit code of the program.
 */
int runWindowsHelper(const std::string& pipe, bool system);

}  // namespace solidvnc::server
