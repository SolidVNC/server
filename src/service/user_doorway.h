// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "gatekeeper.h"

namespace solidvnc::server {

/**
 * The doorway of user mode. The program has only the rights of one user, thus
 * only this user can connect if the settings have no list of users.
 */
class UserDoorway : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest& request) override { return server::signIn(request); }

    Permission defaultPermission(const Account& account) override {
        return !owner_.name.empty() && account.name == owner_.name ? Permission::Normal : Permission::None;
    }

    bool someoneLoggedOn() override { return true; }

    bool askPerson(const Account&, const std::string&, std::chrono::seconds) override {
        throw std::runtime_error("This version cannot ask the person at the computer.");
    }

private:
    const Account owner_ = currentAccount();
};

}  // namespace solidvnc::server
