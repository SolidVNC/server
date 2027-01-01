// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "gateway_door.h"

#include <utility>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

GatewayDoor::GatewayDoor(GatewaySettings settings, std::function<void()> changed, Visit visit)
    : changed_(std::move(changed)),
      visit_(std::move(visit)),
      host_(options(settings), settings.secret,
            [this](const p2p::GatewayState& state) {
                {
                    const std::scoped_lock lock(mutex_);
                    status_.gateway = state;
                }
                changed_();
            }),
      thread_([this] { accept(); }) {}

GatewayDoor::~GatewayDoor() {
    host_.stop();
    thread_.join();
}

GatewayDoor::Status GatewayDoor::status() const {
    const std::scoped_lock lock(mutex_);
    Status status = status_;
    if (status.stranger) status.gateway.problem = strangerProblem_;
    return status;
}

void GatewayDoor::useOneTimeCode(bool on) {
    if (!status().gateway.connected) throw NotAvailable("There is no connection to the gateway.");
    host_.useOneTimeCode(on);
}

p2p::GatewayOptions GatewayDoor::options(const GatewaySettings& settings) {
    p2p::GatewayOptions options;
    options.gateway = settings.address;
    options.accessKey = settings.accessKey;
    options.trust = [this, signature = settings.signature](const ServerIdentity& identity) { return trusts(signature, identity); };
    return options;
}

bool GatewayDoor::trusts(const std::string& signature, const ServerIdentity& identity) {
    const bool good = !signature.empty() && identity.fingerprint == signature;
    const std::scoped_lock lock(mutex_);
    strangerProblem_ = signature.empty() ? "An administrator must accept the gateway first."
                                         : "The gateway has a different certificate now. Do not accept it if you do not know the cause.";
    status_.stranger = good ? std::nullopt : std::optional(identity);
    return good;
}

void GatewayDoor::accept() {
    while (auto connection = host_.accept().connection) {
        try {
            visit_(std::move(connection));
        } catch (const std::exception&) {
            // The system can have no more threads for a short time. The client can try again.
        }
    }
}

}  // namespace solidvnc::server
