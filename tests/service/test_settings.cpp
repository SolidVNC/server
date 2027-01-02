// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/settings.h"

using namespace solidvnc::server;

TEST_CASE("the settings file keeps each setting") {
    ServerSettings settings;
    settings.port = 5901;
    settings.encryption = Encryption::Require256;
    settings.addresses = "+192.168.0.0/16, -*";
    settings.permissions = "alice:admin, @helpers:view";
    settings.blankScreen = settings.blockLocalInput = true;
    settings.notify = settings.directX = false;
    settings.approval = Approval::WhenLoggedOn;
    settings.approvalSeconds = 60;
    settings.idleMinutes = 15;
    settings.removeBackground = settings.disableEffects = true;
    settings.lastUser = LastUserAction::LogOff;
    settings.ownDesktop = true;
    settings.desktopSize = "1920x1080";
    settings.desktopCommand = "exec startxfce4";
    settings.gateway = "gateway.example.com::5991";
    settings.gatewayKey = "a key";
    settings.gatewaySignature = "AB:CD";
    CHECK(parseSettings(formatSettings(settings)) == settings);
    CHECK(parseSettings(formatSettings({})) == ServerSettings{});
}

TEST_CASE("the settings file permits comments and spaces") {
    const ServerSettings settings = parseSettings("\r\n# a comment\r\n  port=6000\r\n\tlast-user =  lock  \r\n");
    CHECK(settings.port == 6000);
    CHECK(settings.lastUser == LastUserAction::Lock);
}

TEST_CASE("a value has no spaces at its two ends, also before a restart") {
    ServerSettings settings;
    setSetting(settings, "gateway", " gateway.example.com ");
    CHECK(settings.gateway == "gateway.example.com");
}

TEST_CASE("an incorrect line stops the server") {
    for (const char* line : {"port", "port=", "port=0", "port=65536", "port=59x", "colour=red", "notify=yes",
                             "approval=sometimes", "addresses=192.168.0.0/16", "permissions=alice"}) {
        CAPTURE(line);
        CHECK_THROWS_WITH_AS(parseSettings("\n" + std::string(line)),
                             doctest::Contains("Line 2:"), SettingError);
    }
}

TEST_CASE("the size of a desktop has limits") {
    CHECK(parseDesktopSize("1920x1080").width == 1920);
    CHECK(parseDesktopSize("1920x1080").height == 1080);
    for (const char* text : {"", "1920", "1920x", "x1080", "319x480", "8193x480", "1920x1080x24", "1920 x 1080", "-640x480"}) {
        CAPTURE(text);
        CHECK_THROWS_AS(parseSettings("desktop-size=" + std::string(text)), SettingError);
    }
}

TEST_CASE("the gateway has a usual port") {
    CHECK(parseGateway("gateway.example.com").host == "gateway.example.com");
    CHECK(parseGateway("gateway.example.com").port == 5990);
    CHECK(parseGateway("192.0.2.1::443").port == 443);
    CHECK_THROWS_AS(parseSettings("gateway=host::70000"), SettingError);
}

TEST_CASE("a value cannot add a second setting") {
    ServerSettings settings;
    CHECK_THROWS_AS(setSetting(settings, "permissions", "alice:view\nencryption = optional"), SettingError);
    CHECK(settings == ServerSettings{});
}
