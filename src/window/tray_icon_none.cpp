// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/tray_icon.h"

namespace solidvnc::server {

TrayIcon::~TrayIcon() = default;

bool TrayIcon::show(Condition, const std::string&) { return false; }

void TrayIcon::tell(const std::string&) {}

}  // namespace solidvnc::server
