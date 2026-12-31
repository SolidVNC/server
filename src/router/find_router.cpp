// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#ifdef _WIN32
#include <winsock2.h>
#include <iphlpapi.h>
#include "platform/windows.h"
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#ifdef __APPLE__
#include <net/route.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#endif
#endif

#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

#include "router/router_protocol.h"
#include "router/udp_socket.h"

namespace solidvnc::server {
namespace {

/**
 * Change an address to text.
 * @param address  The address, as the network sends it.
 */
std::string toText(std::uint32_t address) {
    in_addr value{};
    value.s_addr = address;
    return inet_ntoa(value);
}

#ifdef _WIN32

/** Get the address of the router, or an empty text. */
std::string routerAddress() {
    const auto find = findFunction<DWORD WINAPI(DWORD, DWORD, PMIB_IPFORWARDROW)>("iphlpapi.dll", "GetBestRoute");
    MIB_IPFORWARDROW route{};
    // This address is only for documents, thus it selects the route to the internet.
    if (!find || find(inet_addr("192.0.2.1"), 0, &route) != NO_ERROR || route.dwForwardNextHop == 0) return {};
    return toText(route.dwForwardNextHop);
}

#elif defined(__APPLE__)

/** Get the address of the router, or an empty text. */
std::string routerAddress() {
    int query[] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
    std::size_t size = 0;
    if (sysctl(query, 6, nullptr, &size, nullptr, 0) != 0) return {};
    std::vector<char> data(size);
    if (sysctl(query, 6, data.data(), &size, nullptr, 0) != 0) return {};
    for (std::size_t at = 0; at + sizeof(rt_msghdr) + 2 * sizeof(sockaddr_in) <= size;) {
        rt_msghdr route;
        std::memcpy(&route, data.data() + at, sizeof route);
        if (route.rtm_msglen == 0) break;
        // The destination comes first, and then the router.
        sockaddr_in addresses[2];
        std::memcpy(addresses, data.data() + at + sizeof route, sizeof addresses);
        const bool isMain = (route.rtm_flags & RTF_IFSCOPE) == 0 && addresses[0].sin_addr.s_addr == 0;
        if (isMain && addresses[1].sin_family == AF_INET) return toText(addresses[1].sin_addr.s_addr);
        at += route.rtm_msglen;
    }
    return {};
}

#else

/** Get the address of the router, or an empty text. */
std::string routerAddress() {
    std::ifstream file("/proc/net/route");
    std::string line;
    std::string result;
    int best = std::numeric_limits<int>::max();
    while (std::getline(file, line)) {
        std::istringstream words(line);
        std::string name;
        std::uint32_t destination = 0;
        std::uint32_t router = 0;
        std::uint32_t flags = 0;
        int uses = 0;
        int references = 0;
        int metric = 0;
        // The kernel writes the bytes in the sequence of its memory, thus the number needs no change.
        if (!(words >> name >> std::hex >> destination >> router >> flags >> std::dec >> references >> uses >> metric)) continue;
        if (destination != 0 || router == 0 || metric >= best) continue;
        best = metric;
        result = toText(router);
    }
    return result;
}

#endif

}  // namespace

std::optional<RouterPath> findRouter() {
    const std::string router = routerAddress();
    if (router.empty()) return std::nullopt;
    const std::string local = UdpSocket::localAddressFor(router);
    if (local.empty()) return std::nullopt;
    return RouterPath{.router = router, .local = local};
}

RouterProtocols routerProtocols(const RouterPath& path) {
    RouterProtocols result;
    result.push_back(makePcp(path));
    result.push_back(makeNatPmp(path));
    result.push_back(makeUpnp(path));
    return result;
}

}  // namespace solidvnc::server
