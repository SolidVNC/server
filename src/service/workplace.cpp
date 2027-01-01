// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "workplace.h"

#include <algorithm>
#include <utility>

namespace solidvnc::server {

Workplace::Workplace(const ServerSettings& settings, Platform& platform, ActivityLog& log, const std::string& name,
                     const std::string& label, ServerObserver* observer)
    : settings_(settings),
      platform_(platform),
      log_(log),
      observer_(observer),
      desktop_(platform, settings, name, *this),
      recordWanted_(settings.record),
      recorder_(desktop_.screen(), settings.recordDirectory, label),
      sound_(platform, [this](const SoundSamples& samples) { sendSound(samples); }, [this](const std::string& text) { onProblem(text); }),
      prints_(platform.printerQueue(), [this](const ReceivedDocument& document) { return sendPrintJob(document); },
              [this](const std::string& text) { onProblem(text); }),
      printDesk_(new PrintDesk(platform.fileDesk())),
      files_(std::unique_ptr<FileDesk>(printDesk_), *this) {}

Workplace::~Workplace() {
    stop();
    prints_.stop();
}

void Workplace::onProblem(const std::string& problem) { log_.add({Activity::Problem, {}, {}, problem}); }

void Workplace::onClipboard(const std::string& text, SharedDesktop::User author) {
    const std::scoped_lock lock(mutex_);
    for (Member* const guest : members_) guest->sendClipboard(text, author);
}

void Workplace::tellPerson(const Visitor& visitor, const std::string& event) {
    tellPerson(visitor.account.shownName() + " (" + visitor.address + ") " + event + ".");
}

void Workplace::tellPerson(const std::string& text) {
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

void Workplace::addPresent(GuestInfo guest) {
    {
        const std::scoped_lock lock(presentMutex_);
        present_.push_back(std::move(guest));
    }
    presentChanged();
}

void Workplace::removePresent(int number) {
    {
        const std::scoped_lock lock(presentMutex_);
        std::erase_if(present_, [&](const GuestInfo& guest) { return guest.number == number; });
    }
    presentChanged();
}

void Workplace::setFeatures(int number, Feature features) {
    {
        const std::scoped_lock lock(presentMutex_);
        for (GuestInfo& guest : present_) {
            if (guest.number == number) guest.features = features;
        }
    }
    presentChanged();
}

void Workplace::setPrinter(int number, const Printer& printer) {
    {
        const std::scoped_lock lock(presentMutex_);
        for (GuestInfo& guest : present_) {
            if (guest.number == number) guest.printer = printer;
        }
    }
    presentChanged();
}

bool Workplace::sendPrintJob(const ReceivedDocument& document) {
    const std::scoped_lock lock(mutex_);
    const auto guest = std::ranges::find_if(members_, [&](const auto& item) { return item->number() == document.owner; });
    if (guest == members_.end()) return false;
    printDesk_->expect(document.path);
    return (*guest)->sendPrintJob({document.path, document.settings.title, document.settings});
}

void Workplace::presentChanged() {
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

void Workplace::setRecords(int number, bool on) {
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

bool Workplace::inUse() const {
    return std::ranges::any_of(members_, [](const Member* member) { return member->connected(); });
}

bool Workplace::record(bool on) {
    const std::scoped_lock lock(mutex_);
    if (on && !inUse()) return false;
    recordWanted_ = on;
    return true;
}

void Workplace::maintain() {
    std::unique_lock lock(mutex_);
    updateRecording(lock);
    if (endCause().empty()) return;
    for (Member* const member : members_) member->stop();
}

void Workplace::endRecording() {
    std::unique_lock lock(mutex_);
    if (recorder_.active()) stopRecording(lock);
}

void Workplace::add(Member& member) {
    const std::scoped_lock lock(mutex_);
    members_.push_back(&member);
}

void Workplace::remove(Member& member) {
    const std::scoped_lock lock(mutex_);
    std::erase(members_, &member);
}

void Workplace::updateRecording(std::unique_lock<std::mutex>& lock) {
    if (!inUse()) {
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
    for (Member* const guest : members_) {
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
        for (Member* const guest : members_) guest->tellRecording(false);
        desktop_.showRecording(false);
    }
}

void Workplace::stopRecording(std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    recorder_.stop();
    desktop_.showRecording(false);
    log_.add({Activity::RecordingStopped, {}, {}, recording_});
    if (observer_) observer_->onGuestsChanged();
    lock.lock();
    for (Member* const guest : members_) guest->tellRecording(false);
}

void Workplace::sendSound(const SoundSamples& samples) {
    recorder_.addSound(samples);
    const std::scoped_lock lock(mutex_);
    for (Member* const guest : members_) guest->sendSound(samples);
}

void Workplace::passChat(Member& author, const std::string& text) {
    recorder_.addChat(text, author.user());
    bool seen = observer_ && observer_->onChat(text, author.user());
    const std::scoped_lock lock(mutex_);
    for (Member* const guest : members_) {
        if (guest != &author && guest->sendChat(text, author.user())) seen = true;
    }
    if (!seen) author.sendChat("Nobody can read this message now. The window of SolidVNC Server is not open at the computer.", "SolidVNC Server");
}

bool Workplace::chat(const std::string& text) {
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (Member* const member : members_) sent = member->sendChat(text) || sent;
    if (sent) recorder_.addChat(text, {});
    return sent;
}

bool Workplace::sendFiles(int guest, const std::vector<FileToSend>& files) {
    const std::scoped_lock lock(mutex_);
    bool sent = false;
    for (Member* const member : members_) {
        if (guest == 0 || member->number() == guest) sent = member->sendFiles(files) || sent;
    }
    return sent;
}

void Workplace::onTransfersChanged() {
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

void Workplace::onTransferEnded(const FileTransfer& transfer) {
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

std::vector<GuestInfo> Workplace::guests() {
    const std::scoped_lock lock(presentMutex_);
    return present_;
}

}  // namespace solidvnc::server
