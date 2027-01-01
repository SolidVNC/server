// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service/gateway_door.h"

#include <doctest/doctest.h>

#include <array>
#include <condition_variable>

#include "gateway.h"
#include "service/credentials.h"
#include "solidvnc/server/platform.h"
#include "support/temporary_directory.h"

using namespace solidvnc;
using namespace solidvnc::server;

namespace {

/** A gateway with a door, which writes "hi" to each client. */
class Fixture {
public:
    /**
     * Connect the door to the gateway.
     * @param accepted  True if the administrator accepted the certificate of the gateway.
     */
    explicit Fixture(bool accepted = true) : door_(settings(accepted), [this] { notify(); }, greet) {}

    /**
     * Wait for a status.
     * @param test  Tells if it is the correct one.
     * @return False if this uses too much time.
     */
    bool waitFor(const std::function<bool(const GatewayDoor::Status&)>& test) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] { return test(door_.status()); });
    }

    /**
     * Connect as a client, and get the text from the door.
     * @param code  The code.
     */
    std::string visit(const std::string& code) {
        const auto stream = p2p::GatewayClient(gateway_.options()).connect(code);
        std::string text;
        std::array<std::uint8_t, 16> block;
        while (const std::size_t count = stream->readSome(block)) text.append(block.begin(), block.begin() + count);
        return text;
    }

    GatewayDoor& door() { return door_; }

private:
    /**
     * Make the settings. An administrator sees the certificate at the first connection, and then accepts it.
     * @param accepted  The same as for the constructor.
     */
    GatewaySettings settings(bool accepted) {
        GatewaySettings settings{gateway_.options().gateway, {}, {}, p2p::createGatewaySecret()};
        if (!accepted) return settings;
        auto options = gateway_.options();
        options.trust = [&](const ServerIdentity& identity) {
            settings.signature = identity.fingerprint;
            return false;
        };
        CHECK_THROWS(p2p::GatewayClient(options).connect("000-000-000"));
        return settings;
    }

    /** Tell the test that the status changed. */
    void notify() {
        const std::scoped_lock lock(mutex_);
        changed_.notify_all();
    }

    /**
     * Write a text to a client.
     * @param stream  The connection.
     */
    static void greet(std::unique_ptr<Stream> stream) {
        constexpr std::array<std::uint8_t, 2> kText{'h', 'i'};
        stream->write(kText);
    }

    test::Gateway gateway_;
    std::mutex mutex_;
    std::condition_variable changed_;
    GatewayDoor door_;  ///< The last member, because its threads use the others.
};

}  // namespace

TEST_CASE("a client comes through an accepted gateway") {
    Fixture fixture;
    REQUIRE(fixture.waitFor([](const GatewayDoor::Status& status) { return !status.gateway.permanentCode.empty(); }));
    CHECK_FALSE(fixture.door().status().stranger);
    CHECK(fixture.door().status().gateway.problem.empty());
    CHECK(fixture.visit(fixture.door().status().gateway.permanentCode) == "hi");

    fixture.door().useOneTimeCode(true);
    REQUIRE(fixture.waitFor([](const GatewayDoor::Status& status) { return !status.gateway.oneTimeCode.empty(); }));
    const std::string code = fixture.door().status().gateway.oneTimeCode;
    CHECK(fixture.visit(code) == "hi");
    CHECK_THROWS(fixture.visit(code));
}

TEST_CASE("an unknown gateway gets no secret") {
    Fixture fixture(false);
    REQUIRE(fixture.waitFor([](const GatewayDoor::Status& status) { return status.stranger.has_value(); }));
    const GatewayDoor::Status status = fixture.door().status();
    CHECK_FALSE(status.stranger->fingerprint.empty());
    CHECK_FALSE(status.stranger->catchphrase.empty());
    CHECK_FALSE(status.gateway.connected);
    CHECK_FALSE(status.gateway.problem.empty());
    CHECK_THROWS_AS(fixture.door().useOneTimeCode(true), NotAvailable);
}

TEST_CASE("the computer keeps its secret for the gateway") {
    const TemporaryDirectory directory;
    const std::string secret = loadGatewaySecret(directory.path());
    CHECK(secret.size() == 43);
    CHECK(loadGatewaySecret(directory.path()) == secret);
}
