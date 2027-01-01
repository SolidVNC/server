// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "input_control.h"
#include "seat.h"
#include "user_doorway.h"

namespace solidvnc::server {

/**
 * The doorway of service mode. If the settings have no list of users, only the
 * administrators of the computer can connect.
 */
class ServiceDoorway : public UserDoorway {
public:
    /**
     * Prepare the doorway.
     * @param platform  The computer. It must exist longer than this object.
     * @param seat      The monitor. It must exist longer than this object.
     */
    ServiceDoorway(Platform& platform, Seat& seat) : UserDoorway(platform), seat_(seat) {}

    Permission defaultPermission(const Account& account) override {
        return account.administrator ? Permission::Normal : Permission::None;
    }

    bool someoneLoggedOn() override { return seat_.someoneLoggedOn(); }

    void passSignIn(const SignInRequest& request, const Account& account) override {
        switch (seat_.logOn(request, account)) {
            case LogonStep::None: break;
            case LogonStep::TypePassword: platform().unlock(request.password); break;
            case LogonStep::CloseMessage: closeMessage(); break;
        }
    }

private:
    /**
     * Close a message on the logon screen, for example about an incorrect password. While the message is open, the
     * screen ignores the sign-in. The space presses the button of the message. If there is no message, the space goes
     * into the box for the password, and the Backspace key removes it again.
     */
    void closeMessage() {
        const auto input = openInput(platform());
        for (const std::uint32_t keysym : {0x0020U, 0xFF08U}) {
            input->key(keysym, true);
            input->key(keysym, false);
        }
    }

    Seat& seat_;
};

}  // namespace solidvnc::server
