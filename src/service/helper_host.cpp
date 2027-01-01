// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "helper_host.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "screen_reader.h"
#include "session_effects.h"
#include "solidvnc/base/text.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::server {

HelperHost::HelperHost(Platform& platform, std::unique_ptr<Stream> stream)
    : platform_(platform),
      channel_(std::move(stream)),
      queue_(
          platform, [this](const std::string& problem) { channel_.send(Message::Problem, ByteWriter().text(problem)); },
          [this] { lookAtDesktop(); }),
      fileResults_(channel_),
      sound_(
          platform,
          [this](const SoundSamples& samples) {
              channel_.send(Message::Sound, {}, {reinterpret_cast<const std::uint8_t*>(samples.data()), samples.size() * 2});
          },
          [this](const std::string& problem) { channel_.send(Message::Problem, ByteWriter().text(problem)); }),
      screenThread_([this] { readScreen(); }),
      receiveThread_([this] { receive(); }) {}

HelperHost::~HelperHost() {
    channel_.close();
    receiveThread_.join();
    screenThread_.join();
    for (std::thread& question : questions_) question.join();
}

void HelperHost::run() {
    queue_.run();
    // The service is gone. The computer must not stay black, or with a key that is down.
    if (input_) queue_.attempt([this] { input_->removeAll(); });
    for (const auto& effect : effects_) queue_.attempt([&] { effect.second->restore(); });
    effects_.clear();
}

void HelperHost::receive() {
    try {
        while (auto frame = channel_.receive()) use(std::move(*frame));
    } catch (const std::exception&) {
        channel_.close();
    }
    {
        const std::scoped_lock lock(mutex_);
        ended_ = true;
    }
    changed_.notify_all();
    queue_.stop();
}

void HelperHost::use(Frame frame) {
    if (frame.type() == Message::Screen || frame.type() == Message::Grab) {
        {
            const std::scoped_lock lock(mutex_);
            if (frame.type() == Message::Grab) {
                grab_ = std::chrono::milliseconds(std::min(frame.u32(), 1000U));
            } else {
                active_ = frame.u8() != 0;
                directX_ = frame.u8() != 0;
                restart_ = true;
            }
        }
        changed_.notify_all();
        return;
    }
    if (isFileWork(frame.type())) {
        if (!files_) {
            files_ = platform_.fileDesk();
            files_->start(fileResults_);
        }
        useFileMessage(frame, *files_);
        return;
    }
    // A function object must be able to make copies, thus use a shared pointer.
    auto message = std::make_shared<Frame>(std::move(frame));
    queue_.post([this, message] {
        switch (message->type()) {
            case Message::Key: {
                const std::uint32_t keysym = message->u32();
                input().key(user_, keysym, message->u8() != 0);
                break;
            }
            case Message::Move: {
                position_.x = message->s32();
                position_.y = message->s32();
                input().pointer(user_, position_, buttons_);
                break;
            }
            case Message::PointerButton: {
                const unsigned button = message->u8();
                buttons_ = message->u8() ? buttons_ | button : buttons_ & ~button;
                input().pointer(user_, position_, buttons_);
                break;
            }
            case Message::SetClipboard:
                if (clipboard_) clipboard_->set(message->text());
                break;
            case Message::Request: answer(*message); break;
            default: break;
        }
    });
}

void HelperHost::answer(Frame& frame) {
    const std::uint32_t number = frame.u32();
    const auto action = static_cast<Action>(frame.u8());
    const auto work = [this, number, action](Frame& parameters) {
        std::string cause;
        Outcome outcome = Outcome::Yes;
        try {
            if (!perform(action, parameters)) outcome = Outcome::No;
        } catch (const std::exception&) {
            outcome = outcomeOfException(cause);
        }
        if (number != 0) {
            channel_.send(Message::Reply, ByteWriter().u32(number).u8(static_cast<std::uint8_t>(outcome)).text(cause));
        } else if (!cause.empty()) {
            channel_.send(Message::Problem, ByteWriter().text(cause));
        }
    };
    if (action != Action::Ask && action != Action::Notify) return work(frame);
    // A person can need much time, and the desktop must continue.
    questions_.emplace_back([work, parameters = std::move(frame)]() mutable { work(parameters); });
}

bool HelperHost::perform(Action action, Frame& frame) {
    switch (action) {
        case Action::OpenInput: input(); break;
        case Action::OpenClipboard:
            if (!clipboard_) clipboard_ = platform_.clipboard();
            selectPace();
            break;
        case Action::OpenPointer:
            pointer_ = platform_.pointerWatch();
            selectPace();
            break;
        case Action::ClosePointer:
            pointer_.reset();
            selectPace();
            break;
        case Action::OpenSound: sound_.select(true); break;
        case Action::CloseSound: sound_.select(false); break;
        case Action::StartEffect: {
            const auto kind = static_cast<EffectEntry::Kind>(frame.u8());
            if (!effects_.contains(kind)) effects_[kind] = startEffect(platform_, kind);
            selectPace();
            break;
        }
        case Action::EndEffect: {
            const auto effect = effects_.extract(static_cast<EffectEntry::Kind>(frame.u8()));
            selectPace();
            if (!effect.empty()) effect.mapped()->restore();
            break;
        }
        case Action::Ask: {
            const std::chrono::seconds timeout(frame.u32());
            const std::string title = frame.text(frame.u32());
            return platform_.ask(title, frame.text(), timeout);
        }
        case Action::Notify: {
            const std::string title = frame.text(frame.u32());
            platform_.notify(title, frame.text());
            break;
        }
        case Action::Lock: platform_.lock(); break;
        case Action::LogOff: platform_.logOff(); break;
        case Action::Unlock: return unlock(frame.text());
        default: throw NotAvailable("This helper is too old for the service.");
    }
    return true;
}

bool HelperHost::unlock(std::string password) {
    // The text must never go to a program of the user.
    const bool locked = platform_.screenLocked();
    if (locked) {
        constexpr std::uint32_t kReturn = 0xFF0D;
        const auto press = [&](std::uint32_t keysym) {
            input().key(user_, keysym, true);
            input().key(user_, keysym, false);
        };
        std::wstring characters = utf8ToWide(password);
        for (const wchar_t character : characters) {
            const auto code = static_cast<std::uint32_t>(character);
            press(code < 0x100 ? code : code | 0x01000000);  // The X11 key symbol of the character.
        }
        press(kReturn);
        std::ranges::fill(characters, L'\0');
    }
    wipe(password);
    return locked;
}

InputControl& HelperHost::input() {
    if (!input_) {
        sender_ = openInput(platform_);
        input_ = std::make_unique<InputControl>(*sender_);
        user_ = input_->add(Permission::Normal);
    }
    return *input_;
}

void HelperHost::selectPace() {
    queue_.setPace(!effects_.empty() || pointer_ ? WorkQueue::Pace::Fast : clipboard_ ? WorkQueue::Pace::Slow : WorkQueue::Pace::Sleep);
}

void HelperHost::lookAtDesktop() {
    if (clipboard_) {
        if (const auto text = clipboard_->take()) channel_.send(Message::ClipboardText, ByteWriter().text(*text));
    }
    if (pointer_) {
        if (const auto shape = pointer_->take()) {
            ByteWriter contents;
            contents.u32(static_cast<std::uint32_t>(shape->width)).u32(static_cast<std::uint32_t>(shape->height));
            contents.s32(shape->hotspot.x).s32(shape->hotspot.y);
            channel_.send(Message::Pointer, contents,
                          {reinterpret_cast<const std::uint8_t*>(shape->pixels.data()), shape->pixels.size() * 4});
        }
    }
}

void HelperHost::readScreen() {
    std::unique_ptr<ScreenReader> reader;
    Image image;
    std::unique_lock lock(mutex_);
    while (true) {
        changed_.wait(lock, [&] { return ended_ || restart_ || grab_; });
        if (ended_) return;
        const bool restart = std::exchange(restart_, false);
        const bool active = active_;
        const bool directX = directX_;
        const auto timeout = std::exchange(grab_, std::nullopt);
        lock.unlock();
        if (restart) {
            reader = active ? std::make_unique<ScreenReader>(platform_, directX) : nullptr;
            last_ = Image();
        }
        if (timeout) {
            Outcome outcome = Outcome::No;
            std::string cause;
            try {
                if (reader && reader->read(image, *timeout)) {
                    sendRows(image);
                    outcome = Outcome::Yes;
                }
            } catch (const std::exception&) {
                outcome = outcomeOfException(cause);
            }
            channel_.send(Message::Grabbed, ByteWriter().u8(static_cast<std::uint8_t>(outcome)).text(cause));
        }
        lock.lock();
    }
}

void HelperHost::sendRows(const Image& image) {
    const auto rowBytes = static_cast<std::size_t>(image.width()) * 4;
    // A group of rows must be in the limit of the channel, with space for the other values.
    const int maximum = std::max(1, static_cast<int>((Channel::kMaxLength - 64) / rowBytes));
    const bool all = last_.width() != image.width() || last_.height() != image.height();
    if (all) last_.resize(image.width(), image.height());
    const auto changed = [&](int y) { return all || std::memcmp(image.row(y), last_.row(y), rowBytes) != 0; };
    for (int y = 0; y < image.height();) {
        if (!changed(y)) {
            ++y;
            continue;
        }
        const int first = y;
        while (y < image.height() && y - first < maximum && changed(y)) ++y;
        const std::size_t bytes = rowBytes * static_cast<std::size_t>(y - first);
        ByteWriter contents;
        contents.u32(static_cast<std::uint32_t>(image.width()))
            .u32(static_cast<std::uint32_t>(image.height()))
            .u32(static_cast<std::uint32_t>(first));
        channel_.send(Message::Rows, contents, {reinterpret_cast<const std::uint8_t*>(image.row(first)), bytes});
        std::memcpy(last_.row(first), image.row(first), bytes);
    }
    if (all || image.monitors() != last_.monitors()) {
        ByteWriter contents;
        for (const Rect& area : image.monitors()) contents.s32(area.x).s32(area.y).s32(area.width).s32(area.height);
        channel_.send(Message::Monitors, contents);
        last_.setMonitors(image.monitors());
    }
}

}  // namespace solidvnc::server
