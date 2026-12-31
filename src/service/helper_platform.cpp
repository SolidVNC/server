// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "helper_platform.h"

#include <condition_variable>
#include <cstring>
#include <map>
#include <thread>
#include <utility>

#include "helper_channel.h"
#include "solidvnc/base/error.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr auto kAnswerTime = 10s;  ///< The maximum time for work that needs no person.

// A helper of a usual user can send wrong data. The limits protect the service.
constexpr std::uint32_t kMaxSide = 0xFFFF;
constexpr std::uint64_t kMaxPixels = 64ULL * 1024 * 1024;

/**
 * Make the contents with a title and a text.
 * @param title  The title.
 * @param text   The text.
 */
ByteWriter titleAndText(const std::string& title, const std::string& text) {
    ByteWriter contents;
    contents.u32(static_cast<std::uint32_t>(title.size())).text(title).text(text);
    return contents;
}

}  // namespace

/** The connection to one helper. All threads can use it. */
class HelperPlatform::Link {
public:
    /** @param stream  The connection. */
    explicit Link(std::unique_ptr<Stream> stream)
        : channel_(std::move(stream)), thread_([this] { receive(); }) {}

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
        {
            const std::scoped_lock lock(mutex_);
            switch (frame.type()) {
                case Message::Rows: copyRows(frame); return;
                case Message::Grabbed: grabbed_ = readAnswer(frame); break;
                case Message::Reply: {
                    const std::uint32_t number = frame.u32();
                    // An answer that is too late must not use memory for ever.
                    if (answers_.size() < 64) answers_[number] = readAnswer(frame);
                    break;
                }
                case Message::ClipboardText: clipboard_ = frame.text(); break;
                case Message::Problem: break;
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
    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    std::uint32_t lastRequest_ = 0;
    std::map<std::uint32_t, Answer> answers_;
    std::optional<Answer> grabbed_;
    Image picture_;
    std::optional<std::string> clipboard_;
    bool ended_ = false;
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

    void open() override {
        link_ = platform_.link();
        select(true);
    }

    bool grab(Image& image, std::chrono::milliseconds timeout) override { return link_->grab(image, timeout); }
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

    void open() override { platform_.link()->request(Action::OpenInput); }

    void key(std::uint32_t keysym, bool down) override { send(Message::Key, ByteWriter().u32(keysym).u8(down)); }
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
    void send(Message type, const ByteWriter& contents) { platform_.link()->channel().send(type, contents); }

    HelperPlatform& platform_;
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

    void apply() override {
        platform_.link()->request(Action::StartEffect, contents());
        const std::scoped_lock lock(platform_.mutex_);
        platform_.effects_.insert(kind_);
    }

    void restore() override {
        {
            const std::scoped_lock lock(platform_.mutex_);
            platform_.effects_.erase(kind_);
        }
        platform_.link()->request(Action::EndEffect, contents());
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
        platform_.link()->request(Action::OpenClipboard);
        const std::scoped_lock lock(platform_.mutex_);
        platform_.usesClipboard_ = true;
    }

    std::optional<std::string> take() override {
        std::shared_ptr<Link> link;
        {
            const std::scoped_lock lock(platform_.mutex_);
            link = platform_.link_;
        }
        return link ? link->takeClipboard() : std::nullopt;
    }

    void set(const std::string& text) override {
        platform_.link()->channel().send(Message::SetClipboard, ByteWriter().text(text));
    }

private:
    HelperPlatform& platform_;
};

HelperPlatform::HelperPlatform(bool directX) : directX_(directX) {}

HelperPlatform::~HelperPlatform() { attach(nullptr); }

void HelperPlatform::attach(std::unique_ptr<Stream> stream) {
    auto next = stream ? std::make_shared<Link>(std::move(stream)) : nullptr;
    std::shared_ptr<Link> old;
    {
        const std::scoped_lock lock(mutex_);
        if (next) {
            // The new desktop must have the same protection from its first picture.
            for (const auto kind : effects_) next->order(0, Action::StartEffect, ByteWriter().u8(static_cast<std::uint8_t>(kind)));
            if (usesClipboard_) next->order(0, Action::OpenClipboard);
        }
        old = std::exchange(link_, std::move(next));
    }
    // Other threads can wait for an answer from the old helper.
    if (old) old->close();
}

std::shared_ptr<HelperPlatform::Link> HelperPlatform::link() {
    const std::scoped_lock lock(mutex_);
    if (!link_) throw NotAvailable("The server has no access to a desktop now.");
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

bool HelperPlatform::ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) {
    ByteWriter contents;
    contents.u32(static_cast<std::uint32_t>(timeout.count())).bytes(titleAndText(title, text).data());
    return link()->request(Action::Ask, contents, timeout + kAnswerTime);
}

void HelperPlatform::notify(const std::string& title, const std::string& text) {
    link()->order(0, Action::Notify, titleAndText(title, text));
}

void HelperPlatform::lock() { link()->request(Action::Lock); }

void HelperPlatform::logOff() { link()->request(Action::LogOff); }

}  // namespace solidvnc::server
