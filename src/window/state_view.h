// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "gui/style.h"
#include "viewer/vector_shape.h"

namespace solidvnc::server {

/** The state of the server, as the icon and the window show it. */
enum class Condition { Ready, Connected, Problem };

/**
 * Get the color of a state.
 * @param condition  The state.
 */
Pixel conditionColor(Condition condition);

/**
 * Draw the monitor of the logo with its white letter.
 * @param target  The picture.
 * @param side    The width and the height in pixels.
 * @param origin  The position of the top left corner.
 * @param color   The color of the monitor.
 */
void drawMonitor(Framebuffer& target, int side, viewer::VectorPoint origin, Pixel color);

/** Shows the state with a small monitor in the color of the state. Use it for a static control in the band. */
class StateView : public CStatic {
public:
    /**
     * Change the state.
     * @param condition  The state.
     * @param text       The text at the left side of the monitor.
     */
    void show(Condition condition, const CString& text);

protected:
    afx_msg void OnPaint();
    DECLARE_MESSAGE_MAP()

private:
    Condition condition_ = Condition::Problem;
};

}  // namespace solidvnc::server
