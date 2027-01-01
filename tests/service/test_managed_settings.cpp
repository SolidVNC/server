// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/managed_settings.h"

using namespace solidvnc::server;
using solidvnc::policy::Policy;

TEST_CASE("a policy has priority over the settings of the computer") {
    ServerSettings settings;
    settings.port = 5901;
    settings.idleMinutes = 15;
    settings = withPolicy(settings, Policy::parse("port = 6000\nencryption = require-256\nvideo = off"));
    CHECK(settings.port == 6000);
    CHECK(settings.encryption == Encryption::Require256);
    CHECK_FALSE(settings.video);
    CHECK(settings.idleMinutes == 15);
}

TEST_CASE("a policy that is not correct stops the server") {
    for (const char* text : {"colour = red", "port = 70000", "permissions = alice", "gateway-key = a key"}) {
        CAPTURE(text);
        CHECK_THROWS_WITH_AS(withPolicy({}, Policy::parse(text)), doctest::Contains("The policy of your organization"),
                             SettingError);
    }
}

TEST_CASE("the editor of the administrator has all settings that are not secret") {
    const solidvnc::policy::Template files = makePolicyTemplate();
    for (const SettingInfo& info : settingTable()) {
        CAPTURE(info.name);
        const bool there = files.admx.find("valueName=\"" + std::string(info.name) + "\"") != std::string::npos;
        CHECK(there == !info.secret);
    }
    CHECK(files.admx.find("<string>when-logged-on</string>") != std::string::npos);
    CHECK(files.admx.find("minValue=\"5\" maxValue=\"600\"") != std::string::npos);
    CHECK(files.admx.find("<enabledValue><string>on</string>") != std::string::npos);
}

TEST_CASE("the server uses new policies only after two equal tests") {
    Policy now = Policy::parse("port = 6000");
    bool damaged = false;
    PolicyWatch watch(now, [&] {
        if (damaged) throw solidvnc::policy::PolicyError("damaged");
        return now;
    });
    CHECK_FALSE(watch.changed());
    // Windows removes the policies for a moment.
    const Policy before = now;
    now = {};
    CHECK_FALSE(watch.changed());
    now = before;
    CHECK_FALSE(watch.changed());
    CHECK_FALSE(watch.changed());
    SUBCASE("a new value") { now = Policy::parse("port = 6001"); }
    SUBCASE("no policies") { now = {}; }
    SUBCASE("an error") { damaged = true; }
    CHECK_FALSE(watch.changed());
    CHECK(watch.changed());
}
