// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "radius.h"

#include <psa/crypto.h>

#include <algorithm>
#include <string_view>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/base/udp_socket.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

std::unique_ptr<SecondFactor> makeSecondFactor(const ServerSettings& settings) {
    return settings.radiusServer.empty() ? nullptr : std::make_unique<radius::RadiusFactor>(settings);
}

namespace radius {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kHeader = 20;          ///< The code, the number, the length and the authenticator.
constexpr std::size_t kAuthenticator = 4;    ///< The position of the authenticator.
constexpr std::size_t kMaxAttribute = 253;   ///< The longest value, in bytes.
constexpr int kMaxChallenges = 10;
constexpr std::uint32_t kVirtualPort = 5;    ///< The port type of a connection without a real port.
constexpr Clock::duration kFirstWait = 3s;   ///< Then send the message again.
constexpr Clock::duration kLongestWait = 15s;
constexpr Clock::duration kPace = 250ms;     ///< The time between two looks at cancel().

/** The types of the attributes. */
enum class Attribute : std::uint8_t {
    UserName = 1,
    UserPassword = 2,
    ReplyMessage = 18,
    State = 24,
    CallingStation = 31,
    Identifier = 32,
    PortType = 61,
    Prompt = 76,
    Signature = 80,
};

/** Get the bytes of a text. */
ByteView bytesOf(std::string_view text) { return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}; }

/** Get the text of some bytes. */
std::string_view textOf(ByteView bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

/**
 * Add an attribute to a message.
 * @param message  The message.
 * @param type     The type.
 * @param value    The value.
 */
void put(Bytes& message, Attribute type, ByteView value) {
    if (value.size() > kMaxAttribute) throw NotAvailable("The user name is too long for RADIUS.");
    message.push_back(static_cast<std::uint8_t>(type));
    message.push_back(static_cast<std::uint8_t>(value.size() + 2));
    message.insert(message.end(), value.begin(), value.end());
}

/**
 * Hide a password (RFC 2865, section 5.2).
 * @param password       The password.
 * @param secret         The common secret.
 * @param authenticator  The random bytes of the message.
 */
Bytes hide(const std::string& password, const std::string& secret, const Hash& authenticator) {
    if (password.size() > kMaxPassword) throw NotAvailable("The password is too long for RADIUS.");
    Bytes hidden(password.begin(), password.end());
    // An empty answer also has one block.
    hidden.resize(std::max<std::size_t>((hidden.size() + 15) / 16, 1) * 16);
    Hash before = authenticator;
    for (std::size_t start = 0; start < hidden.size(); start += before.size()) {
        const Hash mask = md5({bytesOf(secret), before});
        for (std::size_t i = 0; i < mask.size(); ++i) before[i] = hidden[start + i] ^= mask[i];
    }
    return hidden;
}

/**
 * Ask the person at the client one question.
 * @param request   The data from the client.
 * @param text      The text above the question.
 * @param question  The question.
 * @throws NotAvailable  The person did not answer.
 */
std::string ask(const SignInRequest& request, const std::string& text, const SignInQuestion& question) {
    const auto answers = request.ask ? request.ask({text, {question}}) : std::nullopt;
    if (!answers || answers->empty()) throw NotAvailable("The RADIUS server needs a code, and the client sent none.");
    return answers->front();
}

}  // namespace

Hash md5(std::initializer_list<ByteView> parts) {
    // The first use of random numbers in the core starts the encryption library.
    static const bool ready = (tls::randomBytes({}), true);
    static_cast<void>(ready);
    Hash hash{};
    std::size_t length = 0;
    psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;
    psa_status_t status = psa_hash_setup(&operation, PSA_ALG_MD5);
    for (const ByteView part : parts) {
        if (status == PSA_SUCCESS) status = psa_hash_update(&operation, part.data(), part.size());
    }
    if (status == PSA_SUCCESS) status = psa_hash_finish(&operation, hash.data(), hash.size(), &length);
    psa_hash_abort(&operation);
    if (status != PSA_SUCCESS) throw NotAvailable("The encryption library does not have MD5.");
    return hash;
}

Hash sign(const std::string& secret, ByteView data) {
    std::array<std::uint8_t, 64> inner{};
    if (secret.size() > inner.size()) {
        std::ranges::copy(md5({bytesOf(secret)}), inner.begin());
    } else {
        std::ranges::copy(bytesOf(secret), inner.begin());
    }
    std::array<std::uint8_t, 64> outer = inner;
    for (std::uint8_t& byte : inner) byte ^= 0x36;
    for (std::uint8_t& byte : outer) byte ^= 0x5C;
    return md5({outer, md5({inner, data})});
}

Bytes makeRequest(const Question& question, const std::string& secret, std::uint8_t number, const Hash& authenticator) {
    Bytes message{static_cast<std::uint8_t>(Code::Request), number, 0, 0};
    message.insert(message.end(), authenticator.begin(), authenticator.end());
    // The signature is the first attribute, because this makes forged answers more difficult.
    put(message, Attribute::Signature, Hash{});
    put(message, Attribute::UserName, bytesOf(question.user));
    put(message, Attribute::UserPassword, hide(question.password, secret, authenticator));
    put(message, Attribute::Identifier, bytesOf("SolidVNC"));
    put(message, Attribute::PortType, std::array<std::uint8_t, 4>{0, 0, 0, kVirtualPort});
    if (!question.address.empty()) put(message, Attribute::CallingStation, bytesOf(question.address));
    if (!question.state.empty()) put(message, Attribute::State, question.state);
    message[2] = static_cast<std::uint8_t>(message.size() >> 8);
    message[3] = static_cast<std::uint8_t>(message.size());
    std::ranges::copy(sign(secret, message), message.begin() + kHeader + 2);
    return message;
}

std::optional<Answer> readAnswer(ByteView packet, ByteView request, const std::string& secret) {
    if (packet.size() < kHeader || packet[1] != request[1]) return std::nullopt;
    const std::size_t length = std::size_t{packet[2]} << 8 | packet[3];
    if (length < kHeader || length > packet.size()) return std::nullopt;
    packet = packet.first(length);

    // Both signatures use the authenticator of the request.
    Bytes signedData(packet.begin(), packet.end());
    std::ranges::copy(request.subspan(kAuthenticator, sizeof(Hash)), signedData.begin() + kAuthenticator);
    if (!std::ranges::equal(md5({signedData, bytesOf(secret)}), packet.subspan(kAuthenticator, sizeof(Hash)))) return std::nullopt;

    Answer answer;
    answer.code = static_cast<Code>(packet[0]);
    std::optional<Hash> signature;
    for (std::size_t position = kHeader; position < length;) {
        const std::size_t size = position + 1 < length ? packet[position + 1] : 0;
        if (size < 2 || size > length - position) return std::nullopt;
        const ByteView value = packet.subspan(position + 2, size - 2);
        switch (static_cast<Attribute>(packet[position])) {
            case Attribute::ReplyMessage: answer.text += textOf(value); break;
            case Attribute::State: answer.state.assign(value.begin(), value.end()); break;
            case Attribute::Prompt: answer.echo = !value.empty() && value.back() == 1; break;
            case Attribute::Signature:
                if (signature || value.size() != sizeof(Hash)) return std::nullopt;
                std::ranges::copy(value, signature.emplace().begin());
                // The calculation uses zeros in this position.
                std::fill_n(signedData.begin() + static_cast<std::ptrdiff_t>(position) + 2, sizeof(Hash), std::uint8_t{0});
                break;
            default: break;
        }
        position += size;
    }
    if (!signature) throw NotAvailable("The RADIUS server does not send the attribute Message-Authenticator. Update this server.");
    if (*signature != sign(secret, signedData)) return std::nullopt;
    return answer;
}

RadiusFactor::RadiusFactor(const ServerSettings& settings)
    : server_(parseRadiusServer(settings.radiusServer)),
      secret_(settings.radiusSecret),
      time_(settings.radiusSeconds),
      ask_(settings.radiusAsk) {
    if (secret_.empty()) throw SettingError("The setting \"radius-server\" also needs \"radius-secret\".");
}

void RadiusFactor::check(const Account& account, const SignInRequest& request) {
    Question question{account.name, request.password, request.address};
    if (ask_) question.password = ask(request, {}, {"Code", true});
    for (int i = 0; i <= kMaxChallenges; ++i) {
        const Answer answer = send(question);
        wipe(question.password);
        switch (answer.code) {
            case Code::Accept: return;
            case Code::Challenge:
                question.password = ask(request, answer.text, {"Answer", !answer.echo});
                question.state = answer.state;
                break;
            case Code::Reject:
                throw NotAvailable("The RADIUS server refused the user." + (answer.text.empty() ? "" : " " + answer.text));
            default: throw NotAvailable("The answer of the RADIUS server is not correct.");
        }
    }
    throw NotAvailable("The RADIUS server asked too many questions.");
}

Answer RadiusFactor::send(const Question& question) const {
    Hash authenticator;
    tls::randomBytes(authenticator);
    std::array<std::uint8_t, 1> number;
    tls::randomBytes(number);
    const Bytes request = makeRequest(question, secret_, number[0], authenticator);
    const auto end = Clock::now() + time_;
    bool wrong = false;
    try {
        // A new socket has a new port, thus an old answer cannot come here.
        solidvnc::UdpSocket socket(server_);
        Clock::duration wait = kFirstWait;
        for (auto next = Clock::now(); Clock::now() < end;) {
            if (cancelled()) throw NotAvailable("The server stops.");
            if (Clock::now() >= next) {
                // The RADIUS server knows that this is the same message, and does not ask the person again.
                socket.send(request);
                next = Clock::now() + wait;
                wait = std::min(wait * 2, kLongestWait);
            }
            try {
                const auto packet = socket.receive(std::chrono::duration_cast<std::chrono::milliseconds>(kPace));
                if (const auto answer = readAnswer(packet, request, secret_)) return *answer;
                wrong = true;
            } catch (const TimeoutError&) {
                // Look at the time again.
            }
        }
    } catch (const NetworkError& error) {
        throw NotAvailable(std::string("The RADIUS server cannot be reached. ") + error.what());
    }
    throw NotAvailable(wrong ? "The answer of the RADIUS server has a wrong signature. Examine the setting \"radius-secret\"."
                             : "The RADIUS server did not answer. Possibly it does not know this computer, or the secret is different.");
}

}  // namespace radius
}  // namespace solidvnc::server
