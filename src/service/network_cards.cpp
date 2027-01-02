// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "network_cards.h"

#ifdef _WIN32
// Declare all functions of Windows XP. This file finds the new ones when the program operates.
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0501
#define WINVER 0x0501
#include <winsock2.h>
#include <iphlpapi.h>
#include "platform/windows.h"
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#ifdef __APPLE__
#include <net/if_dl.h>
#include <net/if_types.h>
#else
#include <netpacket/packet.h>
#include <unistd.h>
#endif
#endif

#include <algorithm>
#include <cstring>
#include <map>
#include <string>

namespace solidvnc::server {
namespace {

#ifdef _WIN32

/** Get all network cards and their networks that are in use. The function operates on Windows 98 and later. */
std::vector<NetworkCard> findCards() {
    std::vector<NetworkCard> cards;
    const auto list = findFunction<DWORD WINAPI(PIP_ADAPTER_INFO, PULONG)>("iphlpapi.dll", "GetAdaptersInfo");
    if (!list) return cards;
    ULONG size = 16 * 1024;
    std::vector<IP_ADAPTER_INFO> data;
    DWORD error = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && error == ERROR_BUFFER_OVERFLOW; ++i) {
        data.resize(size / sizeof(IP_ADAPTER_INFO) + 1);
        error = list(data.data(), &size);
    }
    if (error != ERROR_SUCCESS) return cards;
    constexpr UINT kWireless = 71;
    for (const IP_ADAPTER_INFO* item = data.data(); item; item = item->Next) {
        NetworkCard card;
        if ((item->Type != MIB_IF_TYPE_ETHERNET && item->Type != kWireless) || item->AddressLength != card.address.size()) continue;
        const unsigned long address = inet_addr(item->IpAddressList.IpAddress.String);
        // A card without a cable has the address 0.0.0.0.
        if (address == 0 || address == INADDR_NONE) continue;
        const unsigned long broadcast = address | ~inet_addr(item->IpAddressList.IpMask.String);
        std::ranges::copy_n(item->Address, std::ssize(card.address), card.address.begin());
        std::memcpy(card.broadcast.data(), &broadcast, card.broadcast.size());
        cards.push_back(card);
    }
    return cards;
}

#else

/**
 * Get the hardware address of a network card.
 * @param entry      The entry of the system with this type of address.
 * @param[out] card  Gets the address.
 * @return False for a different entry, and for a virtual card.
 */
bool readHardware(const ifaddrs& entry, NetworkCard& card) {
#ifdef __APPLE__
    if (entry.ifa_addr->sa_family != AF_LINK) return false;
    const auto& link = *reinterpret_cast<const sockaddr_dl*>(entry.ifa_addr);
    // Apple gives the names "en0", "en1" to Ethernet and Wi-Fi.
    if (link.sdl_type != IFT_ETHER || link.sdl_alen != card.address.size() || std::strncmp(entry.ifa_name, "en", 2) != 0) return false;
    std::memcpy(card.address.data(), LLADDR(&link), card.address.size());
#else
    if (entry.ifa_addr->sa_family != AF_PACKET) return false;
    const auto& link = *reinterpret_cast<const sockaddr_ll*>(entry.ifa_addr);
    // Only a card with a device of the computer has this link.
    const std::string device = std::string("/sys/class/net/") + entry.ifa_name + "/device";
    if (link.sll_halen != card.address.size() || access(device.c_str(), F_OK) != 0) return false;
    std::memcpy(card.address.data(), link.sll_addr, card.address.size());
#endif
    return true;
}

/** Get all network cards and their networks that are in use. */
std::vector<NetworkCard> findCards() {
    std::vector<NetworkCard> cards;
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) != 0) return cards;
    // The system gives the hardware address and the IPv4 address in different entries.
    std::map<std::string, NetworkCard> found;
    for (const ifaddrs* entry = first; entry; entry = entry->ifa_next) {
        NetworkCard card;
        if (entry->ifa_addr && readHardware(*entry, card)) found.emplace(entry->ifa_name, card);
    }
    for (const ifaddrs* entry = first; entry; entry = entry->ifa_next) {
        const auto position = found.find(entry->ifa_name);
        if (position == found.end() || !entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET || !entry->ifa_broadaddr ||
            (entry->ifa_flags & IFF_UP) == 0 || (entry->ifa_flags & IFF_BROADCAST) == 0) {
            continue;
        }
        NetworkCard card = position->second;
        const auto& broadcast = *reinterpret_cast<const sockaddr_in*>(entry->ifa_broadaddr);
        std::memcpy(card.broadcast.data(), &broadcast.sin_addr, card.broadcast.size());
        cards.push_back(card);
    }
    freeifaddrs(first);
    return cards;
}

#endif

}  // namespace

std::vector<NetworkCard> networkCards() {
    std::vector<NetworkCard> cards = findCards();
    std::erase_if(cards, [](const NetworkCard& card) { return card.address == NetworkCard().address; });
    if (cards.size() > kMaxNetworkCards) cards.resize(kMaxNetworkCards);
    return cards;
}

}  // namespace solidvnc::server
