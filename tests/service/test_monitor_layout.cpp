// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "platform/monitor_layout.h"

using namespace solidvnc::server;

TEST_CASE("MonitorLayout uses the pixels of each monitor") {
    // The first monitor has a scale of 2, and the second one is on its left side.
    const MonitorLayout layout({{{0, 0, 960, 540}, 1920, 1080}, {{-1280, 0, 1280, 720}, 1280, 720}});
    CHECK(layout.areas() == std::vector<Rect>{{2560, 0, 1920, 1080}, {0, 0, 1280, 720}});

    MonitorLayout::Spot spot = layout.find({2660, 50});
    CHECK(spot.monitor == 0);
    CHECK(spot.x == doctest::Approx(50));
    CHECK(spot.y == doctest::Approx(25));
    spot = layout.find({100, 50});
    CHECK(spot.monitor == 1);
    CHECK(spot.x == doctest::Approx(100));
}

TEST_CASE("MonitorLayout finds the nearest monitor for a position that no monitor shows") {
    const MonitorLayout layout({{{0, 0, 100, 100}, 100, 100}, {{100, 0, 50, 50}, 50, 50}});
    const MonitorLayout::Spot spot = layout.find({140, 60});
    CHECK(spot.monitor == 1);
    CHECK(spot.x == doctest::Approx(40));
    CHECK(spot.y == doctest::Approx(49));
}

TEST_CASE("MonitorLayout accepts monitors that do not tell all of their sizes") {
    CHECK(MonitorLayout({{{0, 0, 0, 0}, 640, 480}}).find({20, 10}).x == doctest::Approx(20));
    CHECK(MonitorLayout({{{0, 0, 640, 480}, 0, 0}}).areas() == std::vector<Rect>{{0, 0, 640, 480}});
    CHECK(MonitorLayout({{{0, 0, 0, 0}, 0, 0}}).find({20, 10}).x == 0);
}
