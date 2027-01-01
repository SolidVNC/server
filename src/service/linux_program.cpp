// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux_program.h"

#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <thread>

#include "control/socket_stream.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

/**
 * Get an account from the list of the system.
 * @param find  Calls getpwnam_r or getpwuid_r.
 */
template <class Find>
LinuxUser lookUp(Find find) {
    passwd entry{};
    passwd* found = nullptr;
    std::array<char, 16384> buffer{};
    if (find(&entry, buffer.data(), buffer.size(), &found) != 0 || !found) {
        throw NotAvailable("The user has no account on this computer.");
    }
    LinuxUser user{entry.pw_uid, entry.pw_gid, entry.pw_name, entry.pw_dir, entry.pw_shell, {}};
    int count = 0;
    getgrouplist(entry.pw_name, entry.pw_gid, nullptr, &count);
    user.groups.resize(static_cast<std::size_t>(count));
    if (getgrouplist(entry.pw_name, entry.pw_gid, user.groups.data(), &count) < 0) user.groups.assign(1, entry.pw_gid);
    return user;
}

constexpr int kCauseFile = kServiceSocket + 1;  ///< The new process writes here why it cannot start the program.

/** What the new process needs. It must not get memory, thus all data are ready before its start. */
struct StartPlan {
    int service;  ///< The side of the connection for the program.
    int cause;    ///< The end of the pipe for the cause.
    const LinuxUser* user;
    char* const* arguments;
    char* const* variables;
};

/**
 * Change the new process into the program. The function returns only after an error, which errno tells.
 * @param plan  The data.
 */
void becomeProgram(const StartPlan& plan) {
    // First move the two files above their final numbers, because the numbers can be equal.
    const int service = fcntl(plan.service, F_DUPFD, kCauseFile + 1);
    const int cause = fcntl(plan.cause, F_DUPFD, kCauseFile + 1);
    if (dup2(service, kServiceSocket) < 0 || dup2(cause, kCauseFile) < 0) return;
    // The system closes this file at the start of the program. That tells the service about the success.
    if (fcntl(kCauseFile, F_SETFD, FD_CLOEXEC) != 0 || syscall(SYS_close_range, kCauseFile + 1, ~0U, 0) != 0) return;
    sigset_t none;
    sigemptyset(&none);
    if (chdir("/") != 0 || sigprocmask(SIG_SETMASK, &none, nullptr) != 0) return;
    const LinuxUser* const user = plan.user;
    if (user && (setgroups(user->groups.size(), user->groups.data()) != 0 || setgid(user->group) != 0 || setuid(user->id) != 0)) return;
    execve(plan.arguments[0], plan.arguments, plan.variables);
}

/** A program that the service started. */
class LinuxProcess : public HelperProcess {
public:
    /**
     * Keep a program.
     * @param process   The number of the process.
     * @param patience  The time for its end.
     */
    LinuxProcess(pid_t process, std::chrono::milliseconds patience) : process_(process), patience_(patience) {}

    ~LinuxProcess() override {
        // The connection is closed now, thus the program ends its work.
        const auto end = std::chrono::steady_clock::now() + patience_;
        while (running() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!running()) return;
        kill(process_, SIGKILL);
        waitpid(process_, nullptr, 0);
    }

    bool running() override {
        if (!ended_) ended_ = waitpid(process_, nullptr, WNOHANG) != 0;
        return !ended_;
    }

private:
    const pid_t process_;
    const std::chrono::milliseconds patience_;
    bool ended_ = false;
};

}  // namespace

Environment LinuxUser::environment() const {
    return {{"HOME", home}, {"USER", name}, {"LOGNAME", name}, {"SHELL", shell.empty() ? "/bin/sh" : shell}, {"PATH", "/usr/local/bin:/usr/bin:/bin"}};
}

LinuxUser findLinuxUser(uid_t id) {
    return lookUp([&](auto... arguments) { return getpwuid_r(id, arguments...); });
}

LinuxUser findLinuxUser(const std::string& name) {
    return lookUp([&](auto... arguments) { return getpwnam_r(name.c_str(), arguments...); });
}

std::vector<char*> pointers(std::vector<std::string>& texts) {
    std::vector<char*> result;
    for (std::string& text : texts) result.push_back(text.data());
    result.push_back(nullptr);
    return result;
}

std::vector<std::string> environmentTexts(const Environment& variables) {
    std::vector<std::string> texts;
    for (const auto& [name, value] : variables) texts.push_back(name + "=" + value);
    return texts;
}

LinuxProgram startLinuxProgram(const std::string& option, const LinuxUser* user, const Environment& variables,
                               std::chrono::milliseconds patience) {
    // After fork(), only simple functions are safe, thus prepare all data now.
    std::vector<std::string> variableTexts = environmentTexts(variables);
    std::vector<std::string> argumentTexts = {std::filesystem::read_symlink("/proc/self/exe"),
                                              option + "=" + std::to_string(kServiceSocket)};
    const std::vector<char*> environment = pointers(variableTexts);
    const std::vector<char*> arguments = pointers(argumentTexts);

    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0) throw std::runtime_error("socketpair failed.");
    auto stream = std::make_unique<SocketStream>(sockets[0]);
    int causes[2];
    if (pipe2(causes, O_CLOEXEC) != 0) {
        close(sockets[1]);
        throw std::runtime_error("pipe2 failed.");
    }
    const StartPlan plan{sockets[1], causes[1], user, arguments.data(), environment.data()};
    const pid_t child = fork();
    if (child == 0) {
        becomeProgram(plan);
        const int cause = errno;
        _exit(write(kCauseFile, &cause, sizeof cause) == sizeof cause ? 127 : 126);
    }
    close(sockets[1]);
    close(causes[1]);
    int cause = 0;
    const bool failed = child > 0 && read(causes[0], &cause, sizeof cause) == sizeof cause;
    close(causes[0]);
    if (child < 0) throw std::runtime_error("The system cannot start the program.");
    auto process = std::make_unique<LinuxProcess>(child, patience);
    if (failed) {
        throw NotAvailable("The " + (user ? "user " + user->name : std::string("service")) + " cannot start the program " + argumentTexts[0] +
                           ": " + std::strerror(cause));
    }
    return {std::move(process), std::move(stream)};
}

}  // namespace solidvnc::server
