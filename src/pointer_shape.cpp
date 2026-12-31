// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/server/pointer_shape.h"

#include <algorithm>
#include <utility>

namespace solidvnc::server {
namespace {

constexpr std::uint32_t kSolid = 0xFF000000;
constexpr std::uint32_t kBlack = kSolid;
constexpr std::uint32_t kWhite = 0xFFFFFFFF;

}  // namespace

std::uint32_t solidPixel(std::uint32_t pixel) {
    const std::uint32_t alpha = pixel >> 24;
    if (alpha < 128) return 0;
    const auto channel = [&](int shift) {
        return std::min<std::uint32_t>(((pixel >> shift & 255) * 255 + alpha / 2) / alpha, 255) << shift;
    };
    return kSolid | channel(16) | channel(8) | channel(0);
}

PointerShape shapeFromMask(int width, int height, Point hotspot, const std::vector<std::uint32_t>& mask,
                           const std::vector<std::uint32_t>& colors) {
    PointerShape shape{width, height, hotspot, {}};
    shape.pixels.resize(mask.size());
    const auto color = [&](std::size_t i) { return colors[i] & 0xFFFFFF; };
    const auto isInverted = [&](std::size_t i) { return mask[i] != 0 && color(i) != 0; };
    const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * width + x; };

    // Tell if one of the pixels around a position inverts the screen.
    const auto isEdge = [&](int x, int y) {
        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, height - 1); ++v) {
            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, width - 1); ++u) {
                if (isInverted(index(u, v))) return true;
            }
        }
        return false;
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t i = index(x, y);
            shape.pixels[i] = mask[i] == 0 ? kSolid | color(i) : isInverted(i) ? kBlack : isEdge(x, y) ? kWhite : 0;
        }
    }
    return shape;
}

std::optional<PointerShape> PointerWatch::take() {
    auto shape = read();
    if (!shape || shape->width > kMaxSide || shape->height > kMaxSide) return std::nullopt;
    // Some programs hide the pointer with a shape that is fully transparent.
    if (std::ranges::all_of(shape->pixels, [](std::uint32_t pixel) { return pixel >> 24 == 0; })) shape = PointerShape{};
    if (last_ == shape) return std::nullopt;
    last_ = shape;
    return shape;
}

void PointerStore::set(PointerShape shape) {
    const std::scoped_lock lock(mutex_);
    shape_ = std::move(shape);
    ++version_;
}

std::optional<PointerShape> PointerStore::get(unsigned& version) const {
    const std::scoped_lock lock(mutex_);
    if (std::exchange(version, version_) == version_) return std::nullopt;
    return shape_;
}

}  // namespace solidvnc::server
