// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <vector>

#include "solidvnc/server/image.h"

namespace solidvnc::server {

/** One monitor. The units of the desktop can be larger than pixels, if the monitor has a scale. */
struct MonitorPlace {
    Rect desktop;    ///< The position and size, in units of the desktop. A size of 0 is not known.
    int width = 0;   ///< The size of the picture in pixels, or 0 if it is not known.
    int height = 0;

    bool operator==(const MonitorPlace&) const = default;
};

/**
 * Finds the place of each monitor in one picture of the full desktop.
 *
 * Each monitor keeps its own pixels. The largest scale of all monitors sets
 * the distances, thus monitors with different scales do not cover each other.
 */
class MonitorLayout {
public:
    /** A position on one monitor, in units of the desktop. */
    struct Spot {
        std::size_t monitor = 0;
        double x = 0;
        double y = 0;
    };

    MonitorLayout() = default;

    /** @param monitors  The monitors. */
    explicit MonitorLayout(std::vector<MonitorPlace> monitors);

    /** Get the area of each monitor in the picture. */
    const std::vector<Rect>& areas() const { return areas_; }

    /** Get the monitors. Their sizes are known. */
    const std::vector<MonitorPlace>& monitors() const { return monitors_; }

    /**
     * Find a position of the picture on the monitors. There must be a monitor.
     * @param position  The position in the picture.
     * @return The nearest position that a monitor shows.
     */
    Spot find(Point position) const;

private:
    std::vector<MonitorPlace> monitors_;
    std::vector<Rect> areas_;
};

}  // namespace solidvnc::server
