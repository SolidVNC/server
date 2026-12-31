// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/server/image.h"

#include <algorithm>

namespace solidvnc::server {

void Image::copyFrom(const void* data, std::ptrdiff_t stride, int width, int height,
                     bool redFirst) {
    resize(width, height);
    auto source = static_cast<const unsigned char*>(data);
    const int red = redFirst ? 0 : 2;
    for (int y = 0; y < height; ++y, source += stride) {
        std::uint32_t* target = row(y);
        for (int x = 0; x < width; ++x) {
            const unsigned char* pixel = source + x * 4;
            target[x] = static_cast<std::uint32_t>(pixel[red] << 16 | pixel[1] << 8 | pixel[2 - red]);
        }
    }
}

void Image::copyPart(const Image& picture, const Rect& area) {
    const int width = std::min({picture.width(), area.width, width_ - area.x});
    const int height = std::min({picture.height(), area.height, height_ - area.y});
    for (int y = 0; y < height; ++y) std::copy_n(picture.row(y), std::max(width, 0), row(area.y + y) + area.x);
}

std::uint32_t Image::at(Point point) const {
    if (point.x < 0 || point.y < 0 || point.x >= width_ || point.y >= height_) return 0;
    return row(point.y)[point.x];
}

bool Image::isUniform() const {
    return std::all_of(pixels_.begin(), pixels_.end(),
                       [this](std::uint32_t pixel) { return pixel == pixels_.front(); });
}

}  // namespace solidvnc::server
