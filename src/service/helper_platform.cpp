// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "helper_platform.h"

#include <condition_variable>
#include <cstring>
#include <map>
#include <thread>
#include <utility>

#include "file_messages.h"
#include "helper_channel.h"
#include "solidvnc/base/error.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr auto kAnswerTime = 10s;  ///< The maximum time for work that needs no person.

// A helper of a usual user can send wrong data. The limits protect the service.
constexpr std::uint32_t kMaxSide = 0xFFFF;
constexpr std::size_t kMaxMonitors = 64;
constexpr std::uint64_t kMaxPixels = 64ULL * 1024 * 1024;

/**
 * Add a title and a text to a request.
 * @param contents  Gets the texts.
 * @param title     The title.
 * @param text      The text.
 */
void addTexts(ByteWriter& contents, const std::string& title, const std::string& text) {
    contents.u32(static_cast<std::uint32_t>(title.size()));
    contents.text(title);
    contents.text(text);
}

}  // namespace

/** The connection to one helper. All threads can use it. */
class HelperPlatform::Link {
public:
    /**
     * Start to receive.
     * @param stream    The connection.
     * @param platform  Gets the problems of the helper, and the results for files.
     */
    Link(std::unique_ptr<Stream> stream, HelperPlatform& platform)
        : channel_(std::move(stream)), platform_(platform), thread_([this] { receive(); }) {}

    ~Link() {
        close();
        thread_.join();
    }

    /** End the connection. Each function that waits then throws an exception. */
    void close() { channel_.close(); }

    Channel& channel() { return channel_; }

    /**
     * Give work to the helper, and do not wait.
     * @param number      The number of the answer. The helper sends no answer for 0.
     * @param action      The work.
     * @param parameters  The parameters.
     */
    void order(std::uint32_t number, Action action, const ByteWriter& parameters = {}) {
        ByteWriter contents;
        contents.u32(number).u8(static_cast<std::uint8_t>(action)).bytes(parameters.data());
        channel_.send(Message::Request, contents);
    }

    /**
     * Give work to the helper, and wait for the answer.
     * @param action      The work.
     * @param parameters  The parameters.
     * @param timeout     The maximum time.
     * @return True for Yes, and false for No.
     */
    bool request(Action action, const ByteWriter& parameters = {}, std::chrono::seconds timeout = kAnswerTime) {
        std::unique_lock lock(mutex_);
        const std::uint32_t number = ++lastRequest_;
        lock.unlock();
        order(number, action, parameters);
        lock.lock();
        const bool answered = changed_.wait_for(lock, timeout, [&] { return ended_ || answers_.contains(number); });
        const auto answer = answers_.extract(number);
        if (!answer.empty()) {
            throwOutcome(answer.mapped().outcome, answer.mapped().cause);
            return answer.mapped().outcome == Outcome::Yes;
        }
        throw NotAvailable(answered ? "The desktop closed." : "The desktop does not answer.");
    }

    /**
     * Get the changes of the screen.
     * @param image    Gets the full picture.
     * @param timeout  The maximum time that the helper waits for a change.
     * @return False if the screen did not change.
     */
    bool grab(Image& image, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        grabbed_.reset();
        lock.unlock();
        ByteWriter contents;
        contents.u32(static_cast<std::uint32_t>(timeout.count()));
        channel_.send(Message::Grab, contents);
        lock.lock();
        // A permission prompt of the system can use much time.
        changed_.wait_for(lock, timeout + 60s, [&] { return ended_ || grabbed_; });
        if (!grabbed_) throw NotAvailable("The desktop closed.");
        throwOutcome(grabbed_->outcome, grabbed_->cause);
        if (grabbed_->outcome != Outcome::Yes) return false;
        image = picture_;
        return true;
    }

    /** Get the new text of the clipboard, one time. */
    std::optional<std::string> takeClipboard() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(clipboard_, std::nullopt);
    }

    /** Get the sound. */
    SoundBuffer& sound() { return sound_; }

    /** Get the new shape of the pointer, one time. */
    std::optional<PointerShape> takePointer() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(pointer_, std::nullopt);
    }

private:
    /** The result of some work. */
    struct Answer {
        Outcome outcome;
        std::string cause;
    };

    /** Receive the messages of the helper until the end. */
    void receive() {
        try {
            while (auto frame = channel_.receive()) use(*frame);
        } catch (const std::exception&) {
            // The helper sent wrong data. Do not use it again.
            channel_.close();
        }
        {
            const std::scoped_lock lock(mutex_);
            ended_ = true;
        }
        changed_.notify_all();
    }

    /**
     * Use one message.
     * @param frame  The message.
     * @throws ProtocolError  The message is not correct.
     */
    void use(Frame& frame) {
        if (frame.type() == Message::Problem) {
            if (platform_.problem_) platform_.problem_(frame.text());
            return;
        }
        if (frame.type() == Message::Sound) return sound_.add(readSound(frame));
        if (isFileResult(frame.type())) return platform_.useFiles(frame);
        {
            const std::scoped_lock lock(mutex_);
            switch (frame.type()) {
                case Message::Rows: copyRows(frame); return;
                case Message::Monitors: picture_.setMonitors(readMonitors(frame)); return;
                case Message::Grabbed: grabbed_ = readAnswer(frame); break;
                case Message::Reply: {
                    const std::uint32_t number = frame.u32();
                    // An answer that is too late must not use memory for ever.
                    if (answers_.size() < 64) answers_[number] = readAnswer(frame);
                    break;
                }
                case Message::ClipboardText: clipboard_ = frame.text(); break;
                case Message::Pointer: pointer_ = readPointer(frame); break;
                default: throw ProtocolError("The helper sent an unknown message.");
            }
        }
        changed_.notify_all();
    }

    /**
     * Read a result.
     * @param frame  The message.
     */
    static Answer readAnswer(Frame& frame) {
        const auto outcome = static_cast<Outcome>(frame.u8());
        return {outcome, frame.text()};
    }

    /**
     * Read sound.
     * @param frame  The message.
     */
    static SoundSamples readSound(Frame& frame) {
        constexpr std::size_t kFrame = SoundCapture::kChannels * sizeof(std::int16_t);
        if (frame.left() % kFrame != 0) throw ProtocolError("The sound of the helper is not correct.");
        SoundSamples samples(frame.left() / sizeof(std::int16_t));
        const auto data = frame.take(frame.left());
        if (!data.empty()) std::memcpy(samples.data(), data.data(), data.size());
        return samples;
    }

    /**
     * Read the shape of the pointer.
     * @param frame  The message.
     */
    static PointerShape readPointer(Frame& frame) {
        const std::uint32_t width = frame.u32();
        const std::uint32_t height = frame.u32();
        if (width > PointerWatch::kMaxSide || height > PointerWatch::kMaxSide) {
            throw ProtocolError("The size of the pointer is not correct.");
        }
        PointerShape shape{static_cast<int>(width), static_cast<int>(height), {}, {}};
        shape.hotspot.x = frame.s32();
        shape.hotspot.y = frame.s32();
        shape.pixels.resize(std::size_t{width} * height);
        if (frame.left() != shape.pixels.size() * 4) throw ProtocolError("The pixels of the pointer are not correct.");
        const auto pixels = frame.take(frame.left());
        if (!pixels.empty()) std::memcpy(shape.pixels.data(), pixels.data(), pixels.size());
        return shape;
    }

    /**
     * Read the areas of the monitors.
     * @param frame  The message.
     */
    std::vector<Rect> readMonitors(Frame& frame) const {
        std::vector<Rect> monitors;
        while (frame.left() > 0) {
            Rect area;
            for (int* value : {&area.x, &area.y, &area.width, &area.height}) *value = frame.s32();
            const auto fits = [](int position, int length, int limit) {
                return position >= 0 && length > 0 && length <= limit && position <= limit - length;
            };
            if (monitors.size() >= kMaxMonitors || !fits(area.x, area.width, picture_.width()) ||
                !fits(area.y, area.height, picture_.height())) {
                throw ProtocolError("The areas of the monitors are not correct.");
            }
            monitors.push_back(area);
        }
        return monitors;
    }

    /**
     * Copy changed rows into the picture.
     * @param frame  The message.
     */
    void copyRows(Frame& frame) {
        const std::uint32_t width = frame.u32();
        const std::uint32_t height = frame.u32();
        const std::uint32_t first = frame.u32();
        if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide ||
            std::uint64_t{width} * height > kMaxPixels) {
            throw ProtocolError("The size of the desktop is not correct.");
        }
        const std::size_t rowBytes = std::size_t{width} * 4;
        const std::size_t count = frame.left() / rowBytes;
        if (count == 0 || frame.left() % rowBytes != 0 || first >= height || count > height - first) {
            throw ProtocolError("The rows of the desktop are not correct.");
        }
        const int newWidth = static_cast<int>(width);
        const int newHeight = static_cast<int>(height);
        if (picture_.width() != newWidth || picture_.height() != newHeight) picture_.resize(newWidth, newHeight);
        const auto pixels = frame.take(count * rowBytes);
        std::memcpy(picture_.row(static_cast<int>(first)), pixels.data(), pixels.size());
    }

    Channel channel_;
    HelperPlatform& platform_;
    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    std::uint32_t lastRequest_ = 0;
    std::map<std::uint32_t, Answer> answers_;
    std::optional<Answer> grabbed_;
    Image picture_;
    std::optional<std::string> clipboard_;
    std::optional<PointerShape> pointer_;
    bool ended_ = false;
    SoundBuffer sound_;  ///< It has its own mutex.
    std::thread thread_;  ///< The last member, because it uses all of the others.
};

/** Reads the screen through the helper. */
class HelperPlatform::RemoteCapture : public ScreenCapture {
public:
    /** @param platform  The computer. */
    explicit RemoteCapture(HelperPlatform& platform) : ScreenCapture("helper"), platform_(platform) {}
    ~RemoteCapture() override {
        if (link_) select(false);
    }

    /** Start to read. Without a helper, there is no new picture until the next helper operates. */
    void open() override {
        if (const std::string cause = platform_.endCause(); !cause.empty()) throw NotAvailable(cause);
        link_ = platform_.linkIfAny();
        if (link_) select(true);
    }

    bool grab(Image& image, std::chrono::milliseconds timeout) override {
        if (!link_) open();
        if (link_) return link_->grab(image, timeout);
        std::this_thread::sleep_for(timeout);
        return false;
    }
    bool reportsChanges() const override { return true; }

private:
    /**
     * Start or stop the work of the helper. After each start, the helper sends the full picture.
     * @param active  True to start.
     */
    void select(bool active) {
        ByteWriter contents;
        contents.u8(active).u8(platform_.directX_);
        link_->channel().send(Message::Screen, contents);
    }

    HelperPlatform& platform_;
    std::shared_ptr<Link> link_;
};

/** Sends the input through the helper. */
class HelperPlatform::RemoteInput : public InputSender {
public:
    /** @param platform  The computer. */
    explicit RemoteInput(HelperPlatform& platform) : InputSender("helper"), platform_(platform) {}

    /** Prepare the input. Without a helper, there is no desktop, and the input has no effect. */
    void open() override {
        if (const auto link = platform_.linkIfAny()) link->request(Action::OpenInput);
    }

    void key(std::uint32_t keysym, bool down) override {
        if (down) held_.insert(keysym);
        else held_.erase(keysym);
        // Windows keeps Ctrl+Alt+Delete from all programs.
        const auto holds = [&](std::uint32_t left, std::uint32_t right) { return held_.contains(left) || held_.contains(right); };
        if (down && keysym == kDelete && platform_.secureAttention_ && holds(kControlLeft, kControlRight) &&
            holds(kAltLeft, kAltRight)) {
            platform_.secureAttention_();
        }
        send(Message::Key, ByteWriter().u32(keysym).u8(down));
    }
    void move(Point position) override { send(Message::Move, ByteWriter().s32(position.x).s32(position.y)); }
    void button(Button button, bool down) override {
        send(Message::PointerButton, ByteWriter().u8(static_cast<std::uint8_t>(button)).u8(down));
    }

private:
    /**
     * Send one event to the current helper.
     * @param type      The type.
     * @param contents  The contents.
     */
    void send(Message type, const ByteWriter& contents) {
        if (const auto link = platform_.linkIfAny()) link->channel().send(type, contents);
    }

    // The X11 key symbols.
    static constexpr std::uint32_t kControlLeft = 0xFFE3, kControlRight = 0xFFE4;
    static constexpr std::uint32_t kAltLeft = 0xFFE9, kAltRight = 0xFFEA, kDelete = 0xFFFF;

    HelperPlatform& platform_;
    std::set<std::uint32_t> held_;
};

/** Makes a temporary change through the helper. */
class HelperPlatform::RemoteEffect : public SessionEffect {
public:
    /**
     * Prepare the change.
     * @param platform  The computer.
     * @param kind      The change.
     */
    RemoteEffect(HelperPlatform& platform, EffectEntry::Kind kind)
        : SessionEffect("helper"), platform_(platform), kind_(kind) {}

    /** Start the change. Without a helper, the next helper starts it. */
    void apply() override {
        if (const auto link = platform_.linkIfAny()) link->request(Action::StartEffect, contents());
        const std::scoped_lock lock(platform_.mutex_);
        platform_.effects_.insert(kind_);
    }

    void restore() override {
        {
            const std::scoped_lock lock(platform_.mutex_);
            platform_.effects_.erase(kind_);
        }
        if (const auto link = platform_.linkIfAny()) link->request(Action::EndEffect, contents());
    }

    std::string evidence() override { return {}; }

private:
    /** Make the parameter of the request. */
    ByteWriter contents() const {
        ByteWriter result;
        result.u8(static_cast<std::uint8_t>(kind_));
        return result;
    }

    HelperPlatform& platform_;
    EffectEntry::Kind kind_;
};

/** Uses the clipboard through the helper. */
class HelperPlatform::RemoteClipboard : public Clipboard {
public:
    /** @param platform  The computer. */
    explicit RemoteClipboard(HelperPlatform& platform) : platform_(platform) {
        if (const auto link = platform_.linkIfAny()) link->request(Action::OpenClipboard);
        const std::scoped_lock lock(platform_.mutex_);
        platform_.usesClipboard_ = true;  // The next helpers open it again.
    }

    std::optional<std::string> take() override {
        const auto link = platform_.linkIfAny();
        return link ? link->takeClipboard() : std::nullopt;
    }

    void set(const std::string& text) override {
        if (const auto link = platform_.linkIfAny()) link->channel().send(Message::SetClipboard, ByteWriter().text(text));
    }

private:
    HelperPlatform& platform_;
};

/** Watches the pointer through the helper. */
class HelperPlatform::RemotePointer : public PointerWatch {
public:
    /** @param platform  The computer. */
    explicit RemotePointer(HelperPlatform& platform) : platform_(platform) {
        platform_.select(platform_.usesPointer_, true, Action::OpenPointer);
    }
    ~RemotePointer() override { platform_.select(platform_.usesPointer_, false, Action::ClosePointer); }

protected:
    std::optional<PointerShape> read() override {
        const auto link = platform_.linkIfAny();
        return link ? link->takePointer() : std::nullopt;
    }

private:
    HelperPlatform& platform_;
};

/** Records the sound through the helper. */
class HelperPlatform::RemoteSound : public SoundCapture {
public:
    /** @param platform  The computer. */
    explicit RemoteSound(HelperPlatform& platform) : platform_(platform) {
        platform_.select(platform_.usesSound_, true, Action::OpenSound);
    }
    ~RemoteSound() override { platform_.select(platform_.usesSound_, false, Action::CloseSound); }

    SoundSamples read() override {
        constexpr auto kWait = 100ms;
        if (const auto link = platform_.linkIfAny()) return link->sound().take(kWait);
        std::this_thread::sleep_for(kWait);
        return {};
    }

private:
    HelperPlatform& platform_;
};

/** Uses the files of the person through the helper. */
class HelperPlatform::RemoteFiles : public FileDesk {
public:
    /** @param platform  The computer. */
    explicit RemoteFiles(HelperPlatform& platform) : platform_(platform) {}
    ~RemoteFiles() override {
        const std::scoped_lock lock(platform_.filesMutex_);
        platform_.files_ = nullptr;
    }

    void start(FileDeskListener& listener) override {
        const std::scoped_lock lock(platform_.filesMutex_);
        platform_.files_ = &listener;
        platform_.tellOwner();
    }

    void receive(DeskNumber number, const FileInfo& info, const std::string& source) override {
        send([&](FileDeskSender desk) { desk.receive(number, info, source); });
    }
    void write(DeskNumber number, FileBlock data) override {
        send([&](FileDeskSender desk) { desk.write(number, data); });
    }
    void finish(DeskNumber number) override {
        send([&](FileDeskSender desk) { desk.finish(number); });
    }
    void open(DeskNumber number, const std::string& path) override {
        send([&](FileDeskSender desk) { desk.open(number, path); });
    }
    void read(DeskNumber number, std::uint64_t position, std::size_t count) override {
        send([&](FileDeskSender desk) { desk.read(number, position, count); });
    }
    void close(DeskNumber number, bool keepPart) override {
        send([&](FileDeskSender desk) { desk.close(number, keepPart); });
    }

private:
    /**
     * Send work to the helper. Without a person, nobody owns the files, and the work has no effect.
     * @param action  Sends the work.
     */
    template <typename Work>
    void send(Work action) {
        std::shared_ptr<Link> link;
        {
            const std::scoped_lock lock(platform_.mutex_);
            if (!platform_.owner_.empty()) link = platform_.link_;
        }
        if (link) action(FileDeskSender(link->channel()));
    }

    HelperPlatform& platform_;
};

std::unique_ptr<FileDesk> HelperPlatform::fileDesk() { return std::make_unique<RemoteFiles>(*this); }

void HelperPlatform::select(bool& use, bool active, Action action) {
    const std::scoped_lock lock(mutex_);
    use = active;
    if (link_) link_->order(0, action);
}

HelperPlatform::HelperPlatform(bool directX, Problem problem, std::function<void()> secureAttention)
    : directX_(directX), problem_(std::move(problem)), secureAttention_(std::move(secureAttention)) {}

HelperPlatform::~HelperPlatform() { attach(nullptr); }

void HelperPlatform::attach(std::unique_ptr<Stream> stream, const std::string& owner) {
    auto next = stream ? std::make_shared<Link>(std::move(stream), *this) : nullptr;
    std::shared_ptr<Link> old;
    {
        const std::scoped_lock lock(mutex_);
        if (next) {
            // The new desktop must have the same protection from its first picture.
            for (const auto kind : effects_) next->order(0, Action::StartEffect, ByteWriter().u8(static_cast<std::uint8_t>(kind)));
            if (usesClipboard_) next->order(0, Action::OpenClipboard);
            if (usesPointer_) next->order(0, Action::OpenPointer);
            if (usesSound_) next->order(0, Action::OpenSound);
        }
        old = std::exchange(link_, std::move(next));
        owner_ = owner;
    }
    // Other threads can wait for an answer from the old helper.
    if (old) old->close();
    const std::scoped_lock lock(filesMutex_);
    tellOwner();
}

void HelperPlatform::tellOwner() {
    if (!files_) return;
    std::string owner;
    {
        const std::scoped_lock lock(mutex_);
        owner = owner_;
    }
    files_->onDeskChanged(owner);
}

void HelperPlatform::useFiles(Frame& frame) {
    const std::scoped_lock lock(filesMutex_);
    if (files_) useFileResult(frame, *files_);
}

std::shared_ptr<HelperPlatform::Link> HelperPlatform::link() {
    auto link = linkIfAny();
    if (!link) throw NotAvailable("The server has no access to a desktop now.");
    return link;
}

std::shared_ptr<HelperPlatform::Link> HelperPlatform::linkIfAny() {
    const std::scoped_lock lock(mutex_);
    return link_;
}

std::vector<std::unique_ptr<ScreenCapture>> HelperPlatform::captures() {
    std::vector<std::unique_ptr<ScreenCapture>> result;
    result.push_back(std::make_unique<RemoteCapture>(*this));
    return result;
}

std::vector<std::unique_ptr<InputSender>> HelperPlatform::senders() {
    std::vector<std::unique_ptr<InputSender>> result;
    result.push_back(std::make_unique<RemoteInput>(*this));
    return result;
}

std::vector<EffectEntry> HelperPlatform::effects() {
    using Kind = EffectEntry::Kind;
    std::vector<EffectEntry> result;
    for (const Kind kind : {Kind::Blank, Kind::BlockInput, Kind::Background, Kind::VisualEffects}) {
        result.push_back({kind, std::make_unique<RemoteEffect>(*this, kind)});
    }
    return result;
}

std::unique_ptr<Clipboard> HelperPlatform::clipboard() { return std::make_unique<RemoteClipboard>(*this); }

std::unique_ptr<PointerWatch> HelperPlatform::pointerWatch() { return std::make_unique<RemotePointer>(*this); }

std::unique_ptr<SoundCapture> HelperPlatform::soundCapture() { return std::make_unique<RemoteSound>(*this); }

bool HelperPlatform::ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) {
    ByteWriter contents;
    contents.u32(static_cast<std::uint32_t>(timeout.count()));
    addTexts(contents, title, text);
    return link()->request(Action::Ask, contents, timeout + kAnswerTime);
}

void HelperPlatform::notify(const std::string& title, const std::string& text) {
    ByteWriter contents;
    addTexts(contents, title, text);
    link()->order(0, Action::Notify, contents);
}

void HelperPlatform::lock() { link()->request(Action::Lock); }

void HelperPlatform::unlock(const std::string& password) {
    ByteWriter contents;
    contents.text(password);
    link()->request(Action::Unlock, contents);
    contents.wipe();
}

void HelperPlatform::logOff() { link()->request(Action::LogOff); }

}  // namespace solidvnc::server
