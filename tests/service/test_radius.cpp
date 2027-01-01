// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

#include "router/udp_socket.h"
#include "service/gatekeeper.h"
#include "service/radius.h"
#include "solidvnc/server/platform.h"

using namespace solidvnc::server;
using namespace solidvnc::server::radius;

namespace {

const std::string kSecret = "xyzzy5461";

/** Get the bytes of a text. */
ByteView bytes(const std::string& text) { return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}; }

/**
 * Read bytes from hexadecimal digits.
 * @param digits  The digits.
 */
Bytes fromHex(const std::string& digits) {
    Bytes data;
    for (std::size_t i = 0; i < digits.size(); i += 2) data.push_back(static_cast<std::uint8_t>(std::stoi(digits.substr(i, 2), nullptr, 16)));
    return data;
}

/**
 * Find an attribute in a message.
 * @param packet  The message.
 * @param type    The type of the attribute.
 */
Bytes attribute(ByteView packet, int type) {
    for (std::size_t i = 20; i < packet.size(); i += packet[i + 1]) {
        if (packet[i] == type) return {packet.begin() + static_cast<std::ptrdiff_t>(i) + 2, packet.begin() + static_cast<std::ptrdiff_t>(i) + packet[i + 1]};
    }
    return {};
}

/**
 * Make the answer of a RADIUS server.
 * @param request     The message of the client.
 * @param code        The type of the answer.
 * @param attributes  The attributes.
 * @param secret      The common secret.
 */
Bytes makeAnswer(ByteView request, Code code, const Bytes& attributes = {}, const std::string& secret = kSecret) {
    Bytes packet{static_cast<std::uint8_t>(code), request[1], 0, static_cast<std::uint8_t>(38 + attributes.size())};
    packet.insert(packet.end(), request.begin() + 4, request.begin() + 20);
    packet.insert(packet.end(), {80, 18});
    packet.resize(38);
    packet.insert(packet.end(), attributes.begin(), attributes.end());
    std::ranges::copy(sign(secret, packet), packet.begin() + 22);
    std::ranges::copy(md5({packet, bytes(secret)}), packet.begin() + 4);
    return packet;
}

/** A RADIUS server for tests. */
class FakeServer {
public:
    using Reply = std::function<Bytes(const Bytes& request)>;

    /** @param reply  Makes an answer. An empty answer is a lost packet. */
    explicit FakeServer(Reply reply) : reply_(std::move(reply)), port_(socket_.listen("127.0.0.1")), thread_([this] { run(); }) {}
    ~FakeServer() {
        stop_ = true;
        thread_.join();
    }

    /** Get the settings that use this server. */
    ServerSettings settings() const {
        ServerSettings settings;
        settings.radiusServer = "127.0.0.1::" + std::to_string(port_);
        settings.radiusSecret = kSecret;
        settings.radiusSeconds = 5;
        return settings;
    }

private:
    /** Answer until the end of this object. */
    void run() {
        while (!stop_) {
            const auto packet = socket_.receive(std::chrono::milliseconds(100), stop_);
            if (!packet) continue;
            const Bytes answer = reply_(packet->data);
            if (!answer.empty()) socket_.send(packet->sender, answer);
        }
    }

    const Reply reply_;
    UdpSocket socket_;
    const std::uint16_t port_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

/** A computer with the users "nemo" and "bob". Only "nemo" has a permission. */
class TwoUsers : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest& request) override {
        return request.password == "good" ? std::optional(Account{request.user, {}}) : std::nullopt;
    }
    Permission defaultPermission(const Account& account) override {
        return account.name == "nemo" ? Permission::Normal : Permission::None;
    }
    bool someoneLoggedOn() override { return true; }
    bool askPerson(const Account&, const std::string&, std::chrono::seconds) override { return true; }
};

/**
 * Examine the user "nemo", and get the cause of a refusal.
 * @param settings  The settings.
 * @param ask       Answers the questions.
 * @return The cause, or an empty text if the user is correct.
 */
std::string check(const ServerSettings& settings, decltype(SignInRequest::ask) ask = {}) {
    SignInRequest request{"nemo", "arctangent", "10.0.0.1"};
    request.ask = std::move(ask);
    try {
        makeSecondFactor(settings)->check(Account{"nemo", {}}, request);
        return {};
    } catch (const std::exception& error) {
        return error.what();
    }
}

}  // namespace

TEST_CASE("the messages of RADIUS agree with the examples of the standards") {
    // RFC 2202, test 2, and RFC 2865, section 7.1.
    CHECK(std::ranges::equal(sign("Jefe", bytes("what do ya want for nothing?")), fromHex("750c783e6ab0b503eaa86e310a5db738")));
    CHECK(std::ranges::equal(sign(std::string(80, '\xAA'), bytes("Test Using Larger Than Block-Size Key - Hash Key First")),
                             fromHex("6b1ab7fe4bd7bf8f0b62e6ce61b9d0cd")));
    Hash authenticator;
    std::ranges::copy(fromHex("0f403f9473978057bd83d5cb98f4227a"), authenticator.begin());
    const Bytes request = makeRequest({"nemo", "arctangent", "10.0.0.1"}, kSecret, 0, authenticator);
    CHECK(attribute(request, 2) == fromHex("0dbe708d93d413ce3196e43f782a0aee"));
    CHECK(request.size() == std::size_t{request[2]} * 256 + request[3]);

    // The signature is the first attribute, and it is correct.
    CHECK(request[20] == 80);
    Bytes unsignedRequest = request;
    std::fill_n(unsignedRequest.begin() + 22, 16, std::uint8_t{0});
    CHECK(std::ranges::equal(sign(kSecret, unsignedRequest), attribute(request, 80)));

    // The answer of the example is correct, but it has no Message-Authenticator.
    const Bytes old = fromHex("0200002686fe220e7624ba2a1005f6bf9b55e0b20606000000010f06000000000e06c0a80103");
    CHECK_THROWS_AS(readAnswer(old, request, kSecret), NotAvailable);
}

TEST_CASE("an incorrect answer of RADIUS has no effect") {
    const Bytes request = makeRequest({"nemo", "arctangent", "10.0.0.1"}, kSecret, 7, Hash{1, 2, 3});
    const Bytes good = makeAnswer(request, Code::Accept, {18, 4, 'O', 'K'});
    const auto answer = readAnswer(good, request, kSecret);
    REQUIRE(answer);
    CHECK(answer->code == Code::Accept);
    CHECK(answer->text == "OK");
    CHECK_FALSE(readAnswer(good, request, "different"));
    CHECK_FALSE(readAnswer(good, makeRequest({"nemo", "arctangent", ""}, kSecret, 7, Hash{1, 2, 4}), kSecret));
    for (std::size_t i = 0; i < good.size(); ++i) {
        Bytes changed = good;
        changed[i] ^= 1;
        CHECK_FALSE(readAnswer(changed, request, kSecret));
        CHECK_FALSE(readAnswer(ByteView(good).first(i), request, kSecret));
    }
    // The first signature is correct here, but an attribute has a wrong length.
    for (const Bytes& attributes : {Bytes{18}, Bytes{18, 1}, Bytes{18, 9, 'O'}}) {
        CHECK_FALSE(readAnswer(makeAnswer(request, Code::Accept, attributes), request, kSecret));
    }
    CHECK_THROWS_AS(makeRequest({"nemo", std::string(129, 'x'), ""}, kSecret, 0, {}), NotAvailable);
    CHECK_THROWS_AS(makeRequest({std::string(254, 'x'), "", ""}, kSecret, 0, {}), NotAvailable);
}

TEST_CASE("a RADIUS server accepts and refuses users") {
    const ServerSettings closed = FakeServer([](const Bytes&) { return Bytes{}; }).settings();
    CHECK(check(closed).find("cannot be reached") != std::string::npos);
    std::atomic<int> count{0};
    const FakeServer slow([&](const Bytes& request) { return ++count == 1 ? Bytes{} : makeAnswer(request, Code::Accept); });
    CHECK(check(slow.settings()).empty());
    const FakeServer strict([](const Bytes& request) { return makeAnswer(request, Code::Reject, {18, 4, 'n', 'o'}); });
    CHECK(check(strict.settings()) == "The RADIUS server refused the user. no");
    const FakeServer stranger([](const Bytes& request) { return makeAnswer(request, Code::Accept, {}, "different"); });
    CHECK(check(stranger.settings()).find("wrong signature") != std::string::npos);
    ServerSettings open = strict.settings();
    open.radiusSecret.clear();
    CHECK_THROWS_AS(makeSecondFactor(open), SettingError);
    CHECK_FALSE(makeSecondFactor(ServerSettings{}));
}

TEST_CASE("a RADIUS server asks for a code") {
    const FakeServer server([](const Bytes& request) {
        const Bytes state = attribute(request, 24);
        if (state.empty()) return makeAnswer(request, Code::Challenge, {18, 6, 'C', 'o', 'd', 'e', 24, 3, 42, 76, 6, 0, 0, 0, 1});
        // The same code gives the same hidden password.
        Hash authenticator;
        std::copy_n(request.begin() + 4, authenticator.size(), authenticator.begin());
        const Bytes expected = attribute(makeRequest({"nemo", "123456", ""}, kSecret, 0, authenticator), 2);
        return makeAnswer(request, state == Bytes{42} && attribute(request, 2) == expected ? Code::Accept : Code::Reject);
    });
    solidvnc::SignInQuestions seen;
    const auto answerWith = [&](const std::string& text) {
        return [&seen, text](const solidvnc::SignInQuestions& questions) {
            seen = questions;
            return std::optional(std::vector{text});
        };
    };
    CHECK(check(server.settings(), answerWith("123456")).empty());
    CHECK(seen == solidvnc::SignInQuestions{"Code", {{"Answer", false}}});
    CHECK_FALSE(check(server.settings(), answerWith("000000")).empty());
    CHECK(check(server.settings()).find("the client sent none") != std::string::npos);
}

TEST_CASE("the wait for a RADIUS server stops with the server") {
    const FakeServer silent([](const Bytes&) { return Bytes{}; });
    ServerSettings settings = silent.settings();
    settings.radiusSeconds = 300;
    const auto factor = makeSecondFactor(settings);
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        factor->cancel();
    });
    CHECK_THROWS_WITH_AS(factor->check(Account{"nemo", {}}, {"nemo", "arctangent", "10.0.0.1"}), "The server stops.", NotAvailable);
    stopper.join();
}

TEST_CASE("only a user with a correct password and a permission causes a question") {
    std::atomic<int> count{0};
    std::atomic<Code> code{Code::Accept};
    const FakeServer server([&](const Bytes& request) {
        ++count;
        return makeAnswer(request, code);
    });
    TwoUsers computer;
    std::string text;
    ActivityLog log([&](std::string_view line) { text += line; });
    Gatekeeper gate(server.settings(), computer, log);
    CHECK_FALSE(gate.signIn({"nemo", "bad", "10.0.0.1"}));
    CHECK_FALSE(gate.signIn({"bob", "good", "10.0.0.1"}));
    CHECK(count == 0);
    CHECK(gate.signIn({"nemo", "good", "10.0.0.1"}));
    CHECK(count == 1);
    code = Code::Reject;
    CHECK_FALSE(gate.signIn({"nemo", "good", "10.0.0.1"}));
    CHECK(text.find("refused the user") != text.npos);
    gate.stop();
    CHECK_FALSE(gate.signIn({"nemo", "good", "10.0.0.1"}));
    CHECK(count == 2);
}
