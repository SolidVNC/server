// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <poll.h>
#include <wayland-client.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** A connection to the compositor, with the names of its functions. */
class Connection {
public:
    Connection() : display(wl_display_connect(nullptr)) {
        if (!display) throw NotPermitted("The compositor does not accept the connection.");
        static const wl_registry_listener listener = {
            [](void* self, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t version) {
                static_cast<Connection*>(self)->globals_.push_back({name, interface, version});
            },
            [](void* self, wl_registry*, std::uint32_t name) {
                std::erase_if(static_cast<Connection*>(self)->globals_, [name](const Global& global) { return global.name == name; });
            }};
        registry_ = wl_display_get_registry(display);
        wl_registry_add_listener(registry_, &listener, this);
        wl_display_roundtrip(display);
    }
    ~Connection() { wl_display_disconnect(display); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    /**
     * Get a function of the compositor.
     * @param interface  The description of the function.
     * @param version    The newest version that this program knows.
     */
    template <typename Type>
    Type* get(const wl_interface& interface, std::uint32_t version) {
        const std::vector<std::uint32_t> names = find(interface);
        if (names.empty()) throw NotAvailable(std::string("The compositor does not have ") + interface.name + ".");
        return bind<Type>(names.front(), interface, version);
    }

    /**
     * Find all functions of one type.
     * @param interface  The description of the function.
     * @return Their numbers.
     */
    std::vector<std::uint32_t> find(const wl_interface& interface) const {
        std::vector<std::uint32_t> names;
        for (const Global& global : globals_) {
            if (global.interface == interface.name) names.push_back(global.name);
        }
        return names;
    }

    /**
     * Get one function of find().
     * @param name       Its number.
     * @param interface  The description of the function.
     * @param version    The newest version that this program knows.
     */
    template <typename Type>
    Type* bind(std::uint32_t name, const wl_interface& interface, std::uint32_t version) {
        const auto found = std::ranges::find(globals_, name, &Global::name);
        return static_cast<Type*>(wl_registry_bind(registry_, name, &interface, std::min(version, found->version)));
    }

    /**
     * Process the events.
     * @param time  The maximum time to wait for the first event.
     */
    void dispatch(std::chrono::milliseconds time) {
        while (wl_display_prepare_read(display) != 0) wl_display_dispatch_pending(display);
        wl_display_flush(display);
        pollfd descriptor{wl_display_get_fd(display), POLLIN, 0};
        if (poll(&descriptor, 1, static_cast<int>(std::max<long long>(time.count(), 0))) > 0) {
            wl_display_read_events(display);
        } else {
            wl_display_cancel_read(display);
        }
        wl_display_dispatch_pending(display);
        if (wl_display_get_error(display)) throw std::runtime_error("The compositor closed the connection.");
    }

    wl_display* const display;

private:
    struct Global {
        std::uint32_t name;
        std::string interface;
        std::uint32_t version;
    };
    wl_registry* registry_ = nullptr;
    std::vector<Global> globals_;
};

}  // namespace solidvnc::server
