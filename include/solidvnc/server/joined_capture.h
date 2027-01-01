// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <vector>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Reads the picture of one monitor. */
class MonitorSource {
public:
    virtual ~MonitorSource() = default;

    /**
     * Read the monitor. The exceptions are the same as in ScreenCapture::grab().
     * @param image    Gets the picture of this monitor.
     * @param timeout  The maximum time to wait for a change.
     * @return False if the monitor did not change.
     */
    virtual bool grab(Image& image, std::chrono::milliseconds timeout) = 0;
};

/** Joins the pictures of all monitors to one picture. A derived class supplies the monitors. */
class JoinedCapture : public ScreenCapture {
public:
    using ScreenCapture::ScreenCapture;

    bool grab(Image& image, std::chrono::milliseconds timeout) override;

protected:
    /**
     * Add a monitor.
     * @param source  The monitor.
     * @param area    Its position on the desktop. The numbers can be negative.
     */
    void add(std::unique_ptr<MonitorSource> source, Rect area);

    /**
     * Change the positions or the sizes of the monitors.
     * @param areas  The new area of each monitor, in the sequence of add().
     */
    void place(std::vector<Rect> areas);

    /** Remove all monitors. */
    void clear();

private:
    /** Make the full picture for the positions. */
    void layOut();

    /** One monitor and its last picture. */
    struct Part {
        std::unique_ptr<MonitorSource> source;
        Image picture;
    };

    /**
     * Copy the monitors that changed into the full picture.
     * @param timeout  The maximum time to wait for each of them.
     * @return False if no monitor changed.
     */
    bool update(std::chrono::milliseconds timeout);

    std::vector<Part> parts_;
    std::vector<Rect> desktop_;  ///< The positions from add() or place().
    std::vector<Rect> areas_;    ///< The positions in the full picture.
    Image whole_;
    bool moved_ = false;  ///< The positions changed after the last picture.
};

/**
 * Move areas so that the top left corner of all areas together is at 0, 0.
 * @param areas  The areas.
 * @return The smallest area with all of them, before the change.
 */
Rect joinAreas(std::vector<Rect>& areas);

}  // namespace solidvnc::server
