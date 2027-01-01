// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "seat_macos.h"

#include <ApplicationServices/ApplicationServices.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <poll.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <thread>

#include "helper_host.h"
#include "control/socket_stream.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

/** Releases objects of Core Foundation. */
struct CoreRelease {
    void operator()(const void* object) const { CFRelease(object); }
};

/**
 * Get the user of the session that has the monitor.
 * @return The number, or nothing on the logon screen.
 */
std::optional<uid_t> consoleUser() {
    uid_t user = 0;
    const std::unique_ptr<const void, CoreRelease> name(SCDynamicStoreCopyConsoleUser(nullptr, &user, nullptr));
    if (!name || CFEqual(name.get(), CFSTR("loginwindow"))) return std::nullopt;
    return user;
}

/** Tell if the session of this program has the monitor. */
bool sessionHasMonitor() {
    const std::unique_ptr<const void, CoreRelease> session(CGSessionCopyCurrentDictionary());
    if (!session) return false;
    const void* value = CFDictionaryGetValue(static_cast<CFDictionaryRef>(session.get()), kCGSessionOnConsoleKey);
    return value && CFBooleanGetValue(static_cast<CFBooleanRef>(value));
}

/**
 * Make a local socket and its address.
 * @param path     The path.
 * @param address  Gets the address.
 */
int makeSocket(const std::string& path, sockaddr_un& address) {
    address = {};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof address.sun_path) throw std::runtime_error("The path of the socket is too long.");
    std::memcpy(address.sun_path, path.c_str(), path.size());
    const int result = socket(AF_UNIX, SOCK_STREAM, 0);
    if (result < 0) throw std::runtime_error("The system cannot make a socket.");
    return result;
}

/** The connection to a helper that launchd started. */
class MacProcess : public HelperProcess {
public:
    /** @param socket  The connection. This object uses a copy. */
    explicit MacProcess(int socket) : socket_(dup(socket)) {}
    ~MacProcess() override { close(socket_); }

    bool running() override {
        char byte = 0;
        return recv(socket_, &byte, 1, MSG_PEEK | MSG_DONTWAIT) != 0;
    }

private:
    int socket_;
};

}  // namespace

MacSeat::MacSeat(std::string path) : path_(std::move(path)) {
    sockaddr_un address;
    socket_ = makeSocket(path_, address);
    unlink(path_.c_str());
    // startHelper() examines the user of each connection, thus all users can connect.
    if (bind(socket_, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 ||
        chmod(path_.c_str(), 0666) != 0 || listen(socket_, 8) != 0) {
        close(socket_);
        throw std::runtime_error("The service cannot open " + path_ + ".");
    }
}

MacSeat::~MacSeat() {
    close(socket_);
    unlink(path_.c_str());
}

std::string MacSeat::desktop() {
    const auto user = consoleUser();
    return user ? "user " + std::to_string(*user) : "logon screen";
}

bool MacSeat::someoneLoggedOn() { return consoleUser().has_value(); }

bool MacSeat::hasMonitor(std::uint32_t login) { return consoleUser() == login; }

LogonStep MacSeat::logOn(const SignInRequest&, const Account& account) {
    const auto user = consoleUser();
    const passwd* entry = getpwnam(account.name.c_str());
    // Give the password only to a helper of the same user.
    return user && entry && entry->pw_uid == *user ? LogonStep::TypePassword : LogonStep::None;
}

StartedHelper MacSeat::startHelper() {
    // On the logon screen, the helper has the account root.
    const uid_t expected = consoleUser().value_or(0);
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < end) {
        pollfd ready{socket_, POLLIN, 0};
        if (poll(&ready, 1, 200) <= 0) continue;
        const int client = accept(socket_, nullptr, nullptr);
        if (client < 0) continue;
        auto stream = std::make_unique<SocketStream>(client);
        uid_t user = 0;
        gid_t group = 0;
        if (getpeereid(client, &user, &group) != 0 || user != expected) continue;
        auto process = std::make_unique<MacProcess>(client);
        if (!process->running()) continue;  // An old connection that already ended.
        return {std::move(process), std::move(stream), expected == 0 ? std::string() : std::to_string(expected)};
    }
    throw NotAvailable("The desktop has no helper.");
}

void runMacHelper(const std::string& path, const std::atomic<bool>& stop) {
    const auto platform = makePlatform();
    while (!stop) {
        std::this_thread::sleep_for(200ms);
        if (!sessionHasMonitor()) continue;
        sockaddr_un address;
        const int client = makeSocket(path, address);
        auto stream = std::make_unique<SocketStream>(client);
        if (connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) continue;
        HelperHost(*platform, std::move(stream)).run();
    }
}

}  // namespace solidvnc::server
