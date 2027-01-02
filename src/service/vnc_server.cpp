// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "vnc_server.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <future>
#include <map>
#include <numeric>
#include <optional>
#include <utility>

#include "network_cards.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/** The time after which the server knows the functions of a new client. */
constexpr auto kTimeToKnow = 5s;

constexpr const char* kTooMany = "There are too many connections.";

/** The time for which a new client waits for the video functions of this computer. */
constexpr auto kTimeForVideo = 3s;

/** The permissions for the functions between two SolidVNC computers. */
constexpr std::pair<Permission, Feature> kFeatures[] = {{Permission::Chat, Feature::Chat},
                                                       {Permission::Sound, Feature::Sound},
                                                       {Permission::Record, Feature::Recording},
                                                       {Permission::Print, Feature::Printing},
                                                       {Permission::SendFiles, Feature::FilesToServer},
                                                       {Permission::GetFiles, Feature::FilesToClient}};

/**
 * Get the functions that a user can have.
 * @param permission  The permissions of the user.
 * @param printing    This computer has a print system.
 */
Feature featuresOf(Permission permission, bool printing) {
    Feature features = Feature::None;
    for (const auto& [item, feature] : kFeatures) {
        if (permits(permission, item) && (printing || feature != Feature::Printing)) features = features | feature;
    }
    return features;
}

/**
 * Start to get the video functions of this computer. The system can use some seconds to load them,
 * and a client must not wait for this.
 * @param on  False to use no video.
 */
std::shared_future<const video::VideoCodec*> findVideo(bool on) {
    return std::async(on ? std::launch::async : std::launch::deferred,
                      [on] { return on ? video::systemCodec() : nullptr; });
}

}  // namespace

/** A workplace, and the sessions that use it. The mutex of the server protects users and closing. */
struct VncServer::Place {
    /**
     * Prepare the workplace.
     * @param server    The server.
     * @param platform  The computer.
     * @param user      The user of an own desktop, or an empty text for the shared desktop.
     */
    Place(VncServer& server, Platform& platform, std::string user)
        : owner(std::move(user)),
          workplace(std::make_unique<Workplace>(server.settings_, platform, server.log_, server.name_, owner, server.observer_)) {}

    /**
     * Prepare the workplace of an own desktop, and operate it in a thread.
     * @param server    The server.
     * @param platform  The desktop.
     * @param user      The user.
     */
    Place(VncServer& server, std::unique_ptr<Platform> platform, std::string user) : Place(server, *platform, std::move(user)) {
        own = std::move(platform);
        thread = std::thread([this] { workplace->run(); });
    }

    ~Place() { close(); }

    /** End the workplace. The function waits for its threads, and for the programs that the platform uses. */
    void close() {
        if (!workplace) return;
        workplace->stop();
        if (thread.joinable()) thread.join();
        workplace->endRecording();
        workplace.reset();
        own.reset();
    }

    /** Tell if a session can enter. The user of a desktop that ended must wait for a new one. */
    bool open() const { return !closing && workplace->endCause().empty(); }

    const std::string owner;
    int users = 0;         ///< The number of sessions.
    bool closing = false;  ///< No session can enter now.
    std::unique_ptr<Platform> own;  ///< Null for the shared desktop.
    std::unique_ptr<Workplace> workplace;
    std::thread thread;
};

/** One client, from the first byte to the end of its connection. */
class VncServer::Guest : public Workplace::Member, private FileExchangeEvents<rfb::ServerListener> {
public:
    /**
     * Start the session.
     * @param server   The server.
     * @param stream   The connection.
     * @param address  The address of the client.
     * @param number   The number of the connection.
     */
    Guest(VncServer& server, std::unique_ptr<Stream> stream, std::string address, int number)
        : server_(server),
          number_(number),
          address_(std::move(address)),
          computer_(computerOf(address_)),
          session_(std::move(stream), server.noScreen_, server.credentials_, *this, server.sessionOptions()),
          thread_([this] { operate(); }) {}

    /** Stop the session and wait for its end. */
    ~Guest() override {
        session_.stop();
        thread_.join();
    }

    void stop() override { session_.stop(); }

    void sendClipboard(const std::string& text, SharedDesktop::User author) override {
        if (connected_ && sharesClipboard() && *user_ != author) session_.sendClipboard(text);
    }

    bool sendChat(const std::string& text, const std::string& sender = {}) override {
        return connected_ && session_.sendChat(text, sender);
    }

    void sendSound(const SoundSamples& samples) override {
        if (connected_) session_.sendSound({SoundCapture::kRate, SoundCapture::kChannels}, samples);
    }

    bool sendFiles(const std::vector<FileToSend>& files) override {
        if (!connected_ || ended_ || !has(session_.features(), Feature::FilesToClient)) return false;
        for (const FileToSend& file : files) workplace().files().send(filePeer_, file);
        return true;
    }

    bool sendPrintJob(const FileToSend& file) override {
        if (!connected_ || ended_) return false;
        workplace().files().send(filePeer_, file);
        return true;
    }

    bool tellRecording(bool on) override {
        if (!connected_ || ended_ || recordingTold_ == on) return false;
        if (session_.announceRecording(on) == RecordingNotice::Told || !on) {
            recordingTold_ = on;
            return false;
        }
        if (Clock::now() - connectTime_.load() < kTimeToKnow) return false;
        return recordingTold_ = true;
    }

    bool connected() const override { return connected_ && !ended_; }

    const std::string& user() const override { return visitor_.account.shownName(); }

    int number() const override { return number_; }

    /** Tell if the user did not complete the sign-in, and the server still waits for this. */
    bool waiting() const { return waiting_ && !ended_; }

    /** Get the computer of the client. */
    const IpAddress& computer() const { return computer_; }

    /** Stop a session that waits for the sign-in. */
    void dismiss() {
        if (!waiting_.exchange(false)) return;
        server_.log_.add({Activity::Refused, address_, {}, kTooMany});
        session_.stop();
    }

    /** Tell if the session ended. */
    bool ended() const { return ended_; }

    /** Get the time since the last input, or zero before the user is connected. */
    Clock::duration idleTime() const { return connected_ ? Clock::now() - lastInput_.load() : Clock::duration::zero(); }

private:
    /** Get the workplace. Use this function only after the sign-in. */
    Workplace& workplace() const { return *place_->workplace; }

    /**
     * Refuse the user, and write the cause to the log.
     * @param cause  The cause. The user also sees it.
     */
    rfb::Decision refuse(const std::string& cause) {
        server_.log_.add({Activity::Refused, address_, visitor_.account.name, cause});
        return rfb::Decision::refuse(cause);
    }

    /** Operate the session until it ends. */
    void operate() {
        const SessionResult result = session_.run();
        forgetSignIn();
        leaveFiles();
        if (user_) workplace().desktop().leave(*user_);
        if (connected_) {
            const std::string cause = result.message.empty() ? workplace().endCause() : result.message;
            server_.log_.add({Activity::Disconnected, address_, visitor_.account.name, cause});
            workplace().removePresent(number_);
            workplace().tellPerson(visitor_, "disconnected");
        }
        if (place_) {
            workplace().remove(*this);
            server_.leave(*place_);
        }
        ended_ = true;
        server_.changed_.notify_all();
    }

    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override {
        const auto visitor = attempt.method() == rfb::SignInMethod::UserName ? checkPassword(attempt) : checkToken(attempt);
        // The text is the same for each cause. A stranger must not learn which names exist.
        if (!visitor) return rfb::Decision::refuse("The server did not accept the sign-in.");
        visitor_ = *visitor;
        protection_ = attempt.security().name;
        try {
            place_ = &server_.enter(visitor_.account);
        } catch (const std::exception& error) {
            return refuse(error.what());
        }
        waiting_ = false;
        workplace().add(*this);
        session_.setScreen(workplace().desktop().screen());
        joinFiles(workplace().files(), session_.files(), user(), true);
        filePeer_ = filePeer();
        session_.permit(featuresOf(visitor_.permission, workplace().prints()));
        session_.setNetworkCards(networkCards());
        return rfb::Decision::accept();
    }

    /**
     * Keeps an exception of the connection. The session must get it, and not
     * the functions of the system that are between the two.
     */
    class Passage {
    public:
        /**
         * Call a function of the session.
         * @param function  The function.
         */
        template <typename Function>
        auto call(Function function) {
            try {
                return function();
            } catch (...) {
                stopped_ = std::current_exception();
                throw;
            }
        }

        /** Throw the exception again, if there was one. */
        void finish() {
            if (stopped_) std::rethrow_exception(stopped_);
        }

    private:
        std::exception_ptr stopped_;
    };

    /**
     * Examine a user name and a password.
     * @param attempt  The data from the client.
     * @return The user, or nothing to refuse.
     */
    std::optional<Visitor> checkPassword(const rfb::SignInAttempt& attempt) {
        SignInRequest request{attempt.userName(), attempt.password(), address_};
        Passage passage;
        request.ask = [&](const SignInQuestions& questions) { return passage.call([&] { return attempt.ask(questions); }); };
        auto visitor = server_.gate_.signIn(request);
        request.ask = nullptr;
        if (visitor && server_.settings_.passSignIn && permits(visitor->permission, Permission::Keyboard)) {
            signIn_ = std::move(request);
        }
        wipe(request.password);
        passage.finish();
        return visitor;
    }

    /**
     * Examine a single sign-on.
     * @param attempt  The data from the client.
     * @return The user, or nothing to refuse.
     */
    std::optional<Visitor> checkToken(const rfb::SignInAttempt& attempt) {
        const TokenType type = attempt.method() == rfb::SignInMethod::Kerberos ? TokenType::Kerberos : TokenType::OpenIdConnect;
        Passage passage;
        const auto exchange = [&](std::span<const std::uint8_t> answer) {
            return passage.call([&] { return attempt.continueToken(answer); });
        };
        auto visitor = server_.gate_.signIn(address_, [&] {
            return server_.singleSignOn_.check(type, attempt.token(), attempt.binding(), exchange);
        });
        passage.finish();
        return visitor;
    }

    rfb::Decision onApprove() override {
        if (!server_.gate_.approve(visitor_)) {
            return rfb::Decision::refuse("The person at the computer did not accept the connection.");
        }
        try {
            user_ = workplace().desktop().join(visitor_.permission);
        } catch (const std::exception& error) {
            return refuse(error.what());
        }
        return rfb::Decision::accept();
    }

    void onConnected(bool) override {
        // The client can ask to disconnect the others. The permissions decide who
        // can work, thus the server ignores this request.
        lastInput_ = Clock::now();
        connectTime_ = Clock::now();
        connected_ = true;
        server_.log_.add({Activity::Connected, address_, visitor_.account.name, protection_});
        workplace().addPresent({number_, user(), address_, session_.features(), filePeer_});
        workplace().tellPerson(visitor_, "connected");
        server_.changed_.notify_all();
        passSignIn();
    }

    void onKey(std::uint32_t keysym, bool down) override {
        lastInput_ = Clock::now();
        workplace().desktop().key(*user_, keysym, down);
    }

    void onPointer(solidvnc::Point position, std::uint8_t buttons) override {
        lastInput_ = Clock::now();
        workplace().desktop().pointer(*user_, {position.x, position.y}, buttons);
    }

    void onClipboard(const std::string& text) override {
        if (sharesClipboard()) workplace().desktop().setClipboard(*user_, text);
    }

    void onFeaturesChanged() override {
        FileExchangeEvents::onFeaturesChanged();
        workplace().setFeatures(number_, session_.features());
    }

    void onPrinterChanged(const Printer& printer) override {
        FileExchangeEvents::onPrinterChanged(printer);
        workplace().setPrinter(number_, printer);
    }

    void onRecordingChanged(bool on) override { workplace().setRecords(number_, on); }

    void onChat(const std::string& text, const std::string&) override { workplace().passChat(*this, text); }

    /** Use the password for the logon screen, and then remove it from the memory. */
    void passSignIn() {
        if (!signIn_) return;
        try {
            server_.doorway_.passSignIn(*signIn_, visitor_.account);
        } catch (const std::exception& error) {
            workplace().onProblem(error.what());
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
    const IpAddress computer_;
    Visitor visitor_;
    Place* place_ = nullptr;  ///< It is null before the sign-in.
    std::string protection_;
    std::optional<SignInRequest> signIn_;  ///< Only until the user is connected.
    std::optional<SharedDesktop::User> user_;
    std::atomic<Clock::time_point> lastInput_{};
    std::atomic<PeerNumber> filePeer_{0};  ///< The number of the connection at the file exchange.
    std::atomic<Clock::time_point> connectTime_{};
    bool recordingTold_ = false;  ///< The user knows about the recording. The mutex of the server protects it.
    std::atomic<bool> connected_{false};
    std::atomic<bool> ended_{false};
    std::atomic<bool> waiting_{true};  ///< The sign-in is not complete.
    rfb::ServerSession session_;
    std::thread thread_;  ///< The last member, because it uses all of the others.
};

VncServer::VncServer(const ServerSettings& settings, DesktopSource* desktops, Doorway& doorway,
                     const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
                     ServerObserver* observer)
    : settings_(settings),
      desktops_(desktops),
      doorway_(doorway),
      credentials_(credentials),
      log_(log),
      name_(name),
      observer_(observer),
      gate_(settings, doorway, log),
      singleSignOn_(settings),
      listener_({"", static_cast<std::uint16_t>(settings.port)}),
      video_(findVideo(settings.video)) {
    for (const std::string& problem : singleSignOn_.problems()) log_.add({Activity::Problem, {}, {}, problem});
}

VncServer::VncServer(const ServerSettings& settings, Platform& platform, Doorway& doorway,
                     const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
                     ServerObserver* observer)
    : VncServer(settings, nullptr, doorway, credentials, log, name, observer) {
    shared_ = &places_.emplace_back(*this, platform, std::string());
}

VncServer::VncServer(const ServerSettings& settings, DesktopSource& desktops, Doorway& doorway,
                     const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
                     ServerObserver* observer)
    : VncServer(settings, &desktops, doorway, credentials, log, name, observer) {}

VncServer::~VncServer() { stop(); }

rfb::ServerOptions VncServer::sessionOptions() const {
    rfb::ServerOptions options;
    options.acceptUserName = settings_.password;
    options.tokens = singleSignOn_.methods();
    switch (settings_.encryption) {
        case Encryption::Require256: options.minimumKeyBits = 256; break;
        case Encryption::Require: options.minimumKeyBits = 128; break;
        case Encryption::Optional: options.minimumKeyBits = 0; break;
    }
    // A damaged installation must not stop the connections.
    if (video_.wait_for(kTimeForVideo) != std::future_status::timeout) options.video = video_.get();
    return options;
}

VncServer::Place& VncServer::enter(const Account& account) {
    std::unique_lock lock(mutex_);
    const auto users = [](std::size_t sum, const Place& item) { return sum + static_cast<std::size_t>(item.users); };
    if (std::accumulate(places_.begin(), places_.end(), std::size_t{0}, users) >= kMaxConnections) throw NotAvailable(kTooMany);
    Place* place = shared_;
    if (!place) {
        const auto find = [&] { return std::ranges::find(places_, account.name, &Place::owner); };
        // The old workplace of the user must release the desktop first.
        changed_.wait(lock, [&] { return stopped_ || find() == places_.end() || find()->open(); });
        if (stopped_) throw NotAvailable("The server stops.");
        const auto found = find();
        if (found != places_.end()) {
            place = &*found;
        } else {
            const auto problem = [this](const std::string& text) { log_.add({Activity::Problem, {}, {}, text}); };
            place = &places_.emplace_back(*this, desktops_->open(account, settings_, problem), account.name);
        }
    }
    ++place->users;
    return *place;
}

void VncServer::leave(Place& place) {
    {
        const std::scoped_lock lock(mutex_);
        --place.users;
    }
    changed_.notify_all();
}

void VncServer::removePlaces(std::unique_lock<std::mutex>& lock) {
    for (auto place = places_.begin(); place != places_.end();) {
        if (&*place == shared_ || place->users > 0) {
            ++place;
            continue;
        }
        // Keep the item until the desktop is free, so that its user waits in enter().
        place->closing = true;
        lock.unlock();
        place->close();
        lock.lock();
        place = places_.erase(place);
        changed_.notify_all();
    }
}

std::vector<Workplace*> VncServer::workplaces() {
    std::vector<Workplace*> result;
    for (const Place& place : places_) {
        if (!place.closing) result.push_back(place.workplace.get());
    }
    return result;
}

std::vector<GuestInfo> VncServer::guests() {
    const std::scoped_lock lock(mutex_);
    std::vector<GuestInfo> result;
    for (Workplace* const workplace : workplaces()) std::ranges::move(workplace->guests(), std::back_inserter(result));
    return result;
}

bool VncServer::records() {
    const std::scoped_lock lock(mutex_);
    return std::ranges::any_of(workplaces(), &Workplace::records);
}

void VncServer::record(bool on) {
    const std::scoped_lock lock(mutex_);
    bool used = false;
    for (Workplace* const workplace : workplaces()) used = workplace->record(on) || used;
    if (on && !used) throw NotAvailable("No user is connected.");
    changed_.notify_all();
}

void VncServer::chat(const std::string& text) {
    if (text.size() > kMaxChat) throw NotAvailable("The message is too long.");
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (Workplace* const workplace : workplaces()) sent = workplace->chat(text) || sent;
    if (!sent) throw NotAvailable("No connected user can get chat messages.");
}

void VncServer::sendFiles(int guest, const std::vector<FileToSend>& files) {
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (Workplace* const workplace : workplaces()) sent = workplace->sendFiles(guest, files) || sent;
    if (!sent) throw NotAvailable("No connected user can get files.");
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
    if (shared_) {
        shared_->workplace->run();
    } else {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return stopped_; });
    }
    stop();
    acceptor.join();
    watcher.join();
    // A shared desktop does no more work, thus the sessions end quickly.
    std::list<std::unique_ptr<Guest>> guests;
    {
        // A session that ends uses the mutex, thus do not wait for it here.
        const std::scoped_lock lock(mutex_);
        guests.swap(guests_);
    }
    for (const auto& guest : guests) guest->stop();
    guests.clear();
    {
        std::unique_lock lock(mutex_);
        removePlaces(lock);
    }
    log_.add({Activity::Stopped, {}, {}, {}});
}

void VncServer::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
    listener_.stop();
    gate_.stop();
    if (shared_) shared_->workplace->stop();
}

void VncServer::acceptGuests() {
    for (;;) {
        try {
            auto stream = listener_.accept();
            if (!stream) return;
            const std::string address = stream->remote().host;
            if (gate_.permitsAddress(address)) welcome(std::move(stream), address);
        } catch (const std::exception& error) {
            // The system can have no more sockets or threads for a short time.
            log_.add({Activity::Problem, {}, {}, error.what()});
            std::unique_lock lock(mutex_);
            if (changed_.wait_for(lock, 1s, [&] { return stopped_; })) return;
        }
    }
}

void VncServer::welcome(std::unique_ptr<Stream> stream, const std::string& address) {
    const std::scoped_lock lock(mutex_);
    if (stopped_) return;
    // A connection that the server stops can need some time to end.
    if (guests_.size() >= kMaxConnections + 2 * kMaxWaiting) {
        log_.add({Activity::Refused, address, {}, kTooMany});
        return;
    }
    if (std::ranges::count_if(guests_, [](const auto& guest) { return guest->waiting(); }) >= static_cast<std::ptrdiff_t>(kMaxWaiting)) {
        dismissWaiting();
    }
    guests_.push_back(std::make_unique<Guest>(*this, std::move(stream), address, ++lastNumber_));
}

void VncServer::dismissWaiting() {
    std::map<IpAddress, int> counts;
    for (const auto& guest : guests_) {
        if (guest->waiting()) ++counts[guest->computer()];
    }
    const auto most = std::ranges::max_element(counts, {}, [](const auto& item) { return item.second; });
    if (most == counts.end()) return;
    const auto oldest = std::ranges::find_if(guests_, [&](const auto& guest) { return guest->waiting() && guest->computer() == most->first; });
    // The sign-in of this connection can end at the same time.
    if (oldest != guests_.end()) (*oldest)->dismiss();
}

void VncServer::watchGuests() {
    const auto limit = std::chrono::minutes(settings_.idleMinutes);
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        changed_.wait_for(lock, 1s);
        guests_.remove_if([](const auto& guest) { return guest->ended(); });
        removePlaces(lock);
        // Only this thread removes workplaces, thus the list stays correct without the lock.
        const auto places = workplaces();
        lock.unlock();
        for (Workplace* const workplace : places) workplace->maintain();
        lock.lock();
        if (limit == 0min) continue;
        for (const auto& guest : guests_) {
            if (guest->idleTime() >= limit) guest->stop();
        }
    }
    const auto places = workplaces();
    lock.unlock();
    for (Workplace* const workplace : places) workplace->endRecording();
}

}  // namespace solidvnc::server
