// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux_program.h"

#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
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
    const pid_t child = fork();
    if (child == 0) {
        // dup2() with two equal numbers does not remove the option CLOEXEC, thus use a different number first.
        const int copy = sockets[1] == kServiceSocket ? dup(sockets[1]) : sockets[1];
        sigset_t none;
        sigemptyset(&none);
        bool good = dup2(copy, kServiceSocket) == kServiceSocket && syscall(SYS_close_range, kServiceSocket + 1, ~0U, 0) == 0 &&
                    chdir("/") == 0 && sigprocmask(SIG_SETMASK, &none, nullptr) == 0;
        if (good && user) {
            good = setgroups(user->groups.size(), user->groups.data()) == 0 && setgid(user->group) == 0 && setuid(user->id) == 0;
        }
        if (good) execve(arguments[0], arguments.data(), environment.data());
        _exit(127);
    }
    close(sockets[1]);
    if (child < 0) throw std::runtime_error("The system cannot start the program.");
    return {std::make_unique<LinuxProcess>(child, patience), std::move(stream)};
}

}  // namespace solidvnc::server
