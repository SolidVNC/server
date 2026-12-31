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
constexpr auto kEventTime = 10ms;      ///< The time between two looks at the events of the system.
constexpr auto kIdleEventTime = 100ms; ///< The same without users, for the clipboard.
constexpr auto kRetryTime = 500ms;     ///< The wait after all methods to read the screen failed.
constexpr auto kPictureTime = 60s;     ///< The maximum wait for the first picture. A person can see a question.

}  // namespace

SharedDesktop::SharedDesktop(Platform& platform, const ServerSettings& settings, std::string name, Listener& listener)
    : platform_(platform),
      settings_(settings),
      name_(std::move(name)),
      listener_(listener),
      screen_({1, 1}, name_),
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
}

bool SharedDesktop::post(Task task) {
    {
        const std::scoped_lock lock(mutex_);
        if (stopped_) return false;
        tasks_.push_back(std::move(task));
    }
    changed_.notify_all();
    return true;
}

void SharedDesktop::attempt(const Task& action) {
    try {
        action();
    } catch (const std::exception& error) {
        report(error.what());
    }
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
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        const auto hasWork = [&] { return stopped_ || !tasks_.empty(); };
        // The effects need the events of the system only while they are active. On X11,
        // the server must also give its text to other programs after the last user left.
        if (viewers_ > 0) changed_.wait_for(lock, kEventTime, hasWork);
        else if (clipboard_) changed_.wait_for(lock, kIdleEventTime, hasWork);
        else changed_.wait(lock, hasWork);
        std::deque<Task> tasks = std::exchange(tasks_, {});
        lock.unlock();
        if (!tasks.empty()) {
            try {
                platform_.followInputDesktop();
            } catch (const std::exception&) {
                // The system has one desktop, or this thread has a window on its desktop.
            }
        }
        for (const Task& task : tasks) attempt(task);
        platform_.processEvents();
        if (clipboard_) attempt([this] { lookAtClipboard(); });
        lock.lock();
    }
    // No more work can come. The keys of the users must not stay down.
    tasks_.clear();
    lock.unlock();
    if (input_) attempt([this] { input_->removeAll(); });
    while (effects_.users() > 0) effects_.userDisconnected(settings_);
}

InputControl& SharedDesktop::input() {
    if (input_) return *input_;
    std::string causes;
    for (auto& sender : platform_.senders()) {
        try {
            sender->open();
            sender_ = std::move(sender);
            input_ = std::make_unique<InputControl>(*sender_);
            return *input_;
        } catch (const std::exception& error) {
            causes += " " + sender->name() + ": " + error.what();
        }
    }
    throw NotAvailable("The server cannot send input." + causes);
}

void SharedDesktop::addUser(User& user, Permission permission) {
    std::string warning;
    for (const std::string& message : effects_.userConnected(settings_)) {
        report(message);
        warning += " - " + message;
    }
    // The name is the only text that each client shows. The user must know that
    // a person at the computer can see the work.
    screen_.setName(name_ + warning);
    attempt([&] { user = input().add(permission); });
    if (permits(permission, Permission::Clipboard) && !clipboard_) attempt([this] { clipboard_ = platform_.clipboard(); });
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
    const bool posted = post([this, user, done, permission] {
        attempt([&] { addUser(*user, permission); });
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
    post([this, user] {
        if (input_) attempt([&] { input_->remove(user); });
        for (const std::string& message : effects_.userDisconnected(settings_)) report(message);
    });
}

void SharedDesktop::key(User user, std::uint32_t keysym, bool down) {
    post([=, this] {
        if (input_) input_->key(user, keysym, down);
    });
}

void SharedDesktop::pointer(User user, Point position, unsigned buttons) {
    post([=, this] {
        if (input_) input_->pointer(user, position, buttons);
    });
}

void SharedDesktop::setClipboard(User user, const std::string& text) {
    post([=, this] {
        if (!clipboard_) return;
        clipboard_->set(text);
        listener_.onClipboard(text, user);
    });
}

void SharedDesktop::lookAtClipboard() {
    if (const auto text = clipboard_->take()) listener_.onClipboard(*text, 0);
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
                cause = error.what();
                report(cause);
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
    if (screen_.layout().size != size) screen_.resize(size);
    // The screen object compares the pixels, thus the full area is correct.
    const solidvnc::Rect all{0, 0, size.width, size.height};
    screen_.update(image.row(0), image.width(), {&all, 1});
}

}  // namespace solidvnc::server
