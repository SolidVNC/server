// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "seat_linux.h"

#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <systemd/sd-login.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <thread>
#include <vector>

#include "control/socket_stream.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

using Environment = std::map<std::string, std::string>;

/** A session that has the monitor. */
struct Session {
    std::string id;
    uid_t user = 0;
};

/**
 * Get a text from the login service.
 * @param read  The function. It gets the address of the text.
 * @return The text, or an empty text.
 */
template <class Read>
std::string readText(Read read) {
    char* text = nullptr;
    if (read(&text) < 0 || !text) return {};
    std::string result = text;
    std::free(text);
    return result;
}

/** Find the session that has the monitor now. A text console has no desktop, thus it does not count. */
std::optional<Session> activeSession() {
    Session session;
    session.id = readText([&](char** id) { return sd_seat_get_active("seat0", id, &session.user); });
    if (session.id.empty()) return std::nullopt;
    const std::string type = readText([&](char** text) { return sd_session_get_type(session.id.c_str(), text); });
    if (type != "x11" && type != "wayland") return std::nullopt;
    return session;
}

/**
 * Read the variables of a process.
 * @param directory  The directory of the process in /proc.
 */
Environment readEnvironment(const std::filesystem::path& directory) {
    std::ifstream file(directory / "environ", std::ios::binary);
    Environment result;
    for (std::string entry; std::getline(file, entry, '\0');) {
        const auto equals = entry.find('=');
        if (equals != entry.npos) result.emplace(entry.substr(0, equals), entry.substr(equals + 1));
    }
    return result;
}

/**
 * Find the variables that a program needs to use the desktop of a session.
 *
 * No function of the system gives them. Thus look at the programs of the user.
 * A user can put wrong values there, but the helper has only the rights of
 * this user.
 * @param session  The session.
 * @throws NotAvailable  The desktop is not ready.
 */
Environment desktopEnvironment(const Session& session) {
    static constexpr const char* kNames[] = {"DISPLAY", "XAUTHORITY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS",
                                             "XDG_CURRENT_DESKTOP", "LANG"};
    Environment best;
    int bestScore = 0;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        const std::string name = entry.path().filename();
        if (name.find_first_not_of("0123456789") != name.npos) continue;
        struct stat owner{};
        if (stat(entry.path().c_str(), &owner) != 0 || owner.st_uid != session.user) continue;
        const Environment found = readEnvironment(entry.path());
        if (!found.contains("DISPLAY") && !found.contains("WAYLAND_DISPLAY")) continue;
        const pid_t process = static_cast<pid_t>(std::stol(name));
        // A user can also have a remote session. A program of this session is the best source.
        int score = 1;
        for (const char* variable : kNames) score += found.contains(variable);
        const auto number = found.find("XDG_SESSION_ID");
        if ((number != found.end() && number->second == session.id) ||
            readText([&](char** id) { return sd_pid_get_session(process, id); }) == session.id) {
            score += 100;
        }
        if (score > bestScore) {
            bestScore = score;
            best = found;
        }
    }
    if (bestScore == 0) throw NotAvailable("The desktop is not ready.");
    Environment result;
    for (const char* name : kNames) {
        if (const auto value = best.find(name); value != best.end()) result.insert(*value);
    }
    return result;
}

/** The account of a helper. */
struct User {
    gid_t group = 0;
    std::string name;
    std::string home;
    std::vector<gid_t> groups;
};

/**
 * Get an account.
 * @param number  The number of the user.
 */
User findUser(uid_t number) {
    passwd entry{};
    passwd* found = nullptr;
    std::array<char, 16384> buffer{};
    if (getpwuid_r(number, &entry, buffer.data(), buffer.size(), &found) != 0 || !found) {
        throw std::runtime_error("The user of the desktop does not exist.");
    }
    User user{entry.pw_gid, entry.pw_name, entry.pw_dir, {}};
    int count = 0;
    getgrouplist(entry.pw_name, entry.pw_gid, nullptr, &count);
    user.groups.resize(static_cast<std::size_t>(count));
    if (getgrouplist(entry.pw_name, entry.pw_gid, user.groups.data(), &count) < 0) user.groups.assign(1, entry.pw_gid);
    return user;
}

/**
 * Make a list of pointers for execve().
 * @param texts  The texts. They must exist longer than the list.
 */
std::vector<char*> pointers(std::vector<std::string>& texts) {
    std::vector<char*> result;
    for (std::string& text : texts) result.push_back(text.data());
    result.push_back(nullptr);
    return result;
}

/** A helper that the seat started. */
class LinuxProcess : public HelperProcess {
public:
    /** @param process  The number of the process. */
    explicit LinuxProcess(pid_t process) : process_(process) {}

    ~LinuxProcess() override {
        // The connection is closed now, thus the helper ends its changes and then ends.
        for (int i = 0; i < 60 && running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!running()) return;
        kill(process_, SIGKILL);
        waitpid(process_, nullptr, 0);
    }

    bool running() override {
        if (!ended_) ended_ = waitpid(process_, nullptr, WNOHANG) != 0;
        return !ended_;
    }

private:
    pid_t process_;
    bool ended_ = false;
};

}  // namespace

std::string LinuxSeat::desktop() {
    const auto session = activeSession();
    return session ? session->id : std::string();
}

bool LinuxSeat::someoneLoggedOn() {
    const auto session = activeSession();
    // The session of the logon screen has the class "greeter".
    return session &&
           readText([&](char** text) { return sd_session_get_class(session->id.c_str(), text); }) == "user";
}

bool LinuxSeat::hasMonitor(std::uint32_t login) {
    const auto session = activeSession();
    return session && session->user == login;
}

LogonStep LinuxSeat::logOn(const SignInRequest&, const Account& account) {
    const auto session = activeSession();
    if (!session || !someoneLoggedOn() || findUser(session->user).name != account.name) return LogonStep::None;
    // The service has the right to do this, and the user gave the correct password.
    if (std::system(("loginctl unlock-session " + session->id).c_str()) != 0) {
        throw NotAvailable("The command loginctl cannot unlock the session.");
    }
    return LogonStep::None;
}

StartedHelper LinuxSeat::startHelper() {
    const auto session = activeSession();
    if (!session) throw NotAvailable("There is no desktop.");
    const bool person = someoneLoggedOn();
    const User user = findUser(session->user);
    Environment variables = desktopEnvironment(*session);
    variables["XDG_SESSION_ID"] = session->id;
    variables["XDG_RUNTIME_DIR"] = "/run/user/" + std::to_string(session->user);
    variables["HOME"] = user.home;
    variables["USER"] = variables["LOGNAME"] = user.name;
    variables["PATH"] = "/usr/local/bin:/usr/bin:/bin";

    // After fork(), only simple functions are safe, thus prepare all data now.
    std::vector<std::string> environmentTexts;
    for (const auto& [name, value] : variables) environmentTexts.push_back(name + "=" + value);
    std::vector<std::string> argumentTexts = {std::filesystem::read_symlink("/proc/self/exe"),
                                              "--helper=" + std::to_string(kHelperSocket)};
    const std::vector<char*> environment = pointers(environmentTexts);
    const std::vector<char*> arguments = pointers(argumentTexts);

    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0) throw std::runtime_error("socketpair failed.");
    auto stream = std::make_unique<SocketStream>(sockets[0]);
    const pid_t child = fork();
    if (child == 0) {
        // dup2() with two equal numbers does not remove the option CLOEXEC, thus use a different number first.
        const int copy = sockets[1] == kHelperSocket ? dup(sockets[1]) : sockets[1];
        sigset_t none;
        sigemptyset(&none);
        const bool good = dup2(copy, kHelperSocket) == kHelperSocket &&
                          syscall(SYS_close_range, kHelperSocket + 1, ~0U, 0) == 0 &&
                          setgroups(user.groups.size(), user.groups.data()) == 0 && setgid(user.group) == 0 &&
                          setuid(session->user) == 0 && chdir("/") == 0 && sigprocmask(SIG_SETMASK, &none, nullptr) == 0;
        if (good) execve(arguments[0], arguments.data(), environment.data());
        _exit(127);
    }
    close(sockets[1]);
    if (child < 0) throw std::runtime_error("The system cannot start the helper.");
    return {std::make_unique<LinuxProcess>(child), std::move(stream), person ? user.name : std::string()};
}

}  // namespace solidvnc::server
