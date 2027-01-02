// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the answers of a RADIUS server.
#include <algorithm>

#include "service/radius.h"
#include "solidvnc/server/platform.h"

using namespace solidvnc::server;
using namespace solidvnc::server::radius;

/** Read the data as it is, and then with a correct signature. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const std::string secret = "secret";
    static const Bytes request = makeRequest({"alice", "password", "10.0.0.1"}, secret, 1, Hash{1, 2, 3});
    const auto read = [&](const Bytes& packet) {
        try {
            static_cast<void>(readAnswer(packet, request, secret));
        } catch (const NotAvailable&) {
            // There is no Message-Authenticator.
        }
    };
    Bytes packet(data, data + size);
    read(packet);
    if (packet.size() < 20 || packet.size() > 4096) return 0;
    packet[1] = request[1];
    packet[2] = static_cast<std::uint8_t>(packet.size() >> 8);
    packet[3] = static_cast<std::uint8_t>(packet.size());
    std::copy_n(request.begin() + 4, 16, packet.begin() + 4);
    const Hash signature = md5({packet, {reinterpret_cast<const std::uint8_t*>(secret.data()), secret.size()}});
    std::ranges::copy(signature, packet.begin() + 4);
    read(packet);
    return 0;
}
