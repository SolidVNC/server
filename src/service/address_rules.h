// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc::server {

/** An IP address. An IPv4 address is kept as an IPv6 address (::ffff:0:0/96). */
class IpAddress {
public:
    /**
     * Read an address. The function does not use the network.
     * @param text  An IPv4 or IPv6 address. A zone after "%" is ignored.
     * @return The address, or nothing if the text is not an address.
     */
    static std::optional<IpAddress> parse(std::string_view text);

    /** Tell if this is an IPv4 address. */
    bool isV4() const;

    /**
     * Compare the first bits with a different address.
     * @param other  The address.
     * @param bits   The number of bits, from 0 to 128.
     */
    bool samePrefix(const IpAddress& other, int bits) const;

    /**
     * Set all bits after the first ones to zero.
     * @param bits  The number of bits to keep, from 0 to 128.
     */
    IpAddress network(int bits) const;

    auto operator<=>(const IpAddress&) const = default;

private:
    std::array<std::uint8_t, 16> bytes_{};
};

/**
 * Get the part of an address that identifies one computer. An IPv6 network with 64 bits counts as one computer,
 * because one computer can use all of its addresses. All texts that are not an address give the same result.
 * @param address  The address as text.
 */
IpAddress computerOf(std::string_view address);

/**
 * The rules that permit or refuse the address of a client.
 *
 * Each rule is "+" to permit or "-" to refuse, and then an address, a network
 * such as 192.168.0.0/16, or "*" for all. The first rule that agrees gives
 * the result. If no rule agrees, the server refuses. An empty list permits all.
 */
class AddressRules {
public:
    /**
     * Read the rules.
     * @param text  The rules, with a comma between them.
     * @throws SettingError  A rule is not correct.
     */
    explicit AddressRules(std::string_view text);

    /**
     * Tell if an address can connect.
     * @param address  The address as text. A text that is not an address is refused.
     */
    bool permits(std::string_view address) const;

private:
    struct Rule {
        bool permit;
        IpAddress network;
        int bits;
    };
    std::vector<Rule> rules_;
};

}  // namespace solidvnc::server
