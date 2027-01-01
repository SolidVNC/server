// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>

#include "solidvnc/server/joined_capture.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;

namespace {

/** A monitor with one color. It gives a picture each time the test selects a color. */
struct Screen {
    int width;
    int height;
    std::uint32_t color;
    bool fresh = true;
};

/** Reads one of these monitors. */
class Source : public MonitorSource {
public:
    /** @param screen  The monitor. */
    explicit Source(Screen& screen) : screen_(screen) {}

    bool grab(Image& image, std::chrono::milliseconds) override {
        if (!std::exchange(screen_.fresh, false)) return false;
        image.resize(screen_.width, screen_.height);
        std::fill_n(image.row(0), screen_.width * screen_.height, screen_.color);
        return true;
    }

private:
    Screen& screen_;
};

/** Joins the monitors of a test. */
class Desktop : public JoinedCapture {
public:
    Desktop() : JoinedCapture("test") {}
    using JoinedCapture::add;
    using JoinedCapture::clear;
    void open() override {}
};

}  // namespace

TEST_CASE("the pictures of two monitors become one picture") {
    Screen main{4, 3, 0x111111};
    Screen left{2, 2, 0x222222};
    Desktop desktop;
    desktop.add(std::make_unique<Source>(main), {0, 0, 4, 3});
    desktop.add(std::make_unique<Source>(left), {-2, 1, 2, 2});
    Image image;
    REQUIRE(desktop.grab(image, 1ms));
    CHECK(image.width() == 6);
    CHECK(image.height() == 3);
    CHECK(image.monitors() == std::vector<Rect>{{2, 0, 4, 3}, {0, 1, 2, 2}});
    CHECK(image.at({2, 0}) == 0x111111);
    CHECK(image.at({1, 2}) == 0x222222);
    CHECK(image.at({0, 0}) == 0);  // No monitor shows this point.
    CHECK_FALSE(desktop.grab(image, 1ms));

    left.color = 0x333333;
    left.fresh = true;
    REQUIRE(desktop.grab(image, 1ms));
    CHECK(image.at({0, 1}) == 0x333333);
    CHECK(image.at({5, 2}) == 0x111111);
}

TEST_CASE("one monitor gives its picture directly") {
    Screen main{4, 3, 0x111111};
    Desktop desktop;
    desktop.add(std::make_unique<Source>(main), {10, 10, 4, 3});
    Image image;
    REQUIRE(desktop.grab(image, 1ms));
    CHECK(image.width() == 4);
    CHECK(image.monitors().empty());
}

TEST_CASE("a picture with a wrong size does not go out of its part") {
    Screen big{9, 9, 0x111111};
    Screen small{1, 1, 0x222222};
    Desktop desktop;
    desktop.add(std::make_unique<Source>(big), {0, 0, 2, 2});
    desktop.add(std::make_unique<Source>(small), {2, 0, 2, 2});
    Image image;
    REQUIRE(desktop.grab(image, 1ms));
    CHECK(image.at({1, 1}) == 0x111111);
    CHECK(image.at({2, 0}) == 0x222222);
    CHECK(image.at({3, 1}) == 0);
}
