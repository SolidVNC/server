// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <string>

#include "control/control_server.h"
#include "router/port_keeper.h"
#include "service/activity_log.h"
#include "service/gatekeeper.h"
#include "service/gateway_door.h"
#include "service/seat.h"
#include "service/settings.h"
#include "service/vnc_server.h"
#include "solidvnc/base/files.h"
#include "solidvnc/policy/policy.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/**
 * Keeps the server in operation, and answers the window with the settings.
 *
 * After a change of the settings, or after a problem, the host starts the
 * server again with the new settings. User mode and service mode each have a
 * class that connects the server to the computer.
 */
class ServerHost : private ControlTarget, private ServerObserver {
public:
    ~ServerHost() override = default;

    /**
     * Operate the server. On macOS, this must be the main thread in user mode.
     * @param stop  True to stop. A signal handler can change it.
     * @throws AlreadyOperates  A different server of the same mode operates on this computer.
     */
    void run(const std::atomic<bool>& stop);

protected:
    /**
     * Prepare the host.
     * @param mode        The mode.
     * @param directory   The directory with the settings and the certificate.
     * @param log         The activity log. It must exist longer than this object.
     * @param recordings  The directory for the recordings, if the settings do not have one.
     */
    ServerHost(ServerMode mode, std::string directory, ActivityLog& log, std::string recordings)
        : mode_(mode), directory_(std::move(directory)), recordings_(std::move(recordings)), log_(log) {}

    /**
     * Get the usual directory for the recordings.
     * @param directory  The directory with the settings.
     */
    static std::string besideSettings(const std::string& directory) { return joinPath(directory, "recordings"); }

    /** Read the settings of this computer, without the policies of the organization. */
    virtual ServerSettings load() const;

    /**
     * Connect the computer, and call serve().
     * @param settings  The settings.
     */
    virtual void operate(const ServerSettings& settings) = 0;

    /** Do some work when the server accepts connections, or when it could not start. */
    virtual void onStarted() {}

    /**
     * Accept connections until the host must stop, or start the server again.
     * @param settings  The settings.
     * @param desktop   The Platform that all users share, or the DesktopSource for own desktops.
     * @param doorway   Examines the users.
     */
    template <class Desktop>
    void serve(const ServerSettings& settings, Desktop& desktop, Doorway& doorway);

    /**
     * Write a problem to the log.
     * @param text  The problem.
     */
    void report(const std::string& text) { log_.add({Activity::Problem, "", "", text}); }

    /** Get the certificate. Use this function only after the start. */
    const tls::Credentials& credentials() const { return *credentials_; }

    /** Get the port of the server. */
    int port() const { return port_; }

private:
    ControlMessage state() override;
    ControlMessage settings(bool administrator) override;
    void change(const ControlMessage& change) override;
    void disconnect(int guest) override;
    void stop() override;
    void chat(const std::string& text) override;
    void sendFiles(int guest, const std::vector<std::pair<std::string, std::string>>& files) override;
    void record(bool on) override;
    void useOneTimeCode(bool on) override;
    void onGuestsChanged() override;
    void onNotice(const std::string& text) override;
    bool onChat(const std::string& text, const std::string& sender) override;
    void onTransfers(const std::vector<FileTransfer>& transfers) override;

    /**
     * Keep the problem that stops the server, and tell the windows.
     * @param problem  The problem, or an empty text if the server operates.
     */
    void setProblem(const std::string& problem);

    /**
     * Add the result of the router to the state.
     * @param values  The values of the state.
     */
    void addRouter(std::vector<std::pair<std::string, std::string>>& values) const;

    /**
     * Add the codes, or the problem of the gateway, to the state.
     * @param values  The values of the state.
     */
    void addGateway(std::vector<std::pair<std::string, std::string>>& values) const;

    /**
     * Open the ways from the internet that the settings permit.
     * @param settings  The settings.
     * @param server   The server. It must exist longer than the ways.
     */
    void openWays(const ServerSettings& settings, VncServer& server);

    /** Tell if the server must stop now. */
    bool mustEnd() const { return mustStop() || again_; }

    /** Tell if the host must stop now. */
    bool mustStop() const { return *stop_ || stopWanted_; }

    const ServerMode mode_;
    const std::string directory_;
    const std::string recordings_;
    ActivityLog& log_;
    const std::atomic<bool>* stop_ = nullptr;
    std::atomic<bool> stopWanted_{false};  ///< The window wants the end of the server.
    std::atomic<bool> again_{false};  ///< The settings are different now.
    std::atomic<int> port_{0};
    policy::Policy policy_;   ///< The policies that the server uses. Only run() changes them.
    std::mutex changeMutex_;  ///< Only one change at a time can write the file.
    std::mutex mutex_;        ///< Protects the values below.
    std::optional<tls::Credentials> credentials_;
    ServerSettings current_;
    std::string problem_ = "The server starts.";
    VncServer* server_ = nullptr;
    std::unique_ptr<PortKeeper> router_;  ///< Null if the settings do not open the port of the router.
    std::unique_ptr<GatewayDoor> gateway_;  ///< Null if the settings have no gateway.
    std::unique_ptr<ControlServer> control_;  ///< The last member, because its threads use the others.
};

/** Shares the desktop of the current user. */
class UserHost : public ServerHost {
public:
    using Values = std::vector<std::pair<std::string, std::string>>;

    /**
     * Prepare the host.
     * @param directory  The directory with the settings and the certificate.
     * @param log        The activity log. It must exist longer than this object.
     * @param values     The settings from the command line. They have priority over the file.
     * @throws SettingError  A value is not correct.
     */
    UserHost(const std::string& directory, ActivityLog& log, Values values);

protected:
    ServerSettings load() const override;
    void operate(const ServerSettings& settings) override;
    void onStarted() override;
    /** Only the current user can connect to this server. */
    bool atComputer(std::uint32_t) override { return true; }

private:
    const Values values_;
    std::unique_ptr<Platform> platform_;
};

/** Shares the monitor of the computer, or gives each user an own desktop, as a service. */
class SeatHost : public ServerHost {
public:
    /**
     * Prepare the host.
     * @param directory   The directory with the settings and the certificate.
     * @param seat        The monitor. It must exist longer than this object.
     * @param log         The activity log. It must exist longer than this object.
     * @param started     Called one time or more, when the service operates.
     * @param recordings  The directory for the recordings. If it is empty, they are beside the settings.
     */
    SeatHost(const std::string& directory, Seat& seat, ActivityLog& log, std::function<void()> started = [] {},
             const std::string& recordings = {})
        : ServerHost(ServerMode::Service, directory, log, recordings.empty() ? besideSettings(directory) : recordings),
          seat_(seat),
          started_(std::move(started)) {}

protected:
    void operate(const ServerSettings& settings) override;
    void onStarted() override { started_(); }
    bool atComputer(std::uint32_t login) override { return sharesMonitor_ && seat_.hasMonitor(login); }

private:
    Seat& seat_;
    std::atomic<bool> sharesMonitor_{true};  ///< If not, the person at the monitor cannot chat with the users.
    const std::function<void()> started_;
};

}  // namespace solidvnc::server
