// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/screen_reader.h"
#include "support/fake_platform.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;

TEST_CASE("ScreenReader uses the first method that opens") {
    FakePlatform platform;
    platform.screens = {{"dxgi", false}, {"gdi", true}};
    ScreenReader reader(platform, true);
    Image image;
    CHECK(reader.read(image, 0ms));
    CHECK(reader.method() == "gdi");
}

TEST_CASE("ScreenReader ignores DirectX if the setting is off") {
    FakePlatform platform;
    platform.screens = {{"dxgi", true}, {"gdi", true}};
    ScreenReader reader(platform, false);
    Image image;
    CHECK(reader.read(image, 0ms));
    CHECK(reader.method() == "gdi");
}

TEST_CASE("ScreenReader opens a method again after the desktop changed") {
    FakePlatform platform;
    platform.screens = {{"dxgi", true}, {"gdi", true}};
    ScreenReader reader(platform, true);
    Image image;
    CHECK(reader.read(image, 0ms));
    platform.failNextGrabs = 1;
    CHECK_FALSE(reader.read(image, 0ms));
    CHECK(reader.read(image, 0ms));
    CHECK(reader.method() == "dxgi");
}

TEST_CASE("ScreenReader leaves a method that opens but gives no picture") {
    FakePlatform platform;
    platform.screens = {{"dxgi", true}, {"gdi", true}};
    ScreenReader reader(platform, true);
    Image image;
    platform.failNextGrabs = 1;
    CHECK_FALSE(reader.read(image, 0ms));
    CHECK(reader.read(image, 0ms));
    CHECK(reader.method() == "gdi");
}

TEST_CASE("ScreenReader tells the causes if no method operates") {
    FakePlatform platform;
    platform.screens = {{"dxgi", false}};
    ScreenReader reader(platform, true);
    Image image;
    CHECK_THROWS_WITH_AS(reader.read(image, 0ms), doctest::Contains("dxgi: closed"), NotAvailable);
    platform.screens[0].opens = true;
    CHECK(reader.read(image, 0ms));
}
