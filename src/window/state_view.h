// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "gui/style.h"

namespace solidvnc::server {

/** The state of the server, as the icon and the window show it. */
enum class Condition { Ready, Connected, Problem };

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
