// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux_desktops.h"

#include <array>
#include <chrono>
#include <utility>

#include "helper_keeper.h"
#include "helper_platform.h"
#include "linux_program.h"
#include "solidvnc/server/printer_queue.h"
#include "text.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr auto kDesktopPatience = 8s;    ///< The programs of the user get some seconds to end.
constexpr auto kShortTime = 5s;          ///< A desktop that ends after this time was possibly never good.
constexpr std::size_t kMaxAnswer = 65536;

}  // namespace

/** One own desktop, which the program "--desktop" operates. */
class LinuxDesktop {
public:
    /**
     * Start the desktop. The function does not wait until it is ready.
     * @param user      The user.
     * @param settings  The settings.
     */
    LinuxDesktop(LinuxUser user, const ServerSettings& settings)
        : user_(std::move(user)),
          program_(startLinuxProgram("--desktop", nullptr,
                                     {{"PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"},
                                      {desktop_variable::kUser, user_.name},
                                      {desktop_variable::kSize, settings.desktopSize},
                                      {desktop_variable::kCommand, settings.desktopCommand}},
                                     kDesktopPatience)) {}

    ~LinuxDesktop() { end(); }

    /** Get the account. */
    const LinuxUser& user() const { return user_; }

    /**
     * Start a helper on the desktop. The first time, the function waits until the desktop is ready.
     * @throws NotAvailable  The desktop did not start.
     */
    StartedHelper startHelper() {
        const std::scoped_lock lock(startMutex_);
        waitUntilReady();
        LinuxProgram helper = startLinuxProgram("--helper", &user_, variables_, kHelperPatience);
        return {std::move(helper.process), std::move(helper.stream), user_.name};
    }

    /** Get the cause if the desktop ended, or an empty text. */
    std::string endCause() {
        const std::scoped_lock lock(mutex_);
        if (cause_.empty() && answered_ && !program_.process->running()) {
            cause_ = "The desktop ended.";
            if (Clock::now() - readyTime_ < kShortTime) {
                cause_ += " Possibly this computer has no desktop environment. The administrator can use the setting desktop-command.";
            }
        }
        return cause_;
    }

    /** End the desktop. The function does not wait. */
    void end() { program_.stream->shutdown(); }

private:
    /** Read the answer of the program. Only the first call has an effect. */
    void waitUntilReady() {
        if (answered_) return;
        std::string answer;
        // A zero byte ends the text.
        std::array<std::uint8_t, 4096> block;
        try {
            while (const std::size_t count = program_.stream->readSome(block)) {
                answer.append(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(count));
                if (answer.ends_with('\0') || answer.size() > kMaxAnswer) break;
            }
        } catch (const std::exception&) {
            // The program ended. The text is then not complete.
        }
        const bool complete = answer.size() > 1 && answer.ends_with('\0');
        if (complete) answer.pop_back();
        const std::scoped_lock lock(mutex_);
        answered_ = true;
        readyTime_ = Clock::now();
        if (complete && answer.front() == static_cast<char>(DesktopAnswer::Ready)) {
            variables_ = user_.environment();
            for (const std::string_view line : split(std::string_view(answer).substr(1), "\n")) {
                if (const auto equals = line.find('='); equals != line.npos) variables_[std::string(line.substr(0, equals))] = line.substr(equals + 1);
            }
            return;
        }
        cause_ = complete ? answer.substr(1) : "The desktop did not start.";
        throw NotAvailable(cause_);
    }

    const LinuxUser user_;
    LinuxProgram program_;
    std::mutex startMutex_;  ///< Protects variables_, and the change of answered_. Lock it before mutex_.
    Environment variables_;
    std::mutex mutex_;  ///< Protects the values below, and the process.
    bool answered_ = false;
    Clock::time_point readyTime_;
    std::string cause_;
};

namespace {

/** An own desktop, in the place of the monitor. */
class DesktopSeat : public Seat {
public:
    /** @param desktop  The desktop. */
    explicit DesktopSeat(std::shared_ptr<LinuxDesktop> desktop) : desktop_(std::move(desktop)) {}

    std::string desktop() override { return desktop_->endCause().empty() ? desktop_->user().name : std::string(); }
    StartedHelper startHelper() override { return desktop_->startHelper(); }
    bool someoneLoggedOn() override { return true; }
    bool hasMonitor(std::uint32_t) override { return false; }

private:
    const std::shared_ptr<LinuxDesktop> desktop_;
};

/** An own desktop as a computer. */
class DesktopPlatform : public HelperPlatform {
public:
    /**
     * Start a helper on a desktop.
     * @param desktop  The desktop.
     * @param problem  Receives a problem that no function can report.
     */
    DesktopPlatform(std::shared_ptr<LinuxDesktop> desktop, const Problem& problem)
        : HelperPlatform(false, problem), desktop_(std::move(desktop)), seat_(desktop_), keeper_(seat_, *this, problem) {}

    std::string endCause() override { return desktop_->endCause(); }

    /** Only the user of the desktop can see the printer. */
    std::unique_ptr<PrinterQueue> printerQueue() override {
        return desktopPrinterQueue(desktop_->user().name, desktop_->user().id);
    }

    /** No monitor shows the desktop, and each user must sign in. Thus the function has no work. */
    void lock() override {}

    void logOff() override { desktop_->end(); }

private:
    const std::shared_ptr<LinuxDesktop> desktop_;
    DesktopSeat seat_;
    HelperKeeper keeper_;  ///< The last member, because its thread uses the others.
};

}  // namespace

LinuxDesktops::LinuxDesktops() = default;

LinuxDesktops::~LinuxDesktops() { closeAll(); }

std::unique_ptr<Platform> LinuxDesktops::open(const Account& account, const ServerSettings& settings,
                                              std::function<void(const std::string&)> problem) {
    // A person from a different computer can have the same name as a user of this one.
    if (account.outside) throw NotAvailable("An own desktop needs an account of this computer.");
    LinuxUser user = findLinuxUser(account.name);
    const std::scoped_lock lock(mutex_);
    std::erase_if(desktops_, [](const auto& item) { return !item.second->endCause().empty(); });
    auto& desktop = desktops_[user.id];
    if (!desktop) desktop = std::make_shared<LinuxDesktop>(std::move(user), settings);
    return std::make_unique<DesktopPlatform>(desktop, std::move(problem));
}

void LinuxDesktops::closeAll() {
    const std::scoped_lock lock(mutex_);
    // All of them can end at the same time.
    for (const auto& [id, desktop] : desktops_) desktop->end();
    desktops_.clear();
}

}  // namespace solidvnc::server
