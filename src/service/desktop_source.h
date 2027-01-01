// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "access_list.h"
#include "settings.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Gives each user an own desktop, which no monitor shows. */
class DesktopSource {
public:
    virtual ~DesktopSource() = default;

    /**
     * Go to the desktop of a user. If the user has none, a new one starts. The function must not wait for it.
     * @param account   The user.
     * @param settings  The settings, for example the size.
     * @param problem   Receives a problem that no function can report. All threads can call it.
     * @return The desktop as a computer. It continues after the end of this object, until the user logs off.
     * @throws NotAvailable  This user cannot have a desktop.
     */
    virtual std::unique_ptr<Platform> open(const Account& account, const ServerSettings& settings,
                                           std::function<void(const std::string&)> problem) = 0;

    /** End all desktops. Programs with unsaved work do not stop this. */
    virtual void closeAll() = 0;
};

}  // namespace solidvnc::server
