// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "local_addresses.h"

#ifdef _WIN32
// Declare all functions of Windows XP. This file finds the new ones when the program operates.
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0501
#define WINVER 0x0501
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "platform/windows.h"
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cstring>
#include <optional>

#include "address_rules.h"

namespace solidvnc::server {
namespace {

#ifdef _WIN32
/** Closes a socket. */
int close(SOCKET socket) { return closesocket(socket); }
constexpr SOCKET kNoSocket = INVALID_SOCKET;
#else
constexpr int kNoSocket = -1;
#endif

/**
 * Tell if an address is in a network.
 * @param address  The address.
 * @param network  The first address of the network.
 * @param bits     The number of bits, as for an IPv6 address.
 */
bool isIn(const IpAddress& address, const char* network, int bits) {
    return address.samePrefix(*IpAddress::parse(network), bits);
}

/**
 * Tell if a different computer can use an address.
 * @param address  The address.
 */
bool isUseful(const IpAddress& address) {
    if (address.isV4()) return !isIn(address, "127.0.0.0", 104) && !isIn(address, "169.254.0.0", 112);
    return address != *IpAddress::parse("::1") && !isIn(address, "fe80::", 10);
}

/**
 * Change an address to text.
 * @param address  The address.
 * @return The text, or an empty text for a different type of network.
 */
std::string toText(const sockaddr* address) {
    if (address->sa_family == AF_INET) return inet_ntoa(reinterpret_cast<const sockaddr_in*>(address)->sin_addr);
    if (address->sa_family != AF_INET6) return {};
    char text[INET6_ADDRSTRLEN + 16] = {};
#ifdef _WIN32
    sockaddr_in6 plain{};
    plain.sin6_family = AF_INET6;
    plain.sin6_addr = reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
    DWORD size = sizeof text;
    const auto change =
        findFunction<INT WSAAPI(LPSOCKADDR, DWORD, LPWSAPROTOCOL_INFOA, LPSTR, LPDWORD)>("ws2_32.dll", "WSAAddressToStringA");
    if (!change || change(reinterpret_cast<sockaddr*>(&plain), sizeof plain, nullptr, text, &size) != 0) return {};
#else
    inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr, text, sizeof text);
#endif
    return text;
}

/** Get the address that the computer uses for the internet. The function sends no data. */
std::string mainAddress() {
    const auto handle = socket(AF_INET, SOCK_DGRAM, 0);
    if (handle == kNoSocket) return {};
    // This address is only for documents. UDP selects a route, but it makes no connection.
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(9);
    address.sin_addr.s_addr = inet_addr("192.0.2.1");
    socklen_t size = sizeof address;
    const bool found = connect(handle, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0 &&
                       getsockname(handle, reinterpret_cast<sockaddr*>(&address), &size) == 0;
    close(handle);
    return found ? toText(reinterpret_cast<const sockaddr*>(&address)) : std::string();
}

#ifdef _WIN32

/** Get the addresses of all the network connections. */
std::vector<std::string> allAddresses() {
    std::vector<std::string> result;
    const auto list = findFunction<ULONG WINAPI(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG)>(
        "iphlpapi.dll", "GetAdaptersAddresses");
    if (!list) {
        // Windows 2000 and older versions give the addresses of their own name.
        char name[256] = {};
        const hostent* host = gethostname(name, sizeof name - 1) == 0 ? gethostbyname(name) : nullptr;
        for (char** at = host ? host->h_addr_list : nullptr; at && *at; ++at) {
            in_addr address;
            std::memcpy(&address, *at, sizeof address);
            result.push_back(inet_ntoa(address));
        }
        return result;
    }
    ULONG size = 32 * 1024;
    std::vector<std::uint64_t> data;
    ULONG error = ERROR_BUFFER_OVERFLOW;
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int i = 0; i < 3 && error == ERROR_BUFFER_OVERFLOW; ++i) {
        data.resize(size / sizeof(std::uint64_t) + 1);
        error = list(AF_UNSPEC, kFlags, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(data.data()), &size);
    }
    if (error != ERROR_SUCCESS) return result;
    for (auto* adapter = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(data.data()); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp) continue;
        for (auto* entry = adapter->FirstUnicastAddress; entry; entry = entry->Next) {
            result.push_back(toText(entry->Address.lpSockaddr));
        }
    }
    return result;
}

#else

/** Get the addresses of all the network connections. */
std::vector<std::string> allAddresses() {
    std::vector<std::string> result;
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) != 0) return result;
    for (const ifaddrs* entry = first; entry; entry = entry->ifa_next) {
        if (entry->ifa_addr && (entry->ifa_flags & IFF_UP) != 0) result.push_back(toText(entry->ifa_addr));
    }
    freeifaddrs(first);
    return result;
}

#endif

}  // namespace

std::vector<std::string> localAddresses() {
#ifdef _WIN32
    static const int started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(1, 1), &data);
    }();
    if (started != 0) return {};
#endif
    std::vector<std::string> found = allAddresses();
    // An IPv4 address is easier to type, thus these are before the IPv6 addresses.
    std::ranges::stable_partition(found, [](const std::string& text) { return text.find(':') == text.npos; });
    found.insert(found.begin(), mainAddress());
    std::vector<std::string> result;
    for (std::string& text : found) {
        const auto address = IpAddress::parse(text);
        if (!address || !isUseful(*address) || std::ranges::find(result, text) != result.end()) continue;
        result.push_back(std::move(text));
    }
    return result;
}

bool isTailscale(const std::string& address) {
    const auto parsed = IpAddress::parse(address);
    return parsed && (isIn(*parsed, "100.64.0.0", 106) || isIn(*parsed, "fd7a:115c:a1e0::", 48));
}

}  // namespace solidvnc::server
