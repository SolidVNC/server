// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The program "--desktop": it operates the own desktop of one user.
//
// It has two processes. The first one is root, and keeps the PAM session open.
// The second one is the user, and keeps the X server and the programs.
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <security/pam_appl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

#include "control/socket_stream.h"
#include "service.h"
#include "service/linux_desktops.h"
#include "service/linux_program.h"
#include "service_unix.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/files.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr char kSignInService[] = "solidvnc-desktop";  ///< The name of the file in /etc/pam.d.
constexpr auto kStartTime = 20s;  ///< The maximum time for the start of the X server.
constexpr auto kEndTime = 3s;     ///< The time for the programs of the user to end.
constexpr auto kPatience = 5s;    ///< The time for the process of the user to end.
constexpr auto kPace = 100ms;

/** Ends the program with a message for the service. */
class PamError : public NotAvailable {
public:
    /**
     * Make the error.
     * @param handle  The session.
     * @param result  The result of PAM.
     */
    PamError(pam_handle_t* handle, int result)
        : NotAvailable(std::string("The system did not open a session for the user. ") + pam_strerror(handle, result)) {}
};

/** A session of a user at the login service and the other modules of PAM. The destructor closes it. */
class UserSession {
public:
    /**
     * Open the session.
     * @param user  The user, who signed in at the service.
     * @throws NotAvailable  A module refused it.
     */
    explicit UserSession(const LinuxUser& user) {
        check(pam_start(kSignInService, user.name.c_str(), &conversation_, &handle_));
        // The login service has a list of the sessions with these values.
        for (const char* variable : {"XDG_SESSION_TYPE=x11", "XDG_SESSION_CLASS=user"}) check(pam_putenv(handle_, variable));
        // The modules can add more groups to the process.
        if (initgroups(user.name.c_str(), user.group) != 0) throw NotAvailable("The program cannot use the groups of the user.");
        check(pam_setcred(handle_, PAM_ESTABLISH_CRED | PAM_SILENT));
        check(pam_open_session(handle_, PAM_SILENT));
        open_ = true;
    }

    ~UserSession() {
        if (open_) pam_close_session(handle_, PAM_SILENT);
        pam_setcred(handle_, PAM_DELETE_CRED | PAM_SILENT);
        pam_end(handle_, PAM_SUCCESS);
    }
    UserSession(const UserSession&) = delete;
    UserSession& operator=(const UserSession&) = delete;

    /** Get the variables that the modules selected. */
    Environment environment() const {
        Environment result;
        char** const list = pam_getenvlist(handle_);
        for (char** entry = list; entry && *entry; ++entry) {
            const std::string text = *entry;
            if (const auto equals = text.find('='); equals != text.npos) result[text.substr(0, equals)] = text.substr(equals + 1);
            std::free(*entry);
        }
        std::free(list);
        return result;
    }

private:
    /**
     * Examine a result.
     * @param result  The result of PAM.
     */
    void check(int result) {
        if (result == PAM_SUCCESS) return;
        const PamError error(handle_, result);
        if (handle_) pam_end(handle_, result);
        throw error;
    }

    /** Nobody can answer a question of a module now. The parameters are not in use. */
    static int refuse(int, const pam_message**, pam_response**, void*) { return PAM_CONV_ERR; }

    const pam_conv conversation_{refuse, nullptr};
    pam_handle_t* handle_ = nullptr;
    bool open_ = false;
};

/**
 * Start a program. It gets no files of this process, except the one for the display number.
 * @param command    The program and its arguments.
 * @param variables  Its variables.
 * @param messages   The file for its messages. If it is empty, they go to the log of the service.
 * @return The number of the process.
 * @throws NotAvailable  The program does not exist.
 */
pid_t startProgram(std::vector<std::string> command, const Environment& variables, const std::string& messages = {}) {
    std::vector<std::string> texts = environmentTexts(variables);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    // The server ignores this signal, but the programs of the user need the usual action.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    posix_spawnattr_setsigdefault(&attributes, &signals);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    if (!messages.empty()) {
        posix_spawn_file_actions_addopen(&files, STDOUT_FILENO, messages.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
        posix_spawn_file_actions_adddup2(&files, STDOUT_FILENO, STDERR_FILENO);
    }
    pid_t process = 0;
    const int result = posix_spawnp(&process, command[0].c_str(), &files, &attributes, pointers(command).data(), pointers(texts).data());
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attributes);
    if (result != 0) throw NotAvailable("This computer does not have the program " + command[0] + ".");
    return process;
}

/**
 * Select the file for the messages of the programs of the user.
 * @param variables  The variables of the user.
 */
std::string messageFile(const Environment& variables) {
    const std::string path = variables.at("HOME") + "/.xsession-errors";
    const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    // A desktop must also start if the user has no home directory, or if the disk is full.
    if (file < 0) return "/dev/null";
    close(file);
    return path;
}

/** An X server without a monitor. Only programs that can read the secret of the user can use it. */
class VirtualScreen {
public:
    /**
     * Start the X server, and wait until it is ready.
     * @param variables  The variables of the user. They get the address of the screen.
     * @param size       The size, as "1280x800".
     * @throws NotAvailable  The X server did not start.
     */
    VirtualScreen(Environment& variables, const std::string& size) {
        const std::string secret = makeSecret(variables);
        int ends[2];
        if (pipe2(ends, O_CLOEXEC) != 0) throw NotAvailable("pipe2 failed.");
        fcntl(ends[1], F_SETFD, 0);
        try {
            process_ = startProgram({"Xvfb", "-displayfd", std::to_string(ends[1]), "-screen", "0", size + "x24", "-auth", secret,
                                     "-nolisten", "tcp", "-noreset"}, variables);
        } catch (const NotAvailable& error) {
            throw NotAvailable(std::string(error.what()) + " An own desktop needs it. Install the package xvfb.");
        }
        close(ends[1]);
        variables["DISPLAY"] = ":" + readNumber(ends[0]);
        variables["XAUTHORITY"] = secret;
        close(ends[0]);
    }

    ~VirtualScreen() {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
    VirtualScreen(const VirtualScreen&) = delete;
    VirtualScreen& operator=(const VirtualScreen&) = delete;

    /** Get the number of the process. */
    pid_t process() const { return process_; }

private:
    /**
     * Make the file with the secret of the screen.
     * @param variables  The variables of the user.
     * @return The path.
     */
    std::string makeSecret(const Environment& variables) {
        const auto runtime = variables.find("XDG_RUNTIME_DIR");
        const bool usable = runtime != variables.end() && access(runtime->second.c_str(), W_OK) == 0;
        std::string name = (usable ? runtime->second : std::string("/tmp")) + "/solidvnc-XXXXXX";
        if (!mkdtemp(name.data())) throw NotAvailable("The program cannot make a directory for the desktop.");
        directory_ = name;
        std::random_device random;
        std::string secret;
        while (secret.size() < 16) secret += static_cast<char>(random());
        // The format of the program xauth. This entry is for all hosts (0xFFFF) and all numbers of a display.
        static constexpr std::string_view kMethod = "MIT-MAGIC-COOKIE-1";
        ByteWriter entry;
        entry.u16(0xFFFF).u16(0).u16(0).u16(static_cast<std::uint16_t>(kMethod.size()));
        entry.text(kMethod);
        entry.u16(static_cast<std::uint16_t>(secret.size()));
        entry.text(secret);
        const auto data = entry.data();
        const std::string path = directory_ + "/Xauthority";
        writeFile(path, std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), FileAccess::Owner);
        return path;
    }

    /**
     * Read the number of the display, which the X server writes when it is ready.
     * @param file  The end of the pipe.
     */
    static std::string readNumber(int file) {
        std::string number;
        const auto end = Clock::now() + kStartTime;
        while (!number.ends_with('\n')) {
            pollfd item{file, POLLIN, 0};
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now());
            char letter = 0;
            if (left <= 0ms || poll(&item, 1, static_cast<int>(left.count())) <= 0 || read(file, &letter, 1) != 1) {
                throw NotAvailable("The X server of the desktop did not start.");
            }
            number += letter;
        }
        number.pop_back();
        return number;
    }

    std::string directory_;
    pid_t process_ = 0;
};

/**
 * Get the command of the first desktop in the list of the computer.
 * @return The command, or an empty text.
 */
std::string firstListedDesktop() {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/usr/share/xsessions", error)) {
        std::ifstream file(entry.path());
        for (std::string line; std::getline(file, line);) {
            if (line.starts_with("Exec=")) return line.substr(5);
        }
    }
    return {};
}

/**
 * Find the command that starts the programs of the desktop.
 * @param selected  The command from the settings, or an empty text.
 * @throws NotAvailable  The computer has no desktop.
 */
std::vector<std::string> desktopCommand(const std::string& selected) {
    if (!selected.empty()) return {"/bin/sh", "-c", selected};
    // These programs of Debian, Fedora and SUSE also use the file .xsession of the user.
    for (const char* path : {"/etc/X11/Xsession", "/etc/X11/xinit/Xsession", "/etc/X11/xdm/Xsession"}) {
        if (access(path, X_OK) == 0) return {path};
    }
    const std::string listed = firstListedDesktop();
    if (listed.empty()) throw NotAvailable("This computer has no desktop environment. The administrator can use the setting desktop-command.");
    return {"/bin/sh", "-c", listed};
}

/**
 * Send the answer to the service.
 * @param connection  The connection.
 * @param kind        The type of the answer.
 * @param text        The variables or the cause.
 */
void answer(Stream& connection, DesktopAnswer kind, const std::string& text) {
    const std::string message = static_cast<char>(kind) + text + '\0';
    connection.write({reinterpret_cast<const std::uint8_t*>(message.data()), message.size()});
}

/** End all programs in the group of this process, without this process. */
void endPrograms() {
    std::signal(SIGTERM, SIG_IGN);
    kill(0, SIGTERM);
    const auto end = Clock::now() + kEndTime;
    while (Clock::now() < end) {
        const pid_t ended = waitpid(-1, nullptr, WNOHANG);
        if (ended < 0) return;
        if (ended == 0) std::this_thread::sleep_for(kPace / 2);
    }
}

/**
 * Operate the desktop until the programs of the user end, or until the signal SIGTERM. The process has the rights of the user.
 * @param connection  The connection to the service, for the answer.
 * @param variables   The variables of the user.
 * @param size        The size of the screen.
 * @param command     The command from the settings.
 */
void operateDesktop(SocketStream& connection, Environment variables, const std::string& size, const std::string& command) {
    const std::vector<std::string> programs = desktopCommand(command);
    const VirtualScreen screen(variables, size);
    std::string text;
    // The helper needs only these. Its other variables come from the service.
    for (const char* name : {"DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "XDG_SESSION_ID", "DBUS_SESSION_BUS_ADDRESS", "LANG"}) {
        if (const auto found = variables.find(name); found != variables.end()) text += found->first + "=" + found->second + "\n";
    }
    // Other programs for a logon screen also use this file. The messages are private, thus they are not for the service.
    const pid_t session = startProgram(programs, variables, messageFile(variables));
    answer(connection, DesktopAnswer::Ready, text);
    const std::atomic<bool>& stop = stopOnSignal();
    while (!stop) {
        const pid_t ended = waitpid(-1, nullptr, WNOHANG);
        if (ended == session || ended == screen.process() || ended < 0) break;
        if (ended == 0) std::this_thread::sleep_for(kPace);
    }
    endPrograms();
}

/**
 * Do the work of the process with the rights of the user.
 * @param connection  The connection to the service.
 * @param user        The user.
 * @param variables   The variables of the session.
 * @param size        The size of the screen.
 * @param command     The command from the settings.
 * @return The exit code.
 */
int runAsUser(SocketStream& connection, const LinuxUser& user, const Environment& variables, const std::string& size,
              const std::string& command) {
    try {
        // The groups are already correct, and some can come from PAM.
        if (setsid() < 0 || setgid(user.group) != 0 || setuid(user.id) != 0) throw NotAvailable("The program cannot use the account.");
        if (chdir(user.home.c_str()) != 0 && chdir("/") != 0) return 1;
        umask(022);
        operateDesktop(connection, variables, size, command);
        return 0;
    } catch (const std::exception& error) {
        answer(connection, DesktopAnswer::Failed, error.what());
        endPrograms();
        return 1;
    }
}

/**
 * Wait until the process of the user ends. If the service closes the connection, end the desktop.
 * @param process     The process.
 * @param connection  The number of the connection.
 */
void watch(pid_t process, int connection) {
    bool ending = false;
    Clock::time_point end;
    while (waitpid(process, nullptr, WNOHANG) == 0) {
        pollfd item{connection, POLLIN, 0};
        if (ending) {
            if (Clock::now() > end) kill(-process, SIGKILL);
            std::this_thread::sleep_for(kPace);
        } else if (poll(&item, 1, static_cast<int>(kPace.count())) > 0 || stopOnSignal()) {
            ending = true;
            end = Clock::now() + kPatience;
            kill(process, SIGTERM);
        }
    }
}

}  // namespace

int runDesktop(const std::string& connection) {
    needRoot();
    const int number = std::stoi(connection);
    fcntl(number, F_SETFD, FD_CLOEXEC);
    SocketStream stream(number);
    try {
        const LinuxUser user = findLinuxUser(environment(desktop_variable::kUser));
        const std::string size = environment(desktop_variable::kSize);
        const std::string command = environment(desktop_variable::kCommand);
        const UserSession session(user);
        Environment variables = session.environment();
        variables.merge(user.environment());
        const pid_t child = fork();
        if (child < 0) throw NotAvailable("The system cannot start a process.");
        if (child == 0) _exit(runAsUser(stream, user, variables, size, command));
        watch(child, number);
        return 0;
    } catch (const std::exception& error) {
        answer(stream, DesktopAnswer::Failed, error.what());
        return 1;
    }
}

}  // namespace solidvnc::server
