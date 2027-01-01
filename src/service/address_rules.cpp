// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "address_rules.h"

#include <algorithm>
#include <charconv>

#include "settings.h"
#include "text.h"

namespace solidvnc::server {
namespace {

constexpr int kV4Prefix = 96;  ///< The bits before an IPv4 address.

/**
 * Read a full text as a number.
 * @param text     The text.
 * @param base     10 or 16.
 * @param digits   The maximum number of digits.
 * @param maximum  The maximum value.
 */
std::optional<int> parseNumber(std::string_view text, int base, std::size_t digits, int maximum) {
    int value = 0;
    if (text.empty() || text.size() > digits || text.front() == '-') return std::nullopt;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (error != std::errc{} || end != text.data() + text.size() || value > maximum) return std::nullopt;
    return value;
}

/**
 * Read four decimal numbers.
 * @param text  The IPv4 address. A number with a zero in front is refused,
 *              because some programs read it as an octal number.
 */
std::optional<std::array<std::uint8_t, 4>> parseV4(std::string_view text) {
    const auto parts = split(text, ".");
    if (parts.size() != 4) return std::nullopt;
    std::array<std::uint8_t, 4> result{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto value = parseNumber(parts[i], 10, 3, 255);
        if (!value || (parts[i].size() > 1 && parts[i].front() == '0')) return std::nullopt;
        result[i] = static_cast<std::uint8_t>(*value);
    }
    return result;
}

/**
 * Read the groups on one side of "::".
 * @param text   The groups with ":" between them. The text can be empty.
 * @param atEnd  True if the address ends here. The last group can then be an IPv4 address.
 * @return The bytes, or nothing if a group is not correct.
 */
std::optional<std::vector<std::uint8_t>> parseGroups(std::string_view text, bool atEnd) {
    std::vector<std::uint8_t> bytes;
    if (text.empty()) return bytes;
    const auto parts = split(text, ":");
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (atEnd && i + 1 == parts.size()) {
            if (const auto v4 = parseV4(parts[i])) {
                bytes.insert(bytes.end(), v4->begin(), v4->end());
                continue;
            }
        }
        const auto value = parseNumber(parts[i], 16, 4, 0xFFFF);
        if (!value) return std::nullopt;
        bytes.push_back(static_cast<std::uint8_t>(*value >> 8));
        bytes.push_back(static_cast<std::uint8_t>(*value & 0xFF));
    }
    return bytes;
}

}  // namespace

std::optional<IpAddress> IpAddress::parse(std::string_view text) {
    IpAddress address;
    if (const auto v4 = parseV4(text)) {
        address.bytes_[10] = address.bytes_[11] = 0xFF;
        std::copy(v4->begin(), v4->end(), address.bytes_.begin() + 12);
        return address;
    }
    text = text.substr(0, text.find('%'));
    const std::size_t gap = text.find("::");
    const auto first = parseGroups(text.substr(0, gap), gap == text.npos);
    const auto last = parseGroups(gap == text.npos ? std::string_view{} : text.substr(gap + 2), true);
    if (!first || !last) return std::nullopt;
    const std::size_t size = first->size() + last->size();
    if (gap == text.npos ? size != 16 : size > 14) return std::nullopt;
    std::copy(first->begin(), first->end(), address.bytes_.begin());
    std::copy(last->begin(), last->end(), address.bytes_.end() - static_cast<std::ptrdiff_t>(last->size()));
    return address;
}

bool IpAddress::isV4() const {
    static const IpAddress mapped = *parse("::ffff:0:0");
    return samePrefix(mapped, kV4Prefix);
}

bool IpAddress::samePrefix(const IpAddress& other, int bits) const {
    return network(bits) == other.network(bits);
}

IpAddress IpAddress::network(int bits) const {
    IpAddress result = *this;
    for (int i = 0; i < 16; ++i) {
        const int keep = std::clamp(bits - i * 8, 0, 8);
        result.bytes_[static_cast<std::size_t>(i)] &= static_cast<std::uint8_t>(0xFF00 >> keep);
    }
    return result;
}

IpAddress computerOf(std::string_view address) {
    const auto parsed = IpAddress::parse(address);
    if (!parsed) return {};
    return parsed->isV4() ? *parsed : parsed->network(64);
}

AddressRules::AddressRules(std::string_view text) {
    if (trim(text).empty()) return;
    for (const std::string_view part : split(text, ",")) {
        const std::string_view rule = trim(part);
        const SettingError wrong("The address rule \"" + std::string(rule) + "\" is not correct.");
        if (rule.size() < 2 || (rule.front() != '+' && rule.front() != '-')) throw wrong;
        const bool permit = rule.front() == '+';
        const std::string_view target = trim(rule.substr(1));
        if (target == "*") {
            rules_.push_back({permit, {}, 0});
            continue;
        }
        const std::size_t slash = target.find('/');
        const auto address = IpAddress::parse(target.substr(0, slash));
        if (!address) throw wrong;
        const int offset = address->isV4() ? kV4Prefix : 0;
        int bits = 128;
        if (slash != target.npos) {
            const auto size = parseNumber(target.substr(slash + 1), 10, 3, 128 - offset);
            if (!size) throw wrong;
            bits = *size + offset;
        }
        rules_.push_back({permit, *address, bits});
    }
}

bool AddressRules::permits(std::string_view address) const {
    if (rules_.empty()) return true;
    const auto parsed = IpAddress::parse(address);
    if (!parsed) return false;
    for (const Rule& rule : rules_) {
        if (parsed->samePrefix(rule.network, rule.bits)) return rule.permit;
    }
    return false;
}

}  // namespace solidvnc::server
