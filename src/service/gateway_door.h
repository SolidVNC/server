// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/identity.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/p2p/gateway.h"

namespace solidvnc::server {

/** The settings of the connection to a gateway. */
struct GatewaySettings {
    Endpoint address;
    std::string accessKey;  ///< Empty for a gateway without a key.
    std::string signature;  ///< The fingerprint of the certificate that the administrator accepted, or empty.
    std::string secret;     ///< From createGatewaySecret().
};

/**
 * Waits at a gateway for clients that use a code.
 *
 * It sends nothing secret to a gateway before the administrator accepts the
 * certificate. If the connection fails, it tries again until the end of the
 * object. All threads can use the public functions.
 */
class GatewayDoor {
public:
    /** The state for the administrator. */
    struct Status {
        p2p::GatewayState gateway;
        std::optional<ServerIdentity> stranger;  ///< The gateway, if the administrator did not accept it.
    };

    using Visit = std::function<void(std::unique_ptr<Stream>)>;

    /**
     * Start to wait.
     * @param settings  The settings.
     * @param changed   Called from a different thread after a change of the status. It must not wait.
     * @param visit     Gets the connection of each client. It can throw an exception to refuse.
     */
    GatewayDoor(GatewaySettings settings, std::function<void()> changed, Visit visit);
    ~GatewayDoor();
    GatewayDoor(const GatewayDoor&) = delete;
    GatewayDoor& operator=(const GatewayDoor&) = delete;

    /** Get the state now. */
    Status status() const;

    /**
     * Ask for a new one-time code, or remove the current one. The status gives the code later.
     * @param on  True for a new code.
     * @throws NotAvailable  There is no connection to the gateway.
     */
    void useOneTimeCode(bool on);

private:
    /**
     * Make the options for the library.
     * @param settings  The settings.
     */
    p2p::GatewayOptions options(const GatewaySettings& settings);

    /**
     * Compare the certificate of the gateway with the accepted one.
     * @param signature  The accepted fingerprint.
     * @param identity   The certificate.
     */
    bool trusts(const std::string& signature, const ServerIdentity& identity);

    /** Give the clients to the server until the end. */
    void accept();

    const std::function<void()> changed_;
    const Visit visit_;
    mutable std::mutex mutex_;  ///< Protects the status.
    Status status_;
    std::string strangerProblem_;  ///< The problem if there is a stranger.
    p2p::GatewayHost host_;  ///< Its threads use the members before it.
    std::thread thread_;     ///< The last member, because it uses all of the others.
};

}  // namespace solidvnc::server
