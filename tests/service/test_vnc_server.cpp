// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <condition_variable>
#include <future>
#include <mutex>

#include "service/network_cards.h"
#include "service/vnc_server.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/base/disk_file.h"
#include "solidvnc/files/file_exchange.h"
#include "solidvnc/files/local_files.h"
#include "solidvnc/rfb/client_session.h"
#include "support/fake_platform.h"
#include "support/print_program.h"
#include "support/temporary_directory.h"

using namespace solidvnc::server;
using solidvnc::EndReason;
using solidvnc::SessionResult;
using Steps = std::vector<std::string>;

namespace {

/** A computer with the users "alice" and "bob", and the password "good". */
class TwoUsers : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest& request) override {
        if ((request.user != "alice" && request.user != "bob") || request.password != "good") return std::nullopt;
        return Account{request.user, {}};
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

/** The files of a client. */
class ClientFiles : private solidvnc::FileExchangeListener {
public:
    /** Get the directory for the files that the client receives. */
    const TemporaryDirectory& directory() const { return directory_; }

    solidvnc::FileExchange& exchange() { return exchange_; }

    /**
     * Wait for the end of some transfers.
     * @param count  The number of transfers.
     * @return The steps of all transfers, with the oldest one first. The list is empty if they did not end.
     */
    std::vector<solidvnc::TransferStep> waitEnded(std::size_t count) {
        std::unique_lock lock(mutex_);
        const bool ended = changed_.wait_for(lock, std::chrono::seconds(20), [&] {
            return transfers_.size() == count && std::ranges::all_of(transfers_, [](const solidvnc::FileTransfer& transfer) {
                return transfer.step == solidvnc::TransferStep::Done || transfer.step == solidvnc::TransferStep::Stopped;
            });
        });
        std::vector<solidvnc::TransferStep> steps;
        if (ended) std::ranges::transform(transfers_, std::back_inserter(steps), &solidvnc::FileTransfer::step);
        return steps;
    }

private:
    void onTransfersChanged() override {
        auto transfers = exchange_.transfers();
        const std::scoped_lock lock(mutex_);
        transfers_ = std::move(transfers);
        changed_.notify_all();
    }

    TemporaryDirectory directory_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<solidvnc::FileTransfer> transfers_;
    solidvnc::FileExchange exchange_{std::make_unique<solidvnc::LocalFiles>(directory_.path()), *this};
};

/** A client that signs in and waits for the picture. */
class Client : public solidvnc::FileExchangeEvents<solidvnc::SessionListener> {
public:
    /**
     * Connect to a server on this computer.
     * @param port      The port.
     * @param password  The password.
     * @param files     Receives and sends the files, or null. It must exist longer than the client.
     * @param user      The name of the user.
     */
    explicit Client(int port, std::string password = "good", ClientFiles* files = nullptr, std::string user = "alice")
        : user_(std::move(user)),
          password_(std::move(password)),
          session_(solidvnc::TcpStream::connect({"127.0.0.1", static_cast<std::uint16_t>(port)}), *this, withFeatures()) {
        if (files != nullptr) joinFiles(files->exchange(), *session_.files(), "server", true);
        result_ = std::async(std::launch::async, [this] { return session_.run(); });
    }
    ~Client() override {
        session_.stop();
        if (result_.valid()) result_.wait();
        leaveFiles();
    }

    using FileExchangeEvents::filePeer;

    std::optional<solidvnc::Credentials> onCredentials(const solidvnc::CredentialRequest&) override {
        return solidvnc::Credentials{user_, password_};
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

    /**
     * Wait until the client shows the picture of a fake computer.
     * @param color  The color of the picture.
     */
    bool seesDesktop(std::uint32_t color = FakePlatform::kColor) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] {
            return color_ == color && size_ == solidvnc::Size{FakePlatform::kWidth, FakePlatform::kHeight};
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

    void onFeaturesChanged() override {
        FileExchangeEvents::onFeaturesChanged();
        features.add(solidvnc::has(session_.features(), solidvnc::Feature::Chat) ? "chat" : "none");
    }
    void onChat(const std::string& text, const std::string& sender) override { chats.add(sender + ": " + text); }

    void onRecordingChanged(bool on) override { recordings.add(on ? "on" : "off"); }
    void onNetworkCards(const std::vector<solidvnc::NetworkCard>& list) override { cards.add(std::to_string(list.size())); }

    void onSound(const solidvnc::SoundFormat& format, std::span<const std::int16_t>) override {
        sounds.add(std::to_string(format.rate) + "," + std::to_string(format.channels));
    }

    StepList sounds;    ///< The format of each sound that came.
    StepList recordings;  ///< The messages that the server records.
    StepList cards;     ///< The number of network cards in each message.
    StepList features;  ///< The functions after each change.
    StepList chats;     ///< The messages that came.

    /** Get the name that the server gave. */
    std::string name() {
        const std::scoped_lock lock(mutex_);
        return name_;
    }

    solidvnc::Session& session() { return session_; }

    /** Wait for the end of the session. */
    SessionResult result() { return result_.get(); }

private:
    /** Get the options of a client that can use all functions. */
    static solidvnc::rfb::ClientOptions withFeatures() {
        solidvnc::rfb::ClientOptions options;
        options.features = solidvnc::Feature::Chat | solidvnc::Feature::Sound | solidvnc::Feature::FilesToServer | solidvnc::Feature::FilesToClient |
                           solidvnc::Feature::Recording | solidvnc::Feature::Printing;
        return options;
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    const std::string user_;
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
    /**
     * Start the server.
     * @param settings   The settings.
     * @param downloads  The directory for files, or empty.
     */
    explicit Fixture(ServerSettings settings = {}, const std::string& downloads = {})
        : platform(downloads), server_(onFreePort(settings), platform, doorway, credentials(), log_, "fake", &observer) {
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
        bool onChat(const std::string& chat, const std::string& sender) override {
            if (open) chats.add(sender + ": " + chat);
            return open;
        }
        void onTransfers(const std::vector<solidvnc::FileTransfer>&) override {}
        StepList notices;
        StepList chats;
        std::atomic<bool> open{true};  ///< A window shows the messages.
    };

    VncServer& server() { return server_; }

    /**
     * Wait until the server knows that some users can chat.
     * @param count  The number of users.
     */
    bool waitChat(std::ptrdiff_t count) {
        return waitUntil([&] {
            return std::ranges::count_if(server_.guests(), [](const GuestInfo& guest) { return solidvnc::has(guest.features, solidvnc::Feature::Chat); }) == count;
        });
    }

    /** Wait until the server records. The users get the notice before this time. */
    bool waitRecording() {
        return waitUntil([&] { return server_.records(); });
    }

    /**
     * Wait for a condition, for 5 seconds or less.
     * @param condition  Tells if the condition is true.
     * @return False if the time ended.
     */
    template <typename Condition>
    static bool waitUntil(Condition condition) {
        for (int i = 0; i < 500; ++i) {
            if (condition()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    FakePlatform platform;
    TwoUsers doorway;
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

/** Gives each user a fake computer, whose color tells its number. */
class FakeDesktops : public DesktopSource {
public:
    std::unique_ptr<Platform> open(const Account& account, const ServerSettings&, std::function<void(const std::string&)>) override {
        if (refuses) throw NotAvailable("There is no desktop.");
        opened.add(account.name);
        auto platform = std::make_unique<FakePlatform>();
        platform->screens = {{"fake", true}};
        platform->color = color(opened.list().size());
        last = platform.get();
        return platform;
    }
    void closeAll() override {}

    /**
     * Get the color of a desktop.
     * @param number  The number of the desktop, from 1.
     */
    static std::uint32_t color(std::size_t number) { return 0x111111 * static_cast<std::uint32_t>(number); }

    StepList opened;  ///< The user of each desktop.
    std::atomic<bool> refuses{false};
    std::atomic<FakePlatform*> last{nullptr};
};

/** A server that gives each user an own desktop. */
class OwnDesktops {
public:
    OwnDesktops() : server_(ownPort(), desktops, doorway_, credentials(), log_, "fake"), thread_([this] { server_.run(); }) {}
    ~OwnDesktops() {
        server_.stop();
        thread_.join();
    }

    int port() const { return server_.port(); }
    VncServer& server() { return server_; }

    FakeDesktops desktops;

private:
    /** Get the settings with a free port. */
    static ServerSettings ownPort() {
        ServerSettings settings;
        settings.port = 0;
        return settings;
    }

    TwoUsers doorway_;
    ActivityLog log_{[](std::string_view) {}};
    VncServer server_;
    std::thread thread_;
};

}  // namespace

TEST_CASE("a client signs in, sees the desktop and controls it") {
    Fixture f;
    {
        Client client(f.port());
        REQUIRE(client.seesDesktop());
        CHECK(client.name() == "fake");
        client.session().sendPointer({5, 6}, solidvnc::kLeftButton);
        client.session().sendKey(65, true);
        // The end of a connection can remove the last messages.
        REQUIRE(f.platform.steps.waitFor(3));
        client.session().stop();
        client.result();
    }
    f.stop();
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

TEST_CASE("the users and the person at the computer chat") {
    Fixture f;
    CHECK_THROWS_AS(f.server().chat("nobody"), NotAvailable);
    Client first(f.port());
    Client second(f.port());
    REQUIRE(f.waitChat(2));
    REQUIRE(first.features.waitFor(1));

    CHECK(first.session().sendChat("hello"));
    REQUIRE(f.observer.chats.waitFor(1));
    CHECK(f.observer.chats.list() == Steps{"alice: hello"});
    REQUIRE(second.chats.waitFor(1));
    CHECK(second.chats.list() == Steps{"alice: hello"});

    f.server().chat("good morning");
    REQUIRE(first.chats.waitFor(1));
    CHECK(first.chats.list() == Steps{": good morning"});
    REQUIRE(second.chats.waitFor(2));
    CHECK_THROWS_AS(f.server().chat(std::string(solidvnc::kMaxChat + 1, 'x')), NotAvailable);
}

TEST_CASE("the server records the session to a file and tells the users") {
    TemporaryDirectory directory;
    ServerSettings settings;
    settings.recordDirectory = directory.path() + "/recordings";
    const auto files = [&] {
        std::vector<std::string> names;
        for (const auto& entry : solidvnc::listDirectory(settings.recordDirectory)) names.push_back(entry.name);
        return names;
    };
    Fixture f(settings);
    CHECK_THROWS_AS(f.server().record(true), NotAvailable);
    {
        Client client(f.port());
        REQUIRE(f.waitChat(1));
        CHECK(files().empty());
        f.server().record(true);
        REQUIRE(client.recordings.waitFor(1));
        REQUIRE(f.waitRecording());
        CHECK(f.waitUntil([&] { return contains(client.name(), "records this session"); }));
        CHECK(client.session().sendChat("hello"));
        REQUIRE(f.observer.chats.waitFor(1));
        SUBCASE("the person stops the recording") {
            f.server().record(false);
            REQUIRE(client.recordings.waitFor(2));
            CHECK(client.recordings.list() == Steps{"on", "off"});
            CHECK(f.waitUntil([&] { return client.name() == "fake"; }));
        }
        SUBCASE("the last user disconnects") {}
        client.session().stop();
        client.result();
    }
    f.stop();
    REQUIRE(files().size() == 1);
    const std::string data = directory.read("recordings/" + files()[0]);
    CHECK(data.starts_with("SolidVNC session"));
    CHECK(contains(data, "hello"));
    CHECK(contains(data, "SVNCEND"));
    CHECK(contains(f.text, " recording-started detail="));
    CHECK(contains(f.text, " recording-stopped detail="));
}

TEST_CASE("the setting records each session, and a failure does not stop the session") {
    TemporaryDirectory directory;
    ServerSettings settings;
    settings.record = true;
    settings.recordDirectory = directory.path();
    SUBCASE("the directory is correct") {
        Fixture f(settings);
        Client client(f.port());
        REQUIRE(client.recordings.waitFor(1));
        CHECK(client.recordings.list() == Steps{"on"});
    }
    SUBCASE("the server cannot write") {
        settings.recordDirectory = directory.write("file", "") + "/recordings";
        Fixture f(settings);
        Client client(f.port());
        REQUIRE(client.seesDesktop());
        REQUIRE(f.observer.notices.waitFor(2));
        CHECK(contains(f.observer.notices.list().back() + f.observer.notices.list().front(), "The server cannot record the session."));
        CHECK_FALSE(f.server().records());
    }
}

TEST_CASE("the person at the computer sees that a user records the session") {
    ServerSettings settings;
    SUBCASE("with the permission") {
        settings.permissions = "alice:normal+record";
        Fixture f(settings);
        Client client(f.port());
        REQUIRE(f.waitChat(1));
        CHECK(client.session().announceRecording(true) == solidvnc::RecordingNotice::Told);
        REQUIRE(f.observer.notices.waitFor(2));
        CHECK(f.observer.notices.list().back() == "alice (127.0.0.1) records this session now.");
        CHECK(f.server().guests()[0].records);
        f.stop();
        CHECK(contains(f.text, " recording-started address=\"127.0.0.1\" user=\"alice\""));
    }
    SUBCASE("without the permission") {
        Fixture f(settings);
        Client client(f.port());
        REQUIRE(f.waitChat(1));
        REQUIRE(client.features.waitFor(1));
        CHECK(client.session().announceRecording(true) == solidvnc::RecordingNotice::NotPermitted);
    }
}

TEST_CASE("the server records the sound only while a user hears it") {
    Fixture f;
    f.platform.playing = true;
    {
        Client client(f.port());
        REQUIRE(client.sounds.waitFor(3));
        CHECK(client.sounds.list()[0] == "48000,2");
        client.session().stop();
        client.result();
    }
    REQUIRE(f.platform.steps.waitFor(2));
    CHECK(f.platform.steps.list() == Steps{"+sound", "-sound"});
}

TEST_CASE("the users and the person at the computer send files") {
    const std::string text(3'000'000, 'x');  // More than one block.
    TemporaryDirectory computer;
    Fixture f({}, computer.path());
    ClientFiles files;
    const std::string source = files.directory().write("to server.txt", text);
    Client client(f.port(), "good", &files);
    REQUIRE(f.waitChat(1));

    files.exchange().send(client.filePeer(), {source, "folder/to server.txt"});
    CHECK(files.waitEnded(1) == std::vector{solidvnc::TransferStep::Done});
    CHECK(computer.read("folder/to server.txt") == text);
    REQUIRE(f.observer.notices.waitFor(2));
    CHECK(f.observer.notices.list().back() == "One new file is in the directory for downloads.");

    f.server().sendFiles(0, {{computer.write("to client.txt", "hello"), "to client.txt"}});
    CHECK(files.waitEnded(2).back() == solidvnc::TransferStep::Done);
    CHECK(files.directory().read("to client.txt") == "hello");

    f.server().sendFiles(0, {{computer.path() + "/missing", "missing"}});
    REQUIRE(f.observer.notices.waitFor(3));
    CHECK(f.observer.notices.list().back() == "The server did not send the file missing.");
    f.stop();
    CHECK(contains(f.text, " file-received address=\"127.0.0.1\" user=\"alice\""));
    CHECK(contains(f.text, " file-sent address=\"127.0.0.1\" user=\"alice\""));
}

TEST_CASE("a program of the computer prints on the printer of the newest user") {
    TemporaryDirectory computer;
    ServerSettings settings;
    SUBCASE("the user has no permission") {
        settings.permissions = "alice:view+chat";
        Fixture f(settings, computer.path());
        Client client(f.port());
        REQUIRE(f.waitChat(1));
        client.session().setPrinter({.name = "Office"});
        client.session().stop();
        client.result();
        f.stop();
        CHECK(f.platform.printers.list() == Steps{"remove"});
    }
    SUBCASE("two users") {
        Fixture f(settings, computer.path());
        ClientFiles files;
        Client first(f.port(), "good", &files);
        REQUIRE(f.waitChat(1));
        first.session().setPrinter({.name = "Office", .pdf = true});
        REQUIRE(f.platform.printers.waitFor(2));
        const std::string added = f.platform.printers.list()[1];
        REQUIRE(added.starts_with("add Office (SolidVNC) ipp://127.0.0.1:"));
        PrintProgram program(added.substr(0, added.rfind("/ipp/")));

        const int job = program.print("application/pdf", "%PDF of the letter").number("job-id", 0);
        CHECK(files.waitEnded(1) == std::vector{solidvnc::TransferStep::Done});
        CHECK(files.directory().read("print.pdf") == "%PDF of the letter");
        CHECK(f.waitUntil([&] { return program.state(job) == 9; }));

        {
            Client second(f.port());
            REQUIRE(f.waitChat(2));
            second.session().setPrinter({.name = "Home"});
            REQUIRE(f.platform.printers.waitFor(4));
            CHECK(f.platform.printers.list()[3].starts_with("add Home (SolidVNC) "));
            second.session().stop();
            second.result();
        }
        REQUIRE(f.platform.printers.waitFor(6));
        // Each printer has its own address.
        CHECK(f.platform.printers.list()[5].starts_with("add Office (SolidVNC) "));
        CHECK(f.platform.printers.list()[5] != added);
        f.stop();
        CHECK(contains(f.text, " printed address=\"127.0.0.1\" user=\"alice\" detail=\"Letter\""));
    }
}

TEST_CASE("the server tells a user that nobody can read a message") {
    Fixture f;
    f.observer.open = false;
    Client client(f.port());
    REQUIRE(client.features.waitFor(1));
    CHECK(client.session().sendChat("hello"));
    REQUIRE(client.chats.waitFor(1));
    CHECK(contains(client.chats.list()[0], "SolidVNC Server: Nobody can read this message now."));
}

TEST_CASE("a user without the permissions cannot chat and hears no sound") {
    ServerSettings settings;
    settings.permissions = "alice:view";
    Fixture f(settings);
    f.platform.playing = true;
    Client client(f.port());
    REQUIRE(client.seesDesktop());
    CHECK_FALSE(client.session().sendChat("hello"));
    CHECK(f.server().guests()[0].features == solidvnc::Feature::None);
    CHECK_THROWS_AS(f.server().chat("hello"), NotAvailable);
    CHECK_THROWS_AS(f.server().sendFiles(0, {{"/file", "file"}}), NotAvailable);
    CHECK(client.session().files()->offer({"file", 1, 0}) == 0);
    CHECK(f.platform.steps.list().empty());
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

TEST_CASE("each user gets an own desktop") {
    OwnDesktops fixture;
    Client alice(fixture.port());
    REQUIRE(alice.seesDesktop(FakeDesktops::color(1)));
    Client bob(fixture.port(), "good", nullptr, "bob");
    REQUIRE(bob.seesDesktop(FakeDesktops::color(2)));
    // The second connection of a user shows the same desktop.
    Client tablet(fixture.port());
    REQUIRE(tablet.seesDesktop(FakeDesktops::color(1)));
    CHECK(fixture.desktops.opened.list() == Steps{"alice", "bob"});
    CHECK(fixture.server().guests().size() == 3);

    // A message goes only to the same desktop.
    REQUIRE(alice.features.waitFor(1));
    REQUIRE(bob.features.waitFor(1));
    REQUIRE(tablet.features.waitFor(1));
    REQUIRE(alice.session().sendChat("Hello"));
    REQUIRE(tablet.chats.waitFor(1));
    CHECK(bob.chats.list().empty());
}

TEST_CASE("a log-off ends the connections of this desktop only") {
    OwnDesktops fixture;
    Client bob(fixture.port(), "good", nullptr, "bob");
    REQUIRE(bob.seesDesktop(FakeDesktops::color(1)));
    {
        Client alice(fixture.port());
        REQUIRE(alice.seesDesktop(FakeDesktops::color(2)));
        fixture.desktops.last.load()->ended = true;
        alice.result();
    }
    // The new desktop starts only after the end of the old connections.
    Client again(fixture.port());
    CHECK(again.seesDesktop(FakeDesktops::color(3)));
    CHECK(fixture.server().guests().size() == 2);
}

TEST_CASE("a user without a desktop gets the cause") {
    OwnDesktops fixture;
    fixture.desktops.refuses = true;
    Client alice(fixture.port());
    CHECK(alice.result().message.find("There is no desktop.") != std::string::npos);
}

TEST_CASE("a client gets the network cards to start the computer later") {
    Fixture f;
    Client client(f.port());
    REQUIRE(client.cards.waitFor(1));
    CHECK(client.cards.list().front() == std::to_string(networkCards().size()));
}

TEST_CASE("a stranger with many connections does not stop a user") {
    Fixture f;
    std::vector<std::unique_ptr<solidvnc::TcpStream>> strangers;
    for (std::size_t i = 0; i < 2 * VncServer::kMaxWaiting; ++i) {
        strangers.push_back(solidvnc::TcpStream::connect({"127.0.0.1", static_cast<std::uint16_t>(f.server().port())}));
    }
    Client user(f.server().port());
    CHECK(user.seesDesktop());
    // The oldest connection of the stranger ended. The newest one waits.
    std::array<std::uint8_t, 64> data;
    CHECK(strangers.back()->readSome(data) == 12);
    CHECK(strangers.front()->readSome(data) <= 12);
    CHECK(strangers.front()->readSome(data) == 0);
}
