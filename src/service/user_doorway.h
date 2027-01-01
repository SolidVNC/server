// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "gatekeeper.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * The doorway of user mode. The program has only the rights of one user, thus
 * only this user can connect if the settings have no list of users.
 */
class UserDoorway : public Doorway {
public:
    /** @param platform  The computer. It must exist longer than this object. */
    explicit UserDoorway(Platform& platform) : platform_(platform) {}

    std::optional<Account> signIn(const SignInRequest& request) override { return server::signIn(request); }

    Permission defaultPermission(const Account& account) override {
        return !owner_.name.empty() && account.name == owner_.name ? Permission::Normal : Permission::None;
    }

    bool someoneLoggedOn() override { return true; }

    bool askPerson(const Account& account, const std::string& address, std::chrono::seconds timeout) override {
        return platform_.ask("SolidVNC", account.shownName() + " (" + address + ") wants to connect to this computer. Accept?",
                             timeout);
    }

protected:
    /** Get the computer. */
    Platform& platform() { return platform_; }

private:
    Platform& platform_;
    const Account owner_ = currentAccount();
};

}  // namespace solidvnc::server
