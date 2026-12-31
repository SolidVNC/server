// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "solidvnc/server/pointer_shape.h"

using namespace solidvnc::server;

namespace {

constexpr std::uint32_t kBlack = 0xFF000000, kWhite = 0xFFFFFFFF;

/** Tells the shapes of a test. */
class ListWatch : public PointerWatch {
public:
    std::optional<PointerShape> next;

protected:
    std::optional<PointerShape> read() override { return next; }
};

}  // namespace

TEST_CASE("a pixel becomes solid or transparent, and gets its initial colors") {
    CHECK(solidPixel(0xFF123456) == 0xFF123456);
    CHECK(solidPixel(0x7F7F7F7F) == 0);
    CHECK(solidPixel(0x80804000) == 0xFFFF8000);
    CHECK(solidPixel(0) == 0);
}

TEST_CASE("a mask gives visible, transparent and inverted pixels") {
    // The last row inverts one pixel, and its neighbors become white.
    const std::vector<std::uint32_t> mask{0,        0xFFFFFF, 0xFFFFFF, 0xFFFFFF,  //
                                          0,        0xFFFFFF, 0xFFFFFF, 0xFFFFFF,  //
                                          0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
    const std::vector<std::uint32_t> colors{0x102030, 0, 0, 0,  //
                                            0,        0, 0, 0,  //
                                            0,        0, 0, 0xFFFFFF};
    const PointerShape shape = shapeFromMask(4, 3, {1, 2}, mask, colors);
    CHECK(shape.pixels == std::vector<std::uint32_t>{0xFF102030, 0, 0, 0,       //
                                                     kBlack, 0, kWhite, kWhite,  //
                                                     0, 0, kWhite, kBlack});
    CHECK(shape.hotspot == Point{1, 2});
}

TEST_CASE("the watch tells only the changes, and hides an empty shape") {
    ListWatch watch;
    CHECK_FALSE(watch.take());
    watch.next = PointerShape{1, 1, {}, {kWhite}};
    CHECK(watch.take() == watch.next);
    CHECK_FALSE(watch.take());
    watch.next = PointerShape{2, 1, {}, {0, 0x00FFFFFF}};
    CHECK(watch.take() == PointerShape{});
    watch.next = PointerShape{PointerWatch::kMaxSide + 1, 1, {}, std::vector<std::uint32_t>(PointerWatch::kMaxSide + 1, kWhite)};
    CHECK_FALSE(watch.take());
}

TEST_CASE("the store gives each version one time") {
    PointerStore store;
    unsigned version = 0;
    CHECK_FALSE(store.get(version));
    store.set({1, 1, {}, {kBlack}});
    REQUIRE(store.get(version));
    CHECK_FALSE(store.get(version));
    unsigned other = 0;
    CHECK(store.get(other));
}
