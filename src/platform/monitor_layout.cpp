// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "monitor_layout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "solidvnc/server/joined_capture.h"

namespace solidvnc::server {

MonitorLayout::MonitorLayout(std::vector<MonitorPlace> monitors) : monitors_(std::move(monitors)) {
    double scale = 0;
    for (MonitorPlace& monitor : monitors_) {
        Rect& desktop = monitor.desktop;
        if (desktop.width <= 0 || desktop.height <= 0) {
            desktop.width = monitor.width;
            desktop.height = monitor.height;
        }
        if (monitor.width > 0 && desktop.width > 0) scale = std::max(scale, 1.0 * monitor.width / desktop.width);
    }
    if (scale == 0) scale = 1;
    const auto pixels = [scale](int units) { return static_cast<int>(std::lround(units * scale)); };
    for (MonitorPlace& monitor : monitors_) {
        const Rect& desktop = monitor.desktop;
        if (monitor.width <= 0 || monitor.height <= 0) {
            monitor.width = pixels(desktop.width);
            monitor.height = pixels(desktop.height);
        }
        areas_.push_back({pixels(desktop.x), pixels(desktop.y), monitor.width, monitor.height});
    }
    joinAreas(areas_);
}

MonitorLayout::Spot MonitorLayout::find(Point position) const {
    Spot result;
    auto best = std::numeric_limits<long long>::max();
    for (std::size_t i = 0; i < areas_.size(); ++i) {
        const Rect& area = areas_[i];
        if (area.width <= 0 || area.height <= 0) continue;
        const int x = std::clamp(position.x - area.x, 0, area.width - 1);
        const int y = std::clamp(position.y - area.y, 0, area.height - 1);
        const long long right = position.x - area.x - x, down = position.y - area.y - y;
        const long long distance = right * right + down * down;
        if (distance >= best) continue;
        best = distance;
        const Rect& desktop = monitors_[i].desktop;
        result = {i, 1.0 * x * desktop.width / area.width, 1.0 * y * desktop.height / area.height};
    }
    return result;
}

}  // namespace solidvnc::server
