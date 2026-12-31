// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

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
        if (!seat_.logOn(request, account)) platform().unlock(request.password);
    }

private:
    Seat& seat_;
};

}  // namespace solidvnc::server
