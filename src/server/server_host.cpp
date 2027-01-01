// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "server_host.h"

#include <chrono>
#include <thread>

#include "run_server.h"
#include "service/credentials.h"
#include "service/helper_keeper.h"
#include "service/local_addresses.h"
#include "service/managed_settings.h"
#include "service/service_doorway.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
constexpr auto kPace = 100ms;  ///< A signal handler can only change a value, thus the threads look at it.

/** The time between two attempts to start the server. */
constexpr auto kRetry = 5s;

/** The time between two tests for new policies. */
constexpr auto kPolicyPace = 10s;

/** Read the policies of the organization. */
policy::Policy readPolicy() { return policy::systemPolicy(policy::Program::Server); }

}  // namespace

ServerSettings ServerHost::load() const { return loadSettings(directory_); }

void ServerHost::run(const std::atomic<bool>& stop) {
    stop_ = &stop;
    try {
        ControlTarget& target = *this;
        control_ = std::make_unique<ControlServer>(controlAddress(mode_), mode_, target);
    } catch (const AlreadyOperates&) {
        throw;
    } catch (const std::exception& error) {
        // The clients can connect without the window.
        report(std::string("The settings window cannot connect. ") + error.what());
    }
    std::string reported;
    while (!mustStop()) {
        again_ = false;
        try {
            if (!credentials_) {
                auto credentials = loadCredentials(directory_, computerName());
                const std::scoped_lock lock(mutex_);
                credentials_ = std::move(credentials);
            }
            policy_ = readPolicy();
            const ServerSettings settings = withPolicy(load(), policy_);
            {
                const std::scoped_lock lock(mutex_);
                current_ = settings;
            }
            operate(settings);
            reported.clear();
        } catch (const std::exception& error) {
            if (error.what() != reported) report(error.what());
            reported = error.what();
            setProblem(reported);
            onStarted();
            const auto next = std::chrono::steady_clock::now() + kRetry;
            while (!mustEnd() && std::chrono::steady_clock::now() < next) std::this_thread::sleep_for(kPace);
        }
    }
    control_.reset();
}

template <class Desktop>
void ServerHost::serve(const ServerSettings& settings, Desktop& desktop, Doorway& doorway) {
    ServerSettings complete = settings;
    if (complete.recordDirectory.empty()) complete.recordDirectory = recordings_;
    VncServer server(complete, desktop, doorway, credentials(), log_, computerName(), this);
    port_ = server.port();
    {
        const std::scoped_lock lock(mutex_);
        server_ = &server;
    }
    openWays(settings, server);
    setProblem({});
    onStarted();
    std::atomic<bool> ended{false};
    std::thread watcher([&] {
        PolicyWatch policies(policy_, readPolicy);
        auto next = std::chrono::steady_clock::now() + kPolicyPace;
        while (!mustEnd() && !ended) {
            std::this_thread::sleep_for(kPace);
            if (std::chrono::steady_clock::now() < next) continue;
            next += kPolicyPace;
            if (policies.changed()) {
                log_.add({Activity::SettingsChanged, "", "", "The policy of the organization changed."});
                again_ = true;
            }
        }
        server.stop();
    });
    server.run();
    ended = true;
    watcher.join();
    std::unique_ptr<PortKeeper> router;
    std::unique_ptr<GatewayDoor> gateway;
    {
        const std::scoped_lock lock(mutex_);
        server_ = nullptr;
        router = std::move(router_);
        gateway = std::move(gateway_);
    }
    // The end of these objects can use some time, thus the state must stay available.
}

void ServerHost::openWays(const ServerSettings& settings, VncServer& server) {
    // Without encryption, a stranger on the internet could read the password.
    if (settings.encryption == Encryption::Optional) return;
    const auto changed = [this] { onGuestsChanged(); };
    std::unique_ptr<PortKeeper> router;
    std::unique_ptr<GatewayDoor> gateway;
    if (settings.routerPort) router = std::make_unique<PortKeeper>(static_cast<std::uint16_t>(port()), changed);
    if (!settings.gateway.empty()) {
        gateway = std::make_unique<GatewayDoor>(
            GatewaySettings{parseGateway(settings.gateway), settings.gatewayKey, settings.gatewaySignature, loadGatewaySecret(directory_)},
            changed, [&server](std::unique_ptr<Stream> stream) { server.welcome(std::move(stream), "gateway"); });
    }
    const std::scoped_lock lock(mutex_);
    router_ = std::move(router);
    gateway_ = std::move(gateway);
}

void ServerHost::setProblem(const std::string& problem) {
    {
        const std::scoped_lock lock(mutex_);
        problem_ = problem;
    }
    onGuestsChanged();
}

ControlMessage ServerHost::state() {
    const std::scoped_lock lock(mutex_);
    const std::vector<GuestInfo> guests = server_ ? server_->guests() : std::vector<GuestInfo>{};
    const char* const condition = !problem_.empty() ? "problem" : guests.empty() ? "ready" : "connected";
    ControlMessage message{"state",
                           {{"version", std::to_string(kControlVersion)},
                            {"mode", mode_ == ServerMode::Service ? "service" : "user"},
                            {"condition", condition},
                            {"computer", computerName()},
                            {"port", std::to_string(port_ != 0 ? port_.load() : current_.port)},
                            {"encryption", getSetting(current_, "encryption")}}};
    auto& values = message.values;
    if (!problem_.empty()) values.emplace_back("problem", problem_);
    if (credentials_) {
        const ServerIdentity identity = credentials_->identity();
        values.emplace_back("signature", identity.fingerprint);
        values.emplace_back("catchphrase", identity.catchphrase);
    }
    for (const std::string& address : localAddresses()) {
        values.emplace_back(isTailscale(address) ? "tailscale-address" : "address", address);
    }
    addRouter(values);
    addGateway(values);
    if (server_ && server_->records()) values.emplace_back("recording", "on");
    for (const GuestInfo& guest : guests) {
        values.emplace_back("guest", std::to_string(guest.number) + " " + guest.address + " " + guest.user);
        if (has(guest.features, Feature::Chat)) values.emplace_back("chat-guest", std::to_string(guest.number));
        if (has(guest.features, Feature::FilesToClient)) values.emplace_back("file-guest", std::to_string(guest.number));
        if (guest.records) values.emplace_back("record-guest", std::to_string(guest.number));
    }
    return message;
}

void ServerHost::addRouter(std::vector<std::pair<std::string, std::string>>& values) const {
    if (!current_.routerPort) return;
    if (current_.encryption == Encryption::Optional) {
        values.emplace_back("router-problem", "The server opens no router port, because the encryption is optional.");
    } else if (router_) {
        const PortKeeper::Status status = router_->status();
        if (!status.internet.host.empty()) {
            values.emplace_back("internet-address", status.internet.host + " " + std::to_string(status.internet.port));
        }
        if (!status.problem.empty()) values.emplace_back("router-problem", status.problem);
    }
}

void ServerHost::addGateway(std::vector<std::pair<std::string, std::string>>& values) const {
    if (current_.gateway.empty()) return;
    values.emplace_back("gateway", current_.gateway);
    if (current_.encryption == Encryption::Optional) {
        values.emplace_back("gateway-problem", "The server does not use the gateway, because the encryption is optional.");
    } else if (gateway_) {
        const auto [state, stranger] = gateway_->status();
        if (!state.permanentCode.empty()) values.emplace_back("code", p2p::formatGatewayCode(state.permanentCode));
        if (!state.oneTimeCode.empty()) values.emplace_back("one-time-code", p2p::formatGatewayCode(state.oneTimeCode));
        if (!state.problem.empty()) values.emplace_back("gateway-problem", state.problem);
        if (stranger) {
            values.emplace_back("new-gateway-signature", stranger->fingerprint);
            values.emplace_back("new-gateway-catchphrase", stranger->catchphrase);
        }
    }
}

ControlMessage ServerHost::settings(bool administrator) {
    const policy::Policy policy = readPolicy();
    const ServerSettings settings = withPolicy(load(), policy);
    ControlMessage message{"settings", {}};
    for (const SettingInfo& info : settingTable()) {
        std::string value = getSetting(settings, info);
        // A window can send only the values that the person changed. Thus the stars do not become the new value.
        if (info.secret && !administrator && !value.empty()) value = "********";
        message.values.emplace_back(info.name, std::move(value));
    }
    for (const auto& [name, value] : policy.values()) message.values.emplace_back("locked", name);
    return message;
}

void ServerHost::change(const ControlMessage& change) {
    const std::scoped_lock lock(changeMutex_);
    ServerSettings settings = loadSettings(directory_);
    const ServerSettings old = settings;
    const policy::Policy policy = readPolicy();
    for (const auto& [name, value] : change.values) {
        if (policy.find(name)) throw SettingError("Your organization manages the setting \"" + name + "\".");
        setSetting(settings, name, value);
    }
    // The certificate belongs to the old gateway. A command can change the two values together.
    if (settings.gateway != old.gateway && settings.gatewaySignature == old.gatewaySignature) settings.gatewaySignature.clear();
    if (settings == old) return;
    writeFile(joinPath(directory_, "server.conf"), formatSettings(settings), FileAccess::Owner);
    log_.add({Activity::SettingsChanged, "", "", ""});
    again_ = true;
}

void ServerHost::disconnect(int guest) {
    const std::scoped_lock lock(mutex_);
    if (server_) server_->disconnect(guest);
}

void ServerHost::stop() {
    if (mode_ == ServerMode::Service) throw std::runtime_error("Use --uninstall to stop the service.");
    stopWanted_ = true;
}

void ServerHost::onGuestsChanged() {
    if (control_) control_->stateChanged();
}

void ServerHost::chat(const std::string& text) {
    const std::scoped_lock lock(mutex_);
    if (!server_) throw std::runtime_error("The server does not operate now.");
    server_->chat(text);
}

void ServerHost::record(bool on) {
    const std::scoped_lock lock(mutex_);
    if (!server_) throw std::runtime_error("The server does not operate now.");
    server_->record(on);
}

void ServerHost::useOneTimeCode(bool on) {
    const std::scoped_lock lock(mutex_);
    if (!gateway_) throw std::runtime_error("The server does not use a gateway.");
    gateway_->useOneTimeCode(on);
}

void ServerHost::sendFiles(int guest, const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<FileToSend> list;
    for (const auto& [path, name] : files) list.push_back({path, name});
    const std::scoped_lock lock(mutex_);
    if (!server_) throw std::runtime_error("The server does not operate now.");
    server_->sendFiles(guest, list);
}

void ServerHost::onTransfers(const std::vector<FileTransfer>& transfers) {
    if (!control_) return;
    ControlMessage message{"transfers", {}};
    for (const bool outgoing : {false, true}) {
        std::uint64_t count = 0, size = 0, position = 0;
        for (const FileTransfer& transfer : transfers) {
            if (transfer.outgoing != outgoing) continue;
            ++count;
            size += transfer.size;
            position += transfer.position;
        }
        if (count == 0) continue;
        message.values.emplace_back(outgoing ? "sending" : "receiving",
                                    std::to_string(count) + " " + std::to_string(position) + " " + std::to_string(size));
    }
    control_->showTransfers(message);
}

bool ServerHost::onChat(const std::string& text, const std::string& sender) { return control_ && control_->chat(text, sender); }

void ServerHost::onNotice(const std::string& text) {
    if (control_) control_->tell(text);
}

UserHost::UserHost(const std::string& directory, ActivityLog& log, Values values)
    : ServerHost(ServerMode::User, directory, log, besideSettings(directory)), values_(std::move(values)) {
    // Find a wrong value now. A later start again could not correct it.
    ServerSettings settings;
    for (const auto& [name, value] : values_) setSetting(settings, name, value);
}

ServerSettings UserHost::load() const {
    ServerSettings settings = ServerHost::load();
    for (const auto& [name, value] : values_) setSetting(settings, name, value);
    return settings;
}

void UserHost::operate(const ServerSettings& settings) {
    // Keep the connection to the desktop, because some systems ask the person for each new one.
    if (!platform_) {
        platform_ = makePlatform();
        // The person who starts the server is at the computer. Later, nobody could answer.
        platform_->requestPermission();
    }
    UserDoorway doorway(*platform_);
    serve(settings, *platform_, doorway);
}

void UserHost::onStarted() {
    if (port() != 0) showIdentity(credentials(), port());
}

void SeatHost::operate(const ServerSettings& settings) {
    DesktopSource* const desktops = seat_.desktops();
    sharesMonitor_ = !settings.ownDesktop;
    if (settings.ownDesktop) {
        // Never share the monitor instead, because this is less private.
        if (!desktops) throw NotAvailable("This system cannot give each user an own desktop. Set own-desktop to off.");
        ServerSettings changed = settings;
        // No monitor and no local keyboard is part of an own desktop, and it has no logon screen.
        changed.blankScreen = changed.blockLocalInput = changed.passSignIn = false;
        OwnDesktopDoorway doorway;
        return serve(changed, *desktops, doorway);
    }
    if (desktops) desktops->closeAll();
    const auto problem = [this](const std::string& text) { report(text); };
    HelperPlatform platform(settings.directX, problem, [this] { seat_.pressSecureAttention(); });
    const HelperKeeper keeper(seat_, platform, problem);
    ServiceDoorway doorway(platform, seat_);
    serve(settings, platform, doorway);
}

}  // namespace solidvnc::server
