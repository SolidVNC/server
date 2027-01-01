// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sign_in_guard.h"

#include <algorithm>

namespace solidvnc::server {
namespace {

/**
 * Get the part of an address that identifies one computer. All texts that
 * are not an address share one record.
 * @param address  The address.
 */
IpAddress keyOf(std::string_view address) {
    const auto parsed = IpAddress::parse(address);
    if (!parsed) return {};
    return parsed->isV4() ? *parsed : parsed->network(64);
}

}  // namespace

bool SignInGuard::begin(std::string_view address, Clock::time_point now) {
    const std::scoped_lock lock(mutex_);
    const IpAddress key = keyOf(address);
    if (!records_.contains(key)) forgetOld(now);
    Record& record = records_[key];
    if (now < record.blockedUntil) return false;
    if (now - record.last > limits_.longestWait) record.failures = 0;
    record.last = now;
    if (++record.failures >= limits_.freeFailures) {
        // The limit of 20 prevents an overflow of the shift.
        const int doubles = std::min(record.failures - limits_.freeFailures, 20);
        record.blockedUntil = now + std::min(limits_.firstWait * (1 << doubles), limits_.longestWait);
    }
    return true;
}

void SignInGuard::succeeded(std::string_view address) {
    const std::scoped_lock lock(mutex_);
    records_.erase(keyOf(address));
}

void SignInGuard::forgetOld(Clock::time_point now) {
    if (records_.size() < limits_.addresses) return;
    std::erase_if(records_, [&](const auto& item) { return now - item.second.last > limits_.longestWait; });
    if (records_.size() < limits_.addresses) return;
    records_.erase(std::min_element(records_.begin(), records_.end(), [](const auto& a, const auto& b) {
        return a.second.last < b.second.last;
    }));
}

}  // namespace solidvnc::server
