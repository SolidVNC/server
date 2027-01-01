// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

#include "solidvnc/server/image.h"

namespace solidvnc::server {

/**
 * The shape of the mouse pointer. The picture of the screen does not contain
 * the pointer, thus each client draws it.
 */
struct PointerShape {
    int width = 0;   ///< 0 if the pointer is not visible.
    int height = 0;
    Point hotspot;   ///< The point of the shape that selects.
    std::vector<std::uint32_t> pixels;  ///< 0xAARRGGBB values. AA is 0 or 255.

    bool operator==(const PointerShape&) const = default;
};

/**
 * Remove the partial transparency of a pixel, because the clients cannot show it.
 * @param pixel  The pixel 0xAARRGGBB. The colors are already multiplied by AA.
 * @return The pixel with AA 0 or 255, and with its initial colors.
 */
std::uint32_t solidPixel(std::uint32_t pixel);

/**
 * Make a shape from the two pictures that old systems use.
 *
 * Where the mask is white, the color changes the screen: black keeps it, and
 * other colors invert it. A client cannot invert, thus these pixels become
 * black with a white edge.
 * @param width    The width in pixels.
 * @param height   The height in pixels.
 * @param hotspot  The point that selects.
 * @param mask     The mask. Black is 0, and other values are white.
 * @param colors   The colors, in the format 0x00RRGGBB.
 */
PointerShape shapeFromMask(int width, int height, Point hotspot, const std::vector<std::uint32_t>& mask,
                           const std::vector<std::uint32_t>& colors);

/** Finds changes to the shape of the pointer. Only one thread can use an object of this class. */
class PointerWatch {
public:
    static constexpr int kMaxSide = 512;  ///< A larger shape has no effect.

    virtual ~PointerWatch() = default;

    /**
     * Look for a new shape. The function does not wait.
     * @return The shape, if it is not the same as at the last call. The first call gives the current shape.
     */
    std::optional<PointerShape> take();

protected:
    /** Read the shape. The result can be empty if there is no change or no information. */
    virtual std::optional<PointerShape> read() = 0;

private:
    std::optional<PointerShape> last_;
};

/** Keeps the newest shape that a different thread supplies. */
class PointerStore {
public:
    /**
     * Keep a shape.
     * @param shape  The shape.
     */
    void set(PointerShape shape);

    /**
     * Get the shape, if it is new.
     * @param version  The version that the caller has. The function changes it.
     */
    std::optional<PointerShape> get(unsigned& version) const;

private:
    mutable std::mutex mutex_;  ///< Protects the values below.
    PointerShape shape_;
    unsigned version_ = 0;
};

}  // namespace solidvnc::server
