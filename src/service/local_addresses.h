// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <vector>

namespace solidvnc::server {

/**
 * Get the network addresses of this computer, without the addresses that only
 * this computer or only one cable can use. The first address is the one that
 * the computer uses for the internet, thus the best one for a client.
 */
std::vector<std::string> localAddresses();

/**
 * Tell if an address belongs to a Tailscale network.
 * @param address  The address. Tailscale uses 100.64.0.0/10 and fd7a:115c:a1e0::/48.
 */
bool isTailscale(const std::string& address);

/**
 * Tell if a computer on the internet can use an address.
 * @param address  The address. The addresses of home networks and of the networks inside a provider are not public.
 */
bool isPublic(const std::string& address);

}  // namespace solidvnc::server
