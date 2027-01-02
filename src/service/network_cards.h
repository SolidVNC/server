// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <vector>

#include "solidvnc/base/wake.h"

namespace solidvnc::server {

/**
 * Get the network cards that are in use. A client keeps them, to start this
 * computer when it sleeps. Virtual cards, for example of a VPN, are not in the
 * list, because they cannot start a computer.
 */
std::vector<NetworkCard> networkCards();

}  // namespace solidvnc::server
