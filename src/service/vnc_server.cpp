// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "vnc_server.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <optional>
#include <utility>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/rfb/server_session.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/** The time after which the server knows the functions of a new client. */
constexpr auto kTimeToKnow = 5s;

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
 * Get the protocol options for the settings.
 * @param settings  The settings.
 * @param tokens    The single sign-on methods.
 */
rfb::ServerOptions protocolOptions(const ServerSettings& settings, const std::vector<TokenMethod>& tokens) {
    rfb::ServerOptions options;
    options.acceptUserName = settings.password;
    options.tokens = tokens;
    switch (settings.encryption) {
        case Encryption::Require256: options.minimumKeyBits = 256; break;
        case Encryption::Require: options.minimumKeyBits = 128; break;
        case Encryption::Optional: options.minimumKeyBits = 0; break;
    }
    return options;
}

}  // namespace

/** One client, from the first byte to the end of its connection. */
class VncServer::Guest : private FileExchangeEvents<rfb::ServerListener> {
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
                   protocolOptions(server.settings_, server.singleSignOn_.methods())),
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

    /**
     * Send sound. The function does not wait.
     * @param samples  The samples.
     */
    void sendSound(const SoundSamples& samples) {
        if (connected_) session_.sendSound({SoundCapture::kRate, SoundCapture::kChannels}, samples);
    }

    /**
     * Send files. The function does not wait.
     * @param files  The files.
     * @return False if the user cannot get files.
     */
    bool sendFiles(const std::vector<FileToSend>& files) {
        if (!connected_ || ended_ || !has(session_.features(), Feature::FilesToClient)) return false;
        for (const FileToSend& file : files) server_.files_.send(filePeer_, file);
        return true;
    }

    /**
     * Send a print job. The function does not wait.
     * @param file  The document with its settings.
     * @return False if the user is not connected now.
     */
    bool sendPrintJob(const FileToSend& file) {
        if (!connected_ || ended_) return false;
        server_.files_.send(filePeer_, file);
        return true;
    }

    /**
     * Tell the user that the server records the session, or does not record it now.
     * Call the function again each second, because the server does not know a new client immediately.
     * @param on  True before the start of the recording, false after its end.
     * @return True one time if the program of the user possibly does not show it.
     */
    bool tellRecording(bool on) {
        if (!connected_ || ended_ || recordingTold_ == on) return false;
        if (session_.announceRecording(on) == RecordingNotice::Told || !on) {
            recordingTold_ = on;
            return false;
        }
        if (Clock::now() - connectTime_.load() < kTimeToKnow) return false;
        return recordingTold_ = true;
    }

    /** Tell if the user is connected now. */
    bool connected() const { return connected_ && !ended_; }

    /** Get the name of the user for persons. Use this function only after the user is connected. */
    const std::string& user() const { return visitor_.account.shownName(); }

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
        leaveFiles();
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
        const auto visitor = attempt.method() == rfb::SignInMethod::UserName ? checkPassword(attempt) : checkToken(attempt);
        // The text is the same for each cause. A stranger must not learn which names exist.
        if (!visitor) return rfb::Decision::refuse("The server did not accept the sign-in.");
        visitor_ = *visitor;
        protection_ = attempt.security().name;
        joinFiles(server_.files_, session_.files(), user(), true);
        filePeer_ = filePeer();
        session_.permit(featuresOf(visitor_.permission, server_.prints_.available()));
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
        connectTime_ = Clock::now();
        connected_ = true;
        server_.log_.add({Activity::Connected, address_, visitor_.account.name, protection_});
        server_.addPresent({number_, user(), address_, session_.features(), filePeer_});
        server_.tellPerson(visitor_, "connected");
        server_.changed_.notify_all();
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

    void onFeaturesChanged() override {
        FileExchangeEvents::onFeaturesChanged();
        server_.setFeatures(number_, session_.features());
    }

    void onPrinterChanged(const Printer& printer) override {
        FileExchangeEvents::onPrinterChanged(printer);
        server_.setPrinter(number_, printer);
    }

    void onRecordingChanged(bool on) override { server_.setRecords(number_, on); }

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
    std::atomic<PeerNumber> filePeer_{0};  ///< The number of the connection at the file exchange.
    std::atomic<Clock::time_point> connectTime_{};
    bool recordingTold_ = false;  ///< The user knows about the recording. The mutex of the server protects it.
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
      singleSignOn_(settings),
      listener_({"", static_cast<std::uint16_t>(settings.port)}),
      desktop_(platform, settings, name, *this),
      recordWanted_(settings.record),
      recorder_(desktop_.screen(), settings.recordDirectory),
      sound_(platform, [this](const SoundSamples& samples) { sendSound(samples); }, [this](const std::string& text) { onProblem(text); }),
      prints_(platform.printerQueue(), [this](const ReceivedDocument& document) { return sendPrintJob(document); },
              [this](const std::string& text) { onProblem(text); }),
      printDesk_(new PrintDesk(platform.fileDesk())),
      files_(std::unique_ptr<FileDesk>(printDesk_), *this) {
    for (const std::string& problem : singleSignOn_.problems()) onProblem(problem);
}

VncServer::~VncServer() {
    stop();
    prints_.stop();
}

void VncServer::onProblem(const std::string& problem) { log_.add({Activity::Problem, {}, {}, problem}); }

void VncServer::onClipboard(const std::string& text, SharedDesktop::User author) {
    const std::scoped_lock lock(mutex_);
    for (const auto& guest : guests_) guest->sendClipboard(text, author);
}

void VncServer::tellPerson(const Visitor& visitor, const std::string& event) {
    tellPerson(visitor.account.shownName() + " (" + visitor.address + ") " + event + ".");
}

void VncServer::tellPerson(const std::string& text) {
    if (!settings_.notify) return;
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
    presentChanged();
}

void VncServer::removePresent(int number) {
    {
        const std::scoped_lock lock(presentMutex_);
        std::erase_if(present_, [&](const GuestInfo& guest) { return guest.number == number; });
    }
    presentChanged();
}

void VncServer::setFeatures(int number, Feature features) {
    {
        const std::scoped_lock lock(presentMutex_);
        for (GuestInfo& guest : present_) {
            if (guest.number == number) guest.features = features;
        }
    }
    presentChanged();
}

void VncServer::setPrinter(int number, const Printer& printer) {
    {
        const std::scoped_lock lock(presentMutex_);
        for (GuestInfo& guest : present_) {
            if (guest.number == number) guest.printer = printer;
        }
    }
    presentChanged();
}

bool VncServer::sendPrintJob(const ReceivedDocument& document) {
    const std::scoped_lock lock(mutex_);
    const auto guest = std::ranges::find_if(guests_, [&](const auto& item) { return item->number() == document.owner; });
    if (guest == guests_.end()) return false;
    printDesk_->expect(document.path);
    return (*guest)->sendPrintJob({document.path, document.settings.title, document.settings});
}

void VncServer::presentChanged() {
    {
        const std::scoped_lock lock(presentMutex_);
        // The newest user with a printer gets the print jobs.
        const auto printing = std::ranges::find_if(present_.rbegin(), present_.rend(), [](const GuestInfo& guest) { return !guest.printer.name.empty(); });
        if (printing == present_.rend()) {
            prints_.select({}, 0);
        } else {
            prints_.select(printing->printer, printing->number);
        }
        sound_.select(std::ranges::any_of(present_, [](const GuestInfo& guest) { return has(guest.features, Feature::Sound); }));
    }
    if (observer_) observer_->onGuestsChanged();
}

void VncServer::setRecords(int number, bool on) {
    std::string user, address;
    {
        const std::scoped_lock lock(presentMutex_);
        const auto guest = std::ranges::find(present_, number, &GuestInfo::number);
        if (guest == present_.end() || guest->records == on) return;
        guest->records = on;
        user = guest->user;
        address = guest->address;
    }
    log_.add({on ? Activity::RecordingStarted : Activity::RecordingStopped, address, user, {}});
    tellPerson(user + " (" + address + ") " + (on ? "records this session now." : "stopped the recording."));
    if (observer_) observer_->onGuestsChanged();
}

void VncServer::record(bool on) {
    const std::scoped_lock lock(mutex_);
    if (on && std::ranges::none_of(guests_, [](const auto& guest) { return guest->connected(); })) {
        throw NotAvailable("No user is connected.");
    }
    recordWanted_ = on;
    changed_.notify_all();
}

void VncServer::updateRecording(std::unique_lock<std::mutex>& lock) {
    if (std::ranges::none_of(guests_, [](const auto& guest) { return guest->connected(); })) {
        if (recorder_.active()) stopRecording(lock);
        recordWanted_ = settings_.record;
        return;
    }
    if (const std::string problem = recorder_.problem(); recorder_.active() && !problem.empty()) {
        onProblem(problem);
        tellPerson("The recording stopped. " + problem);
        recordWanted_ = false;
    }
    if (!recordWanted_) {
        if (recorder_.active()) stopRecording(lock);
        return;
    }
    // The users must know it before the start.
    for (const auto& guest : guests_) {
        if (guest->tellRecording(true)) {
            tellPerson("The program of " + guest->user() + " possibly does not show that the server records the session. Tell this person.");
        }
    }
    if (recorder_.active()) return;
    lock.unlock();
    try {
        desktop_.showRecording(true);
        recording_ = recorder_.start();
        log_.add({Activity::RecordingStarted, {}, {}, recording_});
        if (observer_) observer_->onGuestsChanged();
        lock.lock();
    } catch (const std::exception& error) {
        onProblem(error.what());
        tellPerson(std::string("The server cannot record the session. ") + error.what());
        lock.lock();
        recordWanted_ = false;
        for (const auto& guest : guests_) guest->tellRecording(false);
        desktop_.showRecording(false);
    }
}

void VncServer::stopRecording(std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    recorder_.stop();
    desktop_.showRecording(false);
    log_.add({Activity::RecordingStopped, {}, {}, recording_});
    if (observer_) observer_->onGuestsChanged();
    lock.lock();
    for (const auto& guest : guests_) guest->tellRecording(false);
}

void VncServer::sendSound(const SoundSamples& samples) {
    recorder_.addSound(samples);
    const std::scoped_lock lock(mutex_);
    for (const auto& guest : guests_) guest->sendSound(samples);
}

void VncServer::passChat(Guest& author, const std::string& text) {
    recorder_.addChat(text, author.user());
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
    recorder_.addChat(text, {});
}

void VncServer::sendFiles(int guest, const std::vector<FileToSend>& files) {
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (const auto& item : guests_) {
        if (guest == 0 || item->number() == guest) sent = item->sendFiles(files) || sent;
    }
    if (!sent) throw NotAvailable("No connected user can get files.");
}

void VncServer::onTransfersChanged() {
    std::vector<FileTransfer> transfers = files_.transfers();
    std::set<TransferNumber> ended;
    for (const FileTransfer& transfer : transfers) {
        if (transfer.step != TransferStep::Done && transfer.step != TransferStep::Stopped) continue;
        ended.insert(transfer.number);
        if (endedTransfers_.contains(transfer.number)) continue;
        if (transfer.print) {
            printDesk_->forget(transfer.path);
            prints_.finish(transfer.path, transfer.step == TransferStep::Done);
        }
        onTransferEnded(transfer);
    }
    endedTransfers_ = std::move(ended);
    std::erase_if(transfers, [&](const FileTransfer& transfer) { return endedTransfers_.contains(transfer.number); });
    // A folder can have many files, thus tell the person only after the last one.
    if (receivedFiles_ > 0 && std::ranges::none_of(transfers, [](const FileTransfer& transfer) { return !transfer.outgoing; })) {
        const int count = std::exchange(receivedFiles_, 0);
        tellPerson((count == 1 ? "One new file is" : std::to_string(count) + " new files are") + std::string(" in the directory for downloads."));
    }
    if (observer_) observer_->onTransfers(transfers);
}

void VncServer::onTransferEnded(const FileTransfer& transfer) {
    ActivityRecord record{transfer.print ? Activity::Printed : transfer.outgoing ? Activity::FileSent : Activity::FileReceived, {}, {}, transfer.name};
    {
        const std::scoped_lock lock(presentMutex_);
        const auto guest = std::ranges::find(present_, transfer.peer, &GuestInfo::filePeer);
        if (guest != present_.end()) {
            record.address = guest->address;
            record.user = guest->user;
        }
    }
    if (transfer.step == TransferStep::Done) {
        if (!transfer.outgoing) ++receivedFiles_;
        return log_.add(record);
    }
    if (!transfer.outgoing || transfer.reason == FileStop::Cancelled) return;
    if (observer_) observer_->onNotice(std::string("The server did not send the ") + (transfer.print ? "print job " : "file ") + transfer.name + ".");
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
        updateRecording(lock);
        if (limit == 0min) continue;
        for (const auto& guest : guests_) {
            if (guest->idleTime() >= limit) guest->stop();
        }
    }
    if (recorder_.active()) stopRecording(lock);
}

}  // namespace solidvnc::server
