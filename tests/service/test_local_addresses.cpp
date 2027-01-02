// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/address_rules.h"
#include "service/local_addresses.h"
#include "service/network_cards.h"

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

TEST_CASE("the network cards have a hardware address and a network") {
    // A virtual computer can have no card.
    for (const solidvnc::NetworkCard& card : networkCards()) {
        MESSAGE(formatNetworkCard(card));
        CHECK(card.address != solidvnc::NetworkCard().address);
        CHECK(card.broadcast[0] != 0);
        CHECK(card.broadcast[0] != 127);
    }
}

TEST_CASE("the addresses that the internet can use") {
    for (const char* address : {"8.8.8.8", "172.32.0.1", "100.128.0.1", "2001:db8::1"}) CHECK(isPublic(address));
    for (const char* address : {"0.0.0.0", "10.1.2.3", "172.16.0.1", "172.31.255.1", "192.168.1.1", "100.64.0.1", "127.0.0.1",
                                "169.254.1.1", "224.0.0.1", "fe80::1", "fd00::1", "router", ""}) {
        CAPTURE(address);
        CHECK_FALSE(isPublic(address));
    }
}

TEST_CASE("the addresses of Tailscale") {
    for (const char* address : {"100.64.0.1", "100.127.255.254", "fd7a:115c:a1e0::1"}) CHECK(isTailscale(address));
    for (const char* address : {"100.63.0.1", "100.128.0.1", "10.64.0.1", "fd7a:115c:a1e1::1", ""}) {
        CHECK_FALSE(isTailscale(address));
    }
}
