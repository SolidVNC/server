// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <condition_variable>
#include <future>
#include <mutex>

#include "service/vnc_server.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/rfb/client_session.h"
#include "support/fake_platform.h"

using namespace solidvnc::server;
using solidvnc::EndReason;
using solidvnc::SessionResult;
using Steps = std::vector<std::string>;

namespace {

/** A computer with one user, "alice", and the password "good". */
class OneUser : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest& request) override {
        if (request.user != "alice" || request.password != "good") return std::nullopt;
        return Account{"alice", {}};
    }
    Permission defaultPermission(const Account&) override { return Permission::Normal; }
    bool someoneLoggedOn() override { return true; }
    bool askPerson(const Account&, const std::string&, std::chrono::seconds) override { return false; }
    void passSignIn(const SignInRequest& request, const Account& account) override {
        passed.add(account.name + " " + request.password);
    }

    StepList passed;
};

/** Get the certificate for all of the tests. */
const solidvnc::tls::Credentials& credentials() {
    static const auto value = solidvnc::tls::Credentials::generate("test-server");
    return value;
}

/** A client that signs in and waits for the picture. */
class Client : public solidvnc::SessionListener {
public:
    /**
     * Connect to a server on this computer.
     * @param port      The port.
     * @param password  The password.
     */
    explicit Client(int port, std::string password = "good")
        : password_(std::move(password)),
          session_(solidvnc::TcpStream::connect({"127.0.0.1", static_cast<std::uint16_t>(port)}), *this),
          result_(std::async(std::launch::async, [this] { return session_.run(); })) {}
    ~Client() override { session_.stop(); }

    std::optional<solidvnc::Credentials> onCredentials(const solidvnc::CredentialRequest&) override {
        return solidvnc::Credentials{"alice", password_};
    }
    bool onIdentity(const solidvnc::ServerIdentity&) override { return true; }
    void onNameChanged(const std::string& value) override {
        const std::scoped_lock lock(mutex_);
        name_ = value;
    }
    void onUpdate(const solidvnc::Framebuffer& picture, const std::vector<solidvnc::Rect>&) override {
        const std::scoped_lock lock(mutex_);
        color_ = picture.row(0)[0] & 0xFFFFFF;
        size_ = picture.size();
        changed_.notify_all();
    }

    /** Wait until the client shows the picture of the fake computer. */
    bool seesDesktop() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] {
            return color_ == FakePlatform::kColor && size_ == solidvnc::Size{FakePlatform::kWidth, FakePlatform::kHeight};
        });
    }

    void onClipboard(const std::string& text) override {
        const std::scoped_lock lock(mutex_);
        clipboard_ = text;
        changed_.notify_all();
    }

    /**
     * Wait for a text on the clipboard.
     * @param text  The text.
     */
    bool getsText(const std::string& text) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] { return clipboard_ == text; });
    }

    void onCursor(const solidvnc::CursorImage& cursor) override {
        const std::scoped_lock lock(mutex_);
        cursor_ = cursor;
        changed_.notify_all();
    }

    /**
     * Wait for a shape of the pointer.
     * @param shape  The shape.
     */
    bool getsPointer(const PointerShape& shape) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] {
            return cursor_.pixels == shape.pixels && cursor_.size == solidvnc::Size{shape.width, shape.height} &&
                   cursor_.hotspot == solidvnc::Point{shape.hotspot.x, shape.hotspot.y};
        });
    }

    /** Get the name that the server gave. */
    std::string name() {
        const std::scoped_lock lock(mutex_);
        return name_;
    }

    solidvnc::Session& session() { return session_; }

    /** Wait for the end of the session. */
    SessionResult result() { return result_.get(); }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::string password_;
    std::string name_;
    std::string clipboard_;
    solidvnc::CursorImage cursor_;
    std::uint32_t color_ = 0;
    solidvnc::Size size_;
    solidvnc::rfb::ClientSession session_;
    std::future<SessionResult> result_;
};

/** A server on a free port. */
class Fixture {
public:
    /** @param settings  The settings. */
    explicit Fixture(ServerSettings settings = {})
        : server_(onFreePort(settings), platform, doorway, credentials(), log_, "fake", &observer) {
        platform.screens = {{"gdi", true}};
        thread_ = std::thread([this] { server_.run(); });
    }
    ~Fixture() { stop(); }

    /** Stop the server. Then the test can read the values below. */
    void stop() {
        server_.stop();
        if (thread_.joinable()) thread_.join();
    }

    int port() const { return server_.port(); }

    /** Keeps the messages for the person at the computer. */
    struct Observer : ServerObserver {
        void onGuestsChanged() override {}
        void onNotice(const std::string& notice) override { notices.add(notice); }
        StepList notices;
    };

    VncServer& server() { return server_; }

    FakePlatform platform;
    OneUser doorway;
    Observer observer;
    std::string text;

private:
    /**
     * Use a port that the system selects.
     * @param settings  The settings.
     */
    static ServerSettings onFreePort(ServerSettings settings) {
        settings.port = 0;
        return settings;
    }

    ActivityLog log_{[this](std::string_view line) { text += std::string(line) + "\n"; }};
    VncServer server_;
    std::thread thread_;
};

/** Ignores the events of a desktop. */
class NoListener : public SharedDesktop::Listener {
public:
    void onProblem(const std::string&) override {}
    void onClipboard(const std::string&, SharedDesktop::User) override {}
};

/**
 * Tell if a text has a part.
 * @param text  The text.
 * @param part  The part.
 */
bool contains(const std::string& text, const std::string& part) { return text.find(part) != text.npos; }

}  // namespace

TEST_CASE("a client signs in, sees the desktop and controls it") {
    Fixture f;
    {
        Client client(f.port());
        REQUIRE(client.seesDesktop());
        CHECK(client.name() == "fake");
        client.session().sendPointer({5, 6}, solidvnc::kLeftButton);
        client.session().sendKey(65, true);
        client.session().stop();
        client.result();
    }
    f.stop();
    // The server receives a message before it sees the end of the connection.
    CHECK(f.platform.steps.list() == Steps{"move 5,6", "+button 1", "+key 65", "-key 65", "-button 1"});
    CHECK(contains(f.text, " connected address=\"127.0.0.1\" user=\"alice\""));
    CHECK(contains(f.text, " disconnected address=\"127.0.0.1\" user=\"alice\""));
}

TEST_CASE("the server releases the keys if it stops first") {
    Fixture f;
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    client.session().sendKey(65, true);
    client.session().sendPointer({5, 6}, solidvnc::kLeftButton);
    REQUIRE(f.platform.steps.waitFor(3));
    f.stop();
    CHECK(f.platform.steps.list() == Steps{"+key 65", "move 5,6", "+button 1", "-key 65", "-button 1"});
}

TEST_CASE("the server gives the sign-in to the logon screen only if the user can use the keyboard") {
    ServerSettings settings;
    Steps expected;
    SUBCASE("a user with all permissions") { expected = {"alice good"}; }
    SUBCASE("a user who can only view") { settings.permissions = "alice:view"; }
    SUBCASE("the setting is off") { settings.passSignIn = false; }
    Fixture f(settings);
    {
        Client client(f.port());
        REQUIRE(client.seesDesktop());
        client.session().stop();
        client.result();
    }
    f.stop();
    CHECK(f.doorway.passed.list() == expected);
}

TEST_CASE("the window sees the users and can disconnect one") {
    Fixture f;
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    REQUIRE(f.observer.notices.waitFor(1));
    const auto guests = f.server().guests();
    REQUIRE(guests.size() == 1);
    CHECK(guests[0].user == "alice");
    CHECK(guests[0].address == "127.0.0.1");
    f.server().disconnect(guests[0].number + 1);
    CHECK(f.server().guests().size() == 1);
    f.server().disconnect(guests[0].number);
    client.result();
    REQUIRE(f.observer.notices.waitFor(2));
    CHECK(f.server().guests().empty());
    CHECK(f.observer.notices.list() == Steps{"alice (127.0.0.1) connected.", "alice (127.0.0.1) disconnected."});
}

TEST_CASE("the users and the computer share the clipboard") {
    Fixture f;
    Client first(f.port());
    Client second(f.port());
    REQUIRE(first.seesDesktop());
    REQUIRE(second.seesDesktop());
    REQUIRE(f.platform.messages.waitFor(2));
    f.platform.copy("from the computer");
    CHECK(first.getsText("from the computer"));
    CHECK(second.getsText("from the computer"));
    first.session().sendClipboard("from a user");
    CHECK(second.getsText("from a user"));
    CHECK(f.platform.steps.list() == Steps{"clipboard from a user"});
}

TEST_CASE("a user without the permission cannot use the clipboard") {
    ServerSettings settings;
    settings.permissions = "alice:view+keyboard";
    Fixture f(settings);
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    client.session().sendClipboard("secret");
    client.session().sendKey(65, true);
    REQUIRE(f.platform.steps.waitFor(1));
    CHECK(f.platform.steps.list() == Steps{"+key 65"});
}

TEST_CASE("each user gets the shape of the pointer") {
    Fixture f;
    const PointerShape arrow{2, 2, {1, 1}, {0xFF000000, 0, 0, 0xFFFFFFFF}};
    const PointerShape beam{1, 2, {0, 1}, {0xFF102030, 0xFF405060}};
    f.platform.pointer.set(arrow);
    Client first(f.port());
    CHECK(first.getsPointer(arrow));
    f.platform.pointer.set(beam);
    CHECK(first.getsPointer(beam));
    Client second(f.port());
    CHECK(second.getsPointer(beam));
}

TEST_CASE("the person at the computer sees a message") {
    Fixture f;
    { REQUIRE(Client(f.port()).seesDesktop()); }
    REQUIRE(f.platform.messages.waitFor(2));
    CHECK(f.platform.messages.list() ==
          Steps{"alice (127.0.0.1) connected.", "alice (127.0.0.1) disconnected."});
}

TEST_CASE("the server refuses a wrong password") {
    Fixture f;
    CHECK(Client(f.port(), "bad").result().reason == EndReason::AuthenticationFailed);
    f.stop();
    CHECK(contains(f.text, " sign-in-failed address=\"127.0.0.1\""));
    CHECK_FALSE(contains(f.text, "bad"));
}

TEST_CASE("the server closes the connection of an address that the rules refuse") {
    ServerSettings settings;
    settings.addresses = "-*";
    Fixture f(settings);
    CHECK(Client(f.port()).result().reason != EndReason::Stopped);
    f.stop();
    CHECK(contains(f.text, " refused address=\"127.0.0.1\""));
}

TEST_CASE("the person at the computer refuses") {
    ServerSettings settings;
    settings.approval = Approval::Always;
    Fixture f(settings);
    const SessionResult result = Client(f.port()).result();
    CHECK(contains(result.message, "The person at the computer did not accept"));
}

TEST_CASE("a user that can only see has no control") {
    ServerSettings settings;
    settings.permissions = "alice:view";
    Fixture f(settings);
    {
        Client client(f.port());
        REQUIRE(client.seesDesktop());
        client.session().sendKey(65, true);
        client.session().stop();
        client.result();
    }
    f.stop();
    CHECK(f.platform.steps.list().empty());
}

TEST_CASE("two users share one desktop, and the changes end after the last one") {
    ServerSettings settings;
    settings.blankScreen = true;
    settings.lastUser = LastUserAction::Lock;
    Fixture f(settings);
    {
        Client first(f.port());
        REQUIRE(first.seesDesktop());
        Client second(f.port());
        REQUIRE(second.seesDesktop());
    }
    f.stop();
    CHECK(f.platform.steps.list() == Steps{"+blank", "lock", "-blank"});
}

TEST_CASE("a client learns that privacy mode is not complete") {
    ServerSettings settings;
    settings.removeBackground = true;
    Fixture f(settings);
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    CHECK(client.name().starts_with("fake - "));
}

TEST_CASE("a client gets the cause if the server cannot read the screen") {
    Fixture f;
    f.stop();
    FakePlatform platform;
    platform.screens = {{"gdi", false}};
    NoListener listener;
    SharedDesktop desktop(platform, {}, "fake", listener);
    CHECK_THROWS_WITH_AS(desktop.join(Permission::Normal), doctest::Contains("gdi: closed"), NotAvailable);
}

TEST_CASE("the server stops while a client is connected") {
    Fixture f;
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    f.stop();
    CHECK(client.result().reason == EndReason::ServerClosed);
}
