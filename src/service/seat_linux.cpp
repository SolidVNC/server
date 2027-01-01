// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "seat_linux.h"

#include <sys/stat.h>
#include <systemd/sd-login.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>

#include "linux_program.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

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
    if (!session || !someoneLoggedOn() || findLinuxUser(session->user).name != account.name) return LogonStep::None;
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
    const LinuxUser user = findLinuxUser(session->user);
    Environment variables = desktopEnvironment(*session);
    variables["XDG_SESSION_ID"] = session->id;
    variables["XDG_RUNTIME_DIR"] = "/run/user/" + std::to_string(session->user);
    variables.merge(user.environment());
    LinuxProgram helper = startLinuxProgram("--helper", &user, variables, kHelperPatience);
    return {std::move(helper.process), std::move(helper.stream), person ? user.name : std::string()};
}

}  // namespace solidvnc::server
