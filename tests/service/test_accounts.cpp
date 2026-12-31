// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cstdlib>

#include "service/accounts.h"

using namespace solidvnc::server;

TEST_CASE("an empty or damaged sign-in never works") {
    CHECK_FALSE(signIn({"", "secret", "10.0.0.1"}));
    CHECK_FALSE(signIn({"root", "", "10.0.0.1"}));
    CHECK_FALSE(signIn({std::string("root\0x", 6), "secret", "10.0.0.1"}));
    CHECK_FALSE(signIn({"solidvnc-nobody", "wrong", "10.0.0.1"}));
}

TEST_CASE("the current user has a name and groups") {
    const Account account = currentAccount();
    CHECK_FALSE(account.name.empty());
    CHECK_FALSE(account.groups.empty());
}

// The CI job makes an account and puts its data in these variables.
TEST_CASE("an account of the computer can sign in") {
    const char* user = std::getenv("SOLIDVNC_TEST_USER");
    const char* password = std::getenv("SOLIDVNC_TEST_PASSWORD");
    if (!user || !password) {
        MESSAGE("SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD are not set. This test did nothing.");
        return;
    }
    const auto account = signIn({user, password, "10.0.0.1"});
    REQUIRE(account);
    CHECK(account->name == user);
    CHECK_FALSE(account->groups.empty());
    CHECK_FALSE(signIn({user, std::string(password) + "x", "10.0.0.1"}));
}
