// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <string_view>

#include "address_rules.h"

namespace solidvnc::server {

/**
 * Slows down a person who tries many passwords.
 *
 * After some wrong passwords from one address, the server refuses this
 * address for a time. The time doubles after each more wrong password. An
 * IPv6 network with 64 bits counts as one address, because one computer can
 * use all of its addresses. All threads can use an object of this class.
 */
class SignInGuard {
public:
    using Clock = std::chrono::steady_clock;

    /** The limits. */
    struct Limits {
        int freeFailures = 5;                    ///< The wrong passwords before the first wait.
        std::chrono::seconds firstWait{10};      ///< The first wait.
        std::chrono::seconds longestWait{3600};  ///< The maximum wait, and the time to forget an address.
        std::size_t addresses = 4096;            ///< The maximum number of addresses in memory.
    };

    SignInGuard() = default;

    /**
     * Use different limits.
     * @param limits  The limits.
     */
    explicit SignInGuard(const Limits& limits) : limits_(limits) {}

    /**
     * Start one attempt. The attempt counts as a wrong password until
     * succeeded(), thus many attempts at the same time do not help.
     * @param address  The address of the client.
     * @param now      The current time.
     * @return False if the server must refuse without a look at the password.
     */
    bool begin(std::string_view address, Clock::time_point now = Clock::now());

    /**
     * The password was correct. Forget the wrong passwords of the address.
     * @param address  The address of the client.
     */
    void succeeded(std::string_view address);

private:
    struct Record {
        int failures = 0;
        Clock::time_point last;
        Clock::time_point blockedUntil;
    };

    /**
     * Make space for one more address.
     * @param now  The current time.
     */
    void forgetOld(Clock::time_point now);

    Limits limits_;
    std::mutex mutex_;
    std::map<IpAddress, Record> records_;
};

}  // namespace solidvnc::server
