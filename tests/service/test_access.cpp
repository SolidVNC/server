// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/access_list.h"
#include "service/address_rules.h"
#include "service/settings.h"
#include "service/sign_in_guard.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;

TEST_CASE("IpAddress reads all forms of an address") {
    CHECK(IpAddress::parse("192.168.1.20")->isV4());
    CHECK(*IpAddress::parse("::ffff:10.0.0.1") == *IpAddress::parse("10.0.0.1"));
    CHECK(*IpAddress::parse("::ffff:a00:1") == *IpAddress::parse("10.0.0.1"));
    CHECK(*IpAddress::parse("fe80::1%eth0") == *IpAddress::parse("fe80:0:0:0:0:0:0:1"));
    CHECK(*IpAddress::parse("::") == *IpAddress::parse("0:0:0:0:0:0:0:0"));
    CHECK_FALSE(IpAddress::parse("::1")->isV4());
}

TEST_CASE("IpAddress refuses a text that is not an address") {
    for (const char* text : {"", ":", ":::", "1.2.3", "1.2.3.4.5", "1.2.3.256", "010.0.0.1", "1.2.3.-4", "1::2::3",
                             "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "12345::", "g::", "1.2.3.4::", "office-pc"}) {
        CAPTURE(text);
        CHECK_FALSE(IpAddress::parse(text));
    }
}

TEST_CASE("AddressRules uses the first rule that agrees") {
    const AddressRules rules("-192.168.1.13, +192.168.0.0/16, +2001:db8::/32");
    CHECK(rules.permits("192.168.7.7"));
    CHECK_FALSE(rules.permits("192.168.1.13"));
    CHECK_FALSE(rules.permits("::ffff:192.168.1.13"));
    CHECK(rules.permits("2001:db8:1::5"));
    CHECK_FALSE(rules.permits("8.8.8.8"));
    CHECK_FALSE(rules.permits("not-an-address"));
}

TEST_CASE("AddressRules has clear results at the limits") {
    CHECK(AddressRules("").permits("8.8.8.8"));
    CHECK(AddressRules("-10.0.0.1, +*").permits("::1"));
    CHECK_FALSE(AddressRules("-10.0.0.1").permits("10.0.0.2"));
    CHECK(AddressRules("+0.0.0.0/0").permits("1.2.3.4"));
    CHECK_FALSE(AddressRules("+0.0.0.0/0").permits("::1"));
    CHECK(AddressRules("+10.0.0.128/25").permits("10.0.0.129"));
    CHECK_FALSE(AddressRules("+10.0.0.128/25").permits("10.0.0.127"));
    for (const char* text : {"10.0.0.1", "+", "+10.0.0.0/33", "+::/129", "+10.0.0.1,", "+10.0.0.0/", "+pc"}) {
        CAPTURE(text);
        CHECK_THROWS_AS(AddressRules{text}, SettingError);
    }
}

TEST_CASE("AccessList prefers the user, then the groups, then everyone") {
    const AccessList list("alice:view, @staff:view, @helpers:view+mouse, @admins:admin, *:none");
    CHECK(list.find({"alice", {"admins"}}) == Permission::View);
    CHECK(list.find({"bob", {"staff", "helpers"}}) == (Permission::View | Permission::Mouse));
    CHECK(list.find({"carol", {"admins"}}) == Permission::Administrator);
    CHECK(list.find({"dave", {}}) == Permission::None);
    CHECK(AccessList("").empty());
    CHECK(AccessList("").find({"alice", {}}) == Permission::None);
}

TEST_CASE("AccessList gives nothing to a user who cannot see the screen") {
    CHECK(AccessList("alice:keyboard").find({"alice", {}}) == Permission::None);
}

TEST_CASE("the text for the permissions keeps each entry") {
    const std::string text = "alice:admin, @helpers:view, DOMAIN\\bob:view+mouse, carol:normal, eve:none, *:view+keyboard+skip-approval";
    CHECK(formatAccess(parseAccess(text)) == "alice:admin, @helpers:view, DOMAIN\\bob:view+mouse, carol:normal, eve:none, "
                                             "*:view+keyboard+skip-approval");
    CHECK(formatAccess({}).empty());
}

TEST_CASE("AccessList refuses an incorrect entry") {
    for (const char* text : {"alice", "alice:", ":view", "@:view", "alice:all", "alice:view+", "alice:view,"}) {
        CAPTURE(text);
        CHECK_THROWS_AS(AccessList{text}, SettingError);
    }
}

TEST_CASE("SignInGuard makes each more attempt slower") {
    SignInGuard guard({.freeFailures = 3, .firstWait = 10s, .longestWait = 60s, .addresses = 10});
    auto now = SignInGuard::Clock::time_point{} + 1h;
    for (int i = 0; i < 3; ++i) CHECK(guard.begin("10.0.0.1", now));
    CHECK_FALSE(guard.begin("10.0.0.1", now + 9s));
    CHECK(guard.begin("10.0.0.2", now));
    now += 10s;
    CHECK(guard.begin("10.0.0.1", now));
    CHECK_FALSE(guard.begin("10.0.0.1", now + 19s));
    CHECK(guard.begin("10.0.0.1", now + 20s));
    // After a long time, the address starts again.
    now += 1h;
    for (int i = 0; i < 3; ++i) CHECK(guard.begin("10.0.0.1", now));
}

TEST_CASE("SignInGuard forgets the failures after a correct password") {
    SignInGuard guard({.freeFailures = 2, .firstWait = 10s, .longestWait = 60s, .addresses = 10});
    const auto now = SignInGuard::Clock::time_point{} + 1h;
    CHECK(guard.begin("10.0.0.1", now));
    guard.succeeded("10.0.0.1");
    CHECK(guard.begin("10.0.0.1", now));
    CHECK(guard.begin("10.0.0.1", now));
    CHECK_FALSE(guard.begin("10.0.0.1", now));
}

TEST_CASE("SignInGuard sees one IPv6 network as one computer") {
    SignInGuard guard({.freeFailures = 2, .firstWait = 10s, .longestWait = 60s, .addresses = 10});
    const auto now = SignInGuard::Clock::time_point{} + 1h;
    CHECK(guard.begin("2001:db8::1", now));
    CHECK(guard.begin("2001:db8::2", now));
    CHECK_FALSE(guard.begin("2001:db8::3", now));
    CHECK(guard.begin("2001:db8:0:1::3", now));
}
