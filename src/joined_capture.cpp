// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/server/joined_capture.h"

#include <algorithm>
#include <utility>

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr auto kSlice = 5ms;  ///< The time to wait for one of some monitors.

}  // namespace

void JoinedCapture::add(std::unique_ptr<MonitorSource> source, Rect area) {
    parts_.push_back({std::move(source), {}});
    desktop_.push_back(area);
    layOut();
}

void JoinedCapture::place(std::vector<Rect> areas) {
    desktop_ = std::move(areas);
    layOut();
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        if (parts_[i].picture.width() == 0) continue;
        whole_.copyPart(parts_[i].picture, areas_[i]);
        moved_ = true;
    }
}

void JoinedCapture::layOut() {
    areas_ = desktop_;
    const Rect all = joinAreas(areas_);
    whole_.resize(all.width, all.height);
    // A desktop can have parts that no monitor shows. They stay black.
    std::fill_n(whole_.row(0), static_cast<std::size_t>(all.width) * static_cast<std::size_t>(all.height), 0U);
    whole_.setMonitors(areas_);
}

void JoinedCapture::clear() {
    parts_.clear();
    desktop_.clear();
    areas_.clear();
    moved_ = false;
}

bool JoinedCapture::grab(Image& image, std::chrono::milliseconds timeout) {
    // One monitor needs no copy.
    if (parts_.size() == 1) return parts_[0].source->grab(image, timeout);
    const auto end = Clock::now() + timeout;
    bool changed = update(0ms) || moved_;
    moved_ = false;
    while (!changed && Clock::now() < end) changed = update(kSlice);
    if (changed) image = whole_;
    return changed;
}

bool JoinedCapture::update(std::chrono::milliseconds timeout) {
    bool changed = false;
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        Part& part = parts_[i];
        // After one monitor changed, do not wait for the others.
        if (!part.source->grab(part.picture, changed ? 0ms : timeout)) continue;
        whole_.copyPart(part.picture, areas_[i]);
        changed = true;
    }
    return changed;
}

Rect joinAreas(std::vector<Rect>& areas) {
    if (areas.empty()) return {};
    Rect all = areas[0];
    for (const Rect& area : areas) {
        const int right = std::max(all.x + all.width, area.x + area.width);
        const int bottom = std::max(all.y + all.height, area.y + area.height);
        all.x = std::min(all.x, area.x);
        all.y = std::min(all.y, area.y);
        all.width = right - all.x;
        all.height = bottom - all.y;
    }
    for (Rect& area : areas) {
        area.x -= all.x;
        area.y -= all.y;
    }
    return all;
}

}  // namespace solidvnc::server
