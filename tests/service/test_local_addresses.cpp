// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/address_rules.h"
#include "service/local_addresses.h"

using namespace solidvnc::server;

TEST_CASE("the addresses of this computer are correct and not only local") {
    for (const std::string& address : localAddresses()) {
        CAPTURE(address);
        CHECK(IpAddress::parse(address));
        CHECK(address != "127.0.0.1");
        CHECK(address != "::1");
        CHECK(address.rfind("fe80:", 0) != 0);
    }
}

TEST_CASE("the addresses of Tailscale") {
    for (const char* address : {"100.64.0.1", "100.127.255.254", "fd7a:115c:a1e0::1"}) CHECK(isTailscale(address));
    for (const char* address : {"100.63.0.1", "100.128.0.1", "10.64.0.1", "fd7a:115c:a1e1::1", ""}) {
        CHECK_FALSE(isTailscale(address));
    }
}
