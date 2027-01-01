// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "shared_desktop.h"

#include <chrono>
#include <future>
#include <utility>

#include "screen_reader.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr auto kFrameTime = 33ms;      ///< The minimum time between two pictures.
constexpr auto kRetryTime = 500ms;     ///< The wait after all methods to read the screen failed.
constexpr auto kPictureTime = 60s;     ///< The maximum wait for the first picture. A person can see a question.

}  // namespace

SharedDesktop::SharedDesktop(Platform& platform, const ServerSettings& settings, std::string name, Listener& listener)
    : platform_(platform),
      settings_(settings),
      name_(std::move(name)),
      listener_(listener),
      screen_({1, 1}, name_),
      queue_(
          platform, [this](const std::string& problem) { report(problem); }, [this] { lookAtDesktop(); }),
      effects_(platform),
      reader_([this] { readScreen(); }) {}

SharedDesktop::~SharedDesktop() {
    stop();
    reader_.join();
}

void SharedDesktop::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
    queue_.stop();
}

void SharedDesktop::report(const std::string& problem) {
    {
        const std::scoped_lock lock(mutex_);
        if (problem == lastProblem_) return;
        lastProblem_ = problem;
    }
    listener_.onProblem(problem);
}

void SharedDesktop::run() {
    queue_.run();
    // No more work can come. The keys of the users must not stay down.
    if (input_) queue_.attempt([this] { input_->removeAll(); });
    while (effects_.users() > 0) effects_.userDisconnected(settings_);
}

void SharedDesktop::selectPace() {
    // On X11, the server must give its text to other programs also after the last user left.
    queue_.setPace(effects_.users() > 0 ? WorkQueue::Pace::Fast : clipboard_ ? WorkQueue::Pace::Slow : WorkQueue::Pace::Sleep);
}

InputControl& SharedDesktop::input() {
    if (!input_) {
        sender_ = openInput(platform_);
        input_ = std::make_unique<InputControl>(*sender_);
    }
    return *input_;
}

void SharedDesktop::showName() {
    // The name is the only text that each client shows. The user must know that
    // a person at the computer can see the work, or that there is a recording.
    const std::scoped_lock lock(mutex_);
    screen_.setName(name_ + warning_ + (recorded_ ? " - The server records this session." : ""));
}

void SharedDesktop::showRecording(bool on) {
    {
        const std::scoped_lock lock(mutex_);
        recorded_ = on;
    }
    showName();
}

void SharedDesktop::addUser(User& user, Permission permission) {
    std::string warning;
    for (const std::string& message : effects_.userConnected(settings_)) {
        report(message);
        warning += " - " + message;
    }
    {
        const std::scoped_lock lock(mutex_);
        warning_ = warning;
    }
    showName();
    queue_.attempt([&] { user = input().add(permission); });
    if (permits(permission, Permission::Clipboard) && !clipboard_) queue_.attempt([this] { clipboard_ = platform_.clipboard(); });
    if (!pointer_) queue_.attempt([this] { pointer_ = platform_.pointerWatch(); });
    selectPace();
}

SharedDesktop::User SharedDesktop::join(Permission permission) {
    std::unique_lock lock(mutex_);
    ++viewers_;
    changed_.notify_all();
    changed_.wait_for(lock, kPictureTime, [&] { return stopped_ || hasPicture_ || !cause_.empty(); });
    if (stopped_ || !hasPicture_) {
        --viewers_;
        changed_.notify_all();
        throw NotAvailable(cause_.empty() ? "There is no picture of the screen." : cause_);
    }
    lock.unlock();

    auto user = std::make_shared<User>(0);
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    const bool posted = queue_.post([this, user, done, permission] {
        queue_.attempt([&] { addUser(*user, permission); });
        done->set_value();
    });
    // The promise breaks if the desktop stops before it does the task.
    done.reset();
    if (posted) finished.wait();
    return *user;
}

void SharedDesktop::leave(User user) {
    {
        const std::scoped_lock lock(mutex_);
        --viewers_;
    }
    changed_.notify_all();
    queue_.post([this, user] {
        if (input_) queue_.attempt([&] { input_->remove(user); });
        for (const std::string& message : effects_.userDisconnected(settings_)) report(message);
        if (effects_.users() == 0) pointer_.reset();
        selectPace();
    });
}

void SharedDesktop::key(User user, std::uint32_t keysym, bool down) {
    queue_.post([=, this] {
        if (input_) input_->key(user, keysym, down);
    });
}

void SharedDesktop::pointer(User user, Point position, unsigned buttons) {
    queue_.post([=, this] {
        if (input_) input_->pointer(user, position, buttons);
    });
}

void SharedDesktop::setClipboard(User user, const std::string& text) {
    queue_.post([=, this] {
        if (!clipboard_) return;
        clipboard_->set(text);
        listener_.onClipboard(text, user);
    });
}

void SharedDesktop::lookAtDesktop() {
    if (clipboard_) {
        if (const auto text = clipboard_->take()) listener_.onClipboard(*text, 0);
    }
    if (pointer_) {
        if (auto shape = pointer_->take()) {
            screen_.setCursor({{shape->width, shape->height}, {shape->hotspot.x, shape->hotspot.y}, std::move(shape->pixels)});
        }
    }
}

void SharedDesktop::readScreen() {
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        changed_.wait(lock, [&] { return stopped_ || viewers_ > 0; });
        lock.unlock();
        // A new reader for each group of users releases the screen between the groups.
        ScreenReader reader(platform_, settings_.directX);
        Image image;
        lock.lock();
        while (!stopped_ && viewers_ > 0) {
            lock.unlock();
            const auto next = std::chrono::steady_clock::now() + kFrameTime;
            bool good = false;
            std::string cause;
            try {
                good = reader.read(image, 100ms);
                if (good) show(image);
            } catch (const std::exception& error) {
                cause = platform_.endCause();
                // A desktop that ended is not a problem of the server.
                if (cause.empty()) report(cause = error.what());
            }
            lock.lock();
            if (good && !hasPicture_) {
                hasPicture_ = true;
                changed_.notify_all();
            }
            cause_ = cause;
            const auto stopping = [&] { return stopped_ || viewers_ == 0; };
            if (cause.empty()) {
                changed_.wait_until(lock, next, stopping);
            } else {
                changed_.notify_all();
                changed_.wait_for(lock, kRetryTime, stopping);
            }
        }
        hasPicture_ = false;
        cause_.clear();
    }
}

void SharedDesktop::show(const Image& image) {
    const Size size{image.width(), image.height()};
    if (screen_.layout().size != size || monitors_ != image.monitors()) {
        monitors_ = image.monitors();
        std::vector<Monitor> monitors;
        for (const Rect& area : monitors_) {
            monitors.push_back({static_cast<std::uint32_t>(monitors.size()), {area.x, area.y, area.width, area.height}, 0});
        }
        screen_.resize(size, std::move(monitors));
    }
    // The screen object compares the pixels, thus the full area is correct.
    const solidvnc::Rect all{0, 0, size.width, size.height};
    screen_.update(image.row(0), image.width(), {&all, 1});
}

}  // namespace solidvnc::server
