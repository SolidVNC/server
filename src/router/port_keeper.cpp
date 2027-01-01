// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "router/port_keeper.h"

#include <algorithm>

#include "service/address_rules.h"
#include "service/local_addresses.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

/** The time that a port stays open if the server does not do it again, for example after a power failure. */
constexpr std::chrono::seconds kLifetime = 1h;
constexpr std::chrono::seconds kRetry = 1min;

}  // namespace

PortKeeper::PortKeeper(std::uint16_t port, std::function<void()> changed, Find find)
    : port_(port), changed_(std::move(changed)), find_(std::move(find)), thread_([this] { run(); }) {}

PortKeeper::~PortKeeper() {
    {
        const std::scoped_lock lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

PortKeeper::Status PortKeeper::status() const {
    const std::scoped_lock lock(mutex_);
    return status_;
}

RouterProtocols PortKeeper::findProtocols() {
    const auto path = findRouter();
    return path ? routerProtocols(*path) : RouterProtocols{};
}

void PortKeeper::run() {
    while (!stop_) {
        std::chrono::seconds wait = kRetry;
        try {
            wait = open();
        } catch (const std::exception& error) {
            set({{}, error.what()});
        }
        std::unique_lock lock(mutex_);
        wake_.wait_for(lock, wait, [this] { return stop_.load(); });
    }
    for (const auto& protocol : protocols_) protocol->close(port_);
}

std::chrono::seconds PortKeeper::open() {
    const bool again = protocols_.size() == 1 && !status().internet.host.empty();
    if (!again) protocols_ = find_();
    std::string problem = "There is no router.";
    for (auto& protocol : protocols_) {
        try {
            const PortMapping mapping = protocol->open(port_, kLifetime, stop_);
            // Behind two routers, the first one has no address on the internet.
            if (!isPublic(mapping.internet.host)) {
                protocol->close(port_);
                problem = "The router has no address on the internet of its own. Use Tailscale to connect.";
                break;
            }
            set({mapping.internet, {}});
            auto only = std::move(protocol);
            protocols_.clear();
            protocols_.push_back(std::move(only));
            return std::clamp(mapping.lifetime / 2, 30s, kLifetime / 2);
        } catch (const RouterError& error) {
            problem = std::string(error.what()) + " (" + protocol->name() + ")";
        }
    }
    protocols_.clear();
    if (!stop_) set({{}, problem});
    return again ? 1s : kRetry;
}

void PortKeeper::set(Status status) {
    {
        const std::scoped_lock lock(mutex_);
        if (status == status_) return;
        status_ = std::move(status);
    }
    changed_();
}

}  // namespace solidvnc::server
