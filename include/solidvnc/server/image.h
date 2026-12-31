// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace solidvnc::server {

/** A position on the screen, in pixels from the top left corner. */
struct Point {
    int x = 0;
    int y = 0;

    bool operator==(const Point&) const = default;
};

/** A rectangle on the screen, in pixels. */
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    /**
     * Get a position in the rectangle.
     * @param across  The distance from the left side, in percent.
     * @param down    The distance from the top, in percent.
     */
    Point at(int across, int down) const {
        return {x + width * across / 100, y + height * down / 100};
    }
};

/** A picture with 32 bits for each pixel, in the format 0x00RRGGBB. */
class Image {
public:
    /**
     * Change the dimensions of the picture. The contents are then not defined.
     * @param width   The width in pixels.
     * @param height  The height in pixels.
     */
    void resize(int width, int height) {
        width_ = width;
        height_ = height;
        pixels_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    }

    /**
     * Copy a picture that has 4 bytes for each pixel.
     * @param data      The first row. The bytes of a pixel are B, G, R and X.
     * @param stride    The distance between two rows, in bytes.
     * @param width     The width in pixels.
     * @param height    The height in pixels.
     * @param redFirst  True if the bytes of a pixel are R, G, B and X.
     */
    void copyFrom(const void* data, std::ptrdiff_t stride, int width, int height,
                  bool redFirst = false);

    int width() const { return width_; }
    int height() const { return height_; }
    std::uint32_t* row(int y) { return pixels_.data() + static_cast<std::ptrdiff_t>(y) * width_; }
    const std::uint32_t* row(int y) const {
        return pixels_.data() + static_cast<std::ptrdiff_t>(y) * width_;
    }

    /**
     * Get the color of one pixel, or black for a position out of the picture.
     * @param point  The position.
     */
    std::uint32_t at(Point point) const;

    /** Tell if all of the pixels have the same color. */
    bool isUniform() const;

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<std::uint32_t> pixels_;
};

}  // namespace solidvnc::server
