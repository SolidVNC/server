// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "vnc_server.h"

#include <chrono>
#include <optional>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/rfb/server_session.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * Get the protocol options for the settings.
 * @param settings  The settings.
 */
rfb::ServerOptions protocolOptions(const ServerSettings& settings) {
    rfb::ServerOptions options;
    switch (settings.encryption) {
        case Encryption::Require256: options.minimumKeyBits = 256; break;
        case Encryption::Require: options.minimumKeyBits = 128; break;
        case Encryption::Optional: options.minimumKeyBits = 0; break;
    }
    return options;
}

}  // namespace

/** One client, from the first byte to the end of its connection. */
class VncServer::Guest : private rfb::ServerListener {
public:
    /**
     * Start the session.
     * @param server  The server.
     * @param stream  The connection.
     * @param number  The number of the connection.
     */
    Guest(VncServer& server, std::unique_ptr<TcpStream> stream, int number)
        : server_(server),
          number_(number),
          address_(stream->remote().host),
          session_(std::move(stream), server.desktop_.screen(), server.credentials_, *this,
                   protocolOptions(server.settings_)),
          thread_([this] { operate(); }) {}

    /** Stop the session and wait for its end. */
    ~Guest() override {
        session_.stop();
        thread_.join();
    }

    /** Stop the session. The function does not wait. */
    void stop() { session_.stop(); }

    /**
     * Send the text of the clipboard, if the user has the permission.
     * @param text    The text.
     * @param author  The user who sent the text. This user already has it.
     */
    void sendClipboard(const std::string& text, SharedDesktop::User author) {
        if (connected_ && sharesClipboard() && *user_ != author) session_.sendClipboard(text);
    }

    /**
     * Send a chat message. The function does not wait.
     * @param text    The text.
     * @param sender  The user who wrote it, or an empty text for the person at the computer.
     * @return False if the user cannot chat.
     */
    bool sendChat(const std::string& text, const std::string& sender = {}) {
        return connected_ && session_.sendChat(text, sender);
    }

    /** Get the name of the user. Use this function only after the user is connected. */
    const std::string& user() const { return visitor_.account.name; }

    /** Get the number of the connection. */
    int number() const { return number_; }

    /** Tell if the session ended. */
    bool ended() const { return ended_; }

    /** Get the time since the last input, or zero before the user is connected. */
    Clock::duration idleTime() const { return connected_ ? Clock::now() - lastInput_.load() : Clock::duration::zero(); }

private:
    /** Operate the session until it ends. */
    void operate() {
        const SessionResult result = session_.run();
        forgetSignIn();
        if (user_) server_.desktop_.leave(*user_);
        if (connected_) {
            server_.log_.add({Activity::Disconnected, address_, visitor_.account.name, result.message});
            server_.removePresent(number_);
            server_.tellPerson(visitor_, "disconnected");
        }
        ended_ = true;
        server_.changed_.notify_all();
    }

    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override {
        SignInRequest request{attempt.userName(), attempt.password(), address_};
        const auto visitor = server_.gate_.signIn(request);
        if (visitor && server_.settings_.passSignIn && permits(visitor->permission, Permission::Keyboard)) {
            signIn_ = std::move(request);
        }
        wipe(request.password);
        // The text is the same for each cause. A stranger must not learn which names exist.
        if (!visitor) return rfb::Decision::refuse("The server did not accept the user name and the password.");
        visitor_ = *visitor;
        protection_ = attempt.security().name;
        session_.permit(permits(visitor_.permission, Permission::Chat) ? Feature::Chat : Feature::None);
        return rfb::Decision::accept();
    }

    rfb::Decision onApprove() override {
        if (!server_.gate_.approve(visitor_)) {
            return rfb::Decision::refuse("The person at the computer did not accept the connection.");
        }
        try {
            user_ = server_.desktop_.join(visitor_.permission);
        } catch (const std::exception& error) {
            server_.log_.add({Activity::Refused, address_, visitor_.account.name, error.what()});
            return rfb::Decision::refuse(error.what());
        }
        return rfb::Decision::accept();
    }

    void onConnected(bool) override {
        // The client can ask to disconnect the others. The permissions decide who
        // can work, thus the server ignores this request.
        lastInput_ = Clock::now();
        connected_ = true;
        server_.log_.add({Activity::Connected, address_, visitor_.account.name, protection_});
        server_.addPresent({number_, visitor_.account.name, address_, has(session_.features(), Feature::Chat)});
        server_.tellPerson(visitor_, "connected");
        passSignIn();
    }

    void onKey(std::uint32_t keysym, bool down) override {
        lastInput_ = Clock::now();
        server_.desktop_.key(*user_, keysym, down);
    }

    void onPointer(solidvnc::Point position, std::uint8_t buttons) override {
        lastInput_ = Clock::now();
        server_.desktop_.pointer(*user_, {position.x, position.y}, buttons);
    }

    void onClipboard(const std::string& text) override {
        if (sharesClipboard()) server_.desktop_.setClipboard(*user_, text);
    }

    void onFeaturesChanged() override { server_.setChat(number_, has(session_.features(), Feature::Chat)); }

    void onChat(const std::string& text, const std::string&) override { server_.passChat(*this, text); }

    /** Use the password for the logon screen, and then remove it from the memory. */
    void passSignIn() {
        if (!signIn_) return;
        try {
            server_.doorway_.passSignIn(*signIn_, visitor_.account);
        } catch (const std::exception& error) {
            server_.onProblem(error.what());
        }
        forgetSignIn();
    }

    /** Remove the password from the memory. */
    void forgetSignIn() {
        if (signIn_) wipe(signIn_->password);
        signIn_.reset();
    }

    /** Tell if the user can copy and paste. */
    bool sharesClipboard() const { return permits(visitor_.permission, Permission::Clipboard); }

    VncServer& server_;
    const int number_;
    const std::string address_;
    Visitor visitor_;
    std::string protection_;
    std::optional<SignInRequest> signIn_;  ///< Only until the user is connected.
    std::optional<SharedDesktop::User> user_;
    std::atomic<Clock::time_point> lastInput_{};
    std::atomic<bool> connected_{false};
    std::atomic<bool> ended_{false};
    rfb::ServerSession session_;
    std::thread thread_;  ///< The last member, because it uses all of the others.
};

VncServer::VncServer(const ServerSettings& settings, Platform& platform, Doorway& doorway,
                     const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
                     ServerObserver* observer)
    : settings_(settings),
      platform_(platform),
      doorway_(doorway),
      credentials_(credentials),
      log_(log),
      observer_(observer),
      gate_(settings, doorway, log),
      listener_({"", static_cast<std::uint16_t>(settings.port)}),
      desktop_(platform, settings, name, *this) {}

VncServer::~VncServer() { stop(); }

void VncServer::onProblem(const std::string& problem) { log_.add({Activity::Problem, {}, {}, problem}); }

void VncServer::onClipboard(const std::string& text, SharedDesktop::User author) {
    const std::scoped_lock lock(mutex_);
    for (const auto& guest : guests_) guest->sendClipboard(text, author);
}

void VncServer::tellPerson(const Visitor& visitor, const std::string& event) {
    if (!settings_.notify) return;
    const std::string text = visitor.account.name + " (" + visitor.address + ") " + event + ".";
    if (observer_) observer_->onNotice(text);
    try {
        platform_.notify("SolidVNC", text);
    } catch (const NotAvailable&) {
        // On this system, the window with the settings shows the text.
    } catch (const std::exception& error) {
        onProblem(error.what());
    }
}

void VncServer::addPresent(GuestInfo guest) {
    {
        const std::scoped_lock lock(presentMutex_);
        present_.push_back(std::move(guest));
    }
    if (observer_) observer_->onGuestsChanged();
}

void VncServer::removePresent(int number) {
    {
        const std::scoped_lock lock(presentMutex_);
        std::erase_if(present_, [&](const GuestInfo& guest) { return guest.number == number; });
    }
    if (observer_) observer_->onGuestsChanged();
}

void VncServer::setChat(int number, bool chat) {
    {
        const std::scoped_lock lock(presentMutex_);
        for (GuestInfo& guest : present_) {
            if (guest.number == number) guest.chat = chat;
        }
    }
    if (observer_) observer_->onGuestsChanged();
}

void VncServer::passChat(Guest& author, const std::string& text) {
    bool seen = observer_ && observer_->onChat(text, author.user());
    const std::scoped_lock lock(mutex_);
    for (const auto& guest : guests_) {
        if (guest.get() != &author && guest->sendChat(text, author.user())) seen = true;
    }
    if (!seen) author.sendChat("Nobody can read this message now. The window of SolidVNC Server is not open at the computer.", "SolidVNC Server");
}

void VncServer::chat(const std::string& text) {
    if (text.size() > kMaxChat) throw NotAvailable("The message is too long.");
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (const auto& guest : guests_) sent = guest->sendChat(text) || sent;
    if (!sent) throw NotAvailable("No connected user can get chat messages.");
}

std::vector<GuestInfo> VncServer::guests() {
    const std::scoped_lock lock(presentMutex_);
    return present_;
}

void VncServer::disconnect(int number) {
    const std::scoped_lock lock(mutex_);
    for (const auto& guest : guests_) {
        if (number == 0 || guest->number() == number) guest->stop();
    }
}

void VncServer::run() {
    log_.add({Activity::Started, {}, {}, "port " + std::to_string(port())});
    std::thread acceptor([this] { acceptGuests(); });
    std::thread watcher([this] { watchGuests(); });
    desktop_.run();
    stop();
    acceptor.join();
    watcher.join();
    // The desktop does no more work, thus the sessions end quickly.
    std::list<std::unique_ptr<Guest>> guests;
    {
        // A session that ends uses the mutex, thus do not wait for it here.
        const std::scoped_lock lock(mutex_);
        guests.swap(guests_);
    }
    for (const auto& guest : guests) guest->stop();
    guests.clear();
    log_.add({Activity::Stopped, {}, {}, {}});
}

void VncServer::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
    listener_.stop();
    desktop_.stop();
}

void VncServer::acceptGuests() {
    for (;;) {
        try {
            auto stream = listener_.accept();
            if (!stream) return;
            welcome(std::move(stream));
        } catch (const std::exception& error) {
            // The system can have no more sockets or threads for a short time.
            log_.add({Activity::Problem, {}, {}, error.what()});
            std::unique_lock lock(mutex_);
            if (changed_.wait_for(lock, 1s, [&] { return stopped_; })) return;
        }
    }
}

void VncServer::welcome(std::unique_ptr<TcpStream> stream) {
    const std::string address = stream->remote().host;
    if (!gate_.permitsAddress(address)) return;
    const std::scoped_lock lock(mutex_);
    if (stopped_) return;
    if (guests_.size() >= kMaxConnections) {
        log_.add({Activity::Refused, address, {}, "There are too many connections."});
        return;
    }
    guests_.push_back(std::make_unique<Guest>(*this, std::move(stream), ++lastNumber_));
}

void VncServer::watchGuests() {
    const auto limit = std::chrono::minutes(settings_.idleMinutes);
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        changed_.wait_for(lock, 1s);
        guests_.remove_if([](const auto& guest) { return guest->ended(); });
        if (limit == 0min) continue;
        for (const auto& guest : guests_) {
            if (guest->idleTime() >= limit) guest->stop();
        }
    }
}

}  // namespace solidvnc::server
