// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The monitor of a Linux computer, and the helper programs on its desktops.
#pragma once

#include "linux_desktops.h"
#include "seat.h"

namespace solidvnc::server {

/**
 * Operates in the service, which has the account root.
 *
 * The login service of systemd tells which session has the monitor. The logon
 * screen is also a session, with an account of its own. The helper always has
 * the rights of the user of the session.
 */
class LinuxSeat : public Seat {
public:
    std::string desktop() override;
    StartedHelper startHelper() override;
    bool someoneLoggedOn() override;
    bool hasMonitor(std::uint32_t login) override;

    /**
     * Unlock the session of the user. A logon screen has no function for a sign-in, thus the user types there.
     * @param request  The correct sign-in.
     * @param account  The user.
     */
    LogonStep logOn(const SignInRequest& request, const Account& account) override;

    DesktopSource* desktops() override { return &desktops_; }

private:
    LinuxDesktops desktops_;
};

}  // namespace solidvnc::server
