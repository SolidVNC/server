// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The server program. Without a command, it operates in user mode.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "control/control_client.h"
#include "server_host.h"
#include "service.h"
#include "service/managed_settings.h"
#include "solidvnc/base/files.h"

using namespace solidvnc;
using namespace solidvnc::server;

namespace {

std::atomic<bool> g_stop{false};

/** The work of the program. */
enum class Command { ShareDesktop, Help, Install, Uninstall, Service, Helper, Desktop, State, Change, Disconnect, StartRecording, StopRecording, NewCode, RemoveCode, PolicyFiles };

/** The values from the command line. */
struct Options {
    Command command = Command::ShareDesktop;
    std::vector<std::pair<std::string, std::string>> settings;
    std::string connection;  ///< For the helper and the own desktop.
    std::string directory;   ///< For the policy files.
    bool system = false;     ///< For the helper.
};

/**
 * Read the command line.
 * @param count      The number of arguments.
 * @param arguments  The arguments.
 * @throws SettingError  An argument is not correct.
 */
Options readOptions(int count, char** arguments) {
    static constexpr std::pair<std::string_view, Command> kCommands[] = {{"--help", Command::Help},
                                                                         {"--install", Command::Install},
                                                                         {"--uninstall", Command::Uninstall},
                                                                         {"--service", Command::Service},
                                                                         {"--state", Command::State},
                                                                         {"--change", Command::Change},
                                                                         {"--disconnect", Command::Disconnect},
                                                                         {"--start-recording", Command::StartRecording},
                                                                         {"--stop-recording", Command::StopRecording},
                                                                         {"--one-time-code", Command::NewCode},
                                                                         {"--remove-code", Command::RemoveCode}};
    Options options;
    for (int i = 1; i < count; ++i) {
        const std::string_view argument = arguments[i];
        const auto command = std::ranges::find(kCommands, argument, &std::pair<std::string_view, Command>::first);
        const auto equals = argument.find('=');
        if (command != std::end(kCommands)) {
            options.command = command->second;
        } else if (argument == "--system") {
            options.system = true;
        } else if (argument.starts_with("--helper=")) {
            options.command = Command::Helper;
            options.connection = argument.substr(equals + 1);
        } else if (argument.starts_with("--desktop=")) {
            options.command = Command::Desktop;
            options.connection = argument.substr(equals + 1);
        } else if (argument.starts_with("--policy-files=")) {
            options.command = Command::PolicyFiles;
            options.directory = argument.substr(equals + 1);
        } else if (argument.starts_with("--") && equals != argument.npos) {
            options.settings.emplace_back(argument.substr(2, equals - 2), argument.substr(equals + 1));
        } else {
            throw SettingError("The option \"" + std::string(argument) + "\" is not correct. Use --name=value.");
        }
    }
    if (options.command != Command::ShareDesktop && options.command != Command::Change && !options.settings.empty()) {
        throw SettingError("The service reads its settings only from the file server.conf.");
    }
    return options;
}

/** Write the options to the terminal. */
void showHelp() {
    std::puts("solidvnc-server shares the desktop of the current user.\n\nUsage: solidvnc-server [--name=value ...]\n\n"
              "  --install            Install the service, which operates without a user\n"
              "  --uninstall          Remove the service\n"
              "  --state              Show the state of the server that operates\n"
              "  --change             Change its settings, for example --change --port=5901\n"
              "  --disconnect         Disconnect all users\n"
              "  --start-recording    Record the session to a file, until the last user disconnects\n"
              "  --stop-recording     End the recording\n"
              "  --one-time-code      Get a code from the gateway, for one connection\n"
              "  --remove-code        Remove this code\n"
              "  --policy-files=DIR   Write the files for the Group Policy editor of Windows\n");
    for (const SettingInfo& info : settingTable()) std::printf("  --%-18s %s\n", info.name, info.help);
}

/**
 * Share the desktop of the current user until the user stops the program.
 * @param options  The values from the command line.
 */
void shareDesktop(const Options& options) {
    ActivityLog log([](std::string_view line) {
        std::printf("%.*s\n", static_cast<int>(line.size()), line.data());
        std::fflush(stdout);
    });
    UserHost(settingsDirectory(), log, options.settings).run(g_stop);
}

/**
 * Send a request to the server on this computer. The service has priority over a server in user mode.
 * @param request  The request.
 * @return The answer.
 */
ControlMessage askServer(const ControlMessage& request) {
    auto client = ControlClient::connect(ServerMode::Service);
    if (!client) client = ControlClient::connect(ServerMode::User);
    if (!client) throw std::runtime_error("There is no SolidVNC server in operation.");
    return client->ask(request);
}

/**
 * Write the files for the Group Policy editor of Windows.
 * @param directory  The directory. It can be "C:\\Windows\\PolicyDefinitions".
 */
void writePolicyFiles(const std::string& directory) {
    const policy::Template files = makePolicyTemplate();
    const std::string language = joinPath(directory, "en-US");
    makeDirectory(directory);
    makeDirectory(language);
    writeFile(joinPath(directory, "SolidVNCServer.admx"), files.admx);
    writeFile(joinPath(language, "SolidVNCServer.adml"), files.adml);
}

/** Write the state of the server on this computer to the terminal. */
void showState() {
    const std::string text = formatControl(askServer({"state", {}}));
    std::printf("%s", text.c_str());
}

/**
 * Get a one-time code from the gateway, and write it to the terminal.
 * @throws std::runtime_error  The gateway does not give a code.
 */
void showNewCode() {
    const auto current = [] { return askServer({"state", {}}).value("one-time-code"); };
    const std::string old = current();
    askServer({"one-time-code", {{"on", "on"}}});
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < end) {
        if (const std::string code = current(); !code.empty() && code != old) {
            std::puts(code.c_str());
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw std::runtime_error("The gateway did not give a code.");
}

/**
 * Do the work of the command line.
 * @param options  The values from the command line.
 * @return The exit code.
 */
int perform(const Options& options) {
    switch (options.command) {
        case Command::Help: showHelp(); break;
        case Command::Install: installService(); break;
        case Command::Uninstall: removeService(); break;
        case Command::Service: return runService();
        case Command::Helper: return runHelper(options.connection, options.system);
        case Command::Desktop:
#ifdef __linux__
            return runDesktop(options.connection);
#else
            throw std::runtime_error("This system cannot give each user an own desktop.");
#endif
        case Command::State: showState(); break;
        case Command::Change: askServer({"change", options.settings}); break;
        case Command::Disconnect: askServer({"disconnect", {{"guest", "0"}}}); break;
        case Command::StartRecording: askServer({"record", {{"on", "on"}}}); break;
        case Command::StopRecording: askServer({"record", {{"on", "off"}}}); break;
        case Command::NewCode: showNewCode(); break;
        case Command::RemoveCode: askServer({"one-time-code", {{"on", "off"}}}); break;
        case Command::PolicyFiles: writePolicyFiles(options.directory); break;
        case Command::ShareDesktop: shareDesktop(options); break;
    }
    return 0;
}

}  // namespace

/**
 * Start the program.
 * @param count      The number of arguments.
 * @param arguments  The arguments.
 * @return 0 after a usual end, 1 after a problem, 2 for a wrong option.
 */
int main(int count, char** arguments) {
    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);  // A program that closes its pipe must not stop the server.
#endif
    try {
        return perform(readOptions(count, arguments));
    } catch (const SettingError& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
