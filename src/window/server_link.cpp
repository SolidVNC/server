// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/server_link.h"

#include <chrono>
#include <stdexcept>

namespace solidvnc::server {

ServerLink::ServerLink(HWND window, UINT message)
    : window_(window), message_(message), thread_([this] { follow(); }) {}

ServerLink::~ServerLink() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
        if (client_) client_->close();
    }
    changed_.notify_all();
    thread_.join();
}

std::optional<ServerLink::Event> ServerLink::next() {
    const std::scoped_lock lock(mutex_);
    if (events_.empty()) return std::nullopt;
    Event event = std::move(events_.front());
    events_.pop_front();
    return event;
}

void ServerLink::tell(Event event) {
    {
        const std::scoped_lock lock(mutex_);
        events_.push_back(std::move(event));
    }
    ::PostMessage(window_, message_, 0, 0);
}

void ServerLink::follow() {
    bool toldNoServer = false;
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        lock.unlock();
        std::shared_ptr<ControlClient> client;
        ServerMode mode = ServerMode::Service;
        for (const ServerMode candidate : {ServerMode::Service, ServerMode::User}) {
            client = ControlClient::connect(candidate);
            mode = candidate;
            if (client) break;
        }
        if (client) {
            {
                const std::scoped_lock inner(mutex_);
                client_ = client;
                if (stopped_) client->close();
            }
            try {
                client->send({"watch", {}});
                while (auto message = client->receive()) tell({mode, std::move(*message)});
            } catch (const std::exception&) {
                // The server ended. Look for it again.
            }
        }
        if (client || !toldNoServer) tell({});
        toldNoServer = true;
        lock.lock();
        client_.reset();
        changed_.wait_for(lock, std::chrono::seconds(1), [&] { return stopped_; });
    }
}

ControlMessage askServer(ServerMode mode, const ControlMessage& request) {
    const auto client = ControlClient::connect(mode);
    if (!client) throw std::runtime_error("The server does not operate.");
    return client->ask(request);
}

}  // namespace solidvnc::server
