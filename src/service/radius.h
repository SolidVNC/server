// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages of RADIUS (RFC 2865, and RFC 2869 for the signature).
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "second_factor.h"
#include "solidvnc/base/endpoint.h"

namespace solidvnc::server::radius {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;
using Hash = std::array<std::uint8_t, 16>;

inline constexpr std::uint16_t kPort = 1812;
inline constexpr std::size_t kMaxPassword = 128;  ///< The longest password, in bytes.

/** The types of the messages. */
enum class Code : std::uint8_t { Request = 1, Accept = 2, Reject = 3, Challenge = 11 };

/** What the server asks about a user. */
struct Question {
    std::string user;
    std::string password;  ///< The password, or the answer to a challenge.
    std::string address;   ///< The address of the client.
    Bytes state{};         ///< The state of the challenge. It is empty in the first message.
};

/** An answer with a correct signature. */
struct Answer {
    Code code = Code::Reject;
    std::string text{};  ///< A text for the person.
    Bytes state{};       ///< The next message must contain it.
    bool echo = false;   ///< The person can see the characters of the answer.
};

/**
 * Calculate an MD5 value (RFC 1321) of some parts that follow each other. RADIUS has no better algorithm.
 * @param parts  The parts.
 */
Hash md5(std::initializer_list<ByteView> parts);

/**
 * Calculate the signature of a message with HMAC-MD5 (RFC 2104).
 * @param secret  The common secret.
 * @param data    The message.
 */
Hash sign(const std::string& secret, ByteView data);

/**
 * Make a message that asks about a user.
 * @param question       The user.
 * @param secret         The common secret.
 * @param number         The number of the message.
 * @param authenticator  16 random bytes.
 * @throws NotAvailable  A text is too long for the protocol.
 */
Bytes makeRequest(const Question& question, const std::string& secret, std::uint8_t number, const Hash& authenticator);

/**
 * Examine the signatures of an answer, and read it.
 * @param packet   The answer.
 * @param request  The message from makeRequest().
 * @param secret   The common secret.
 * @return The answer, or nothing if the packet is not the answer of this server to this message.
 * @throws NotAvailable  The server did not use the signature that prevents forged answers (CVE-2024-3596).
 */
std::optional<Answer> readAnswer(ByteView packet, ByteView request, const std::string& secret);

/** Asks a RADIUS server about each user. */
class RadiusFactor final : public SecondFactor {
public:
    /**
     * Prepare the questions. This sends no data.
     * @param settings  The settings that start with "radius-".
     * @throws SettingError  The secret is missing.
     */
    explicit RadiusFactor(const ServerSettings& settings);

    void check(const Account& account, const SignInRequest& request) override;

private:
    /**
     * Send a message until the server answers.
     * @param question  The user.
     * @throws NotAvailable  There is no correct answer in time.
     */
    Answer send(const Question& question) const;

    const Endpoint server_;
    const std::string secret_;
    const std::chrono::seconds time_;
    const bool ask_;
};

}  // namespace solidvnc::server::radius
