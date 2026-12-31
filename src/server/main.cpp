// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The server in user mode. It shares the desktop of the user that starts it.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "service/credentials.h"
#include "service/user_doorway.h"
#include "service/vnc_server.h"

using namespace solidvnc;
using namespace solidvnc::server;

namespace {

std::atomic<bool> g_stop{false};

/** The values from the command line. */
struct Options {
    std::filesystem::path directory;
    solidvnc::server::ServerSettings settings;
    bool help = false;
};

/** Get the directory for the settings and the certificate. */
std::filesystem::path settingsDirectory() {
#ifdef _WIN32
    constexpr const char* kVariables[][2] = {{"SOLIDVNC_CONFIG_DIR", ""}, {"APPDATA", "SolidVNC"}, {"windir", "SolidVNC"}};
#elif defined(__APPLE__)
    constexpr const char* kVariables[][2] = {{"SOLIDVNC_CONFIG_DIR", ""},
                                             {"HOME", "Library/Application Support/SolidVNC"}};
#else
    constexpr const char* kVariables[][2] = {
        {"SOLIDVNC_CONFIG_DIR", ""}, {"XDG_CONFIG_HOME", "solidvnc"}, {"HOME", ".config/solidvnc"}};
#endif
    for (const auto& [variable, name] : kVariables) {
        if (const char* value = std::getenv(variable); value && *value) return std::filesystem::path(value) / name;
    }
    return ".";
}

/**
 * Read the settings file and the command line.
 * @param count      The number of arguments.
 * @param arguments  The arguments.
 * @throws SettingError  A setting is not correct.
 */
Options readOptions(int count, char** arguments) {
    Options options;
    options.directory = settingsDirectory();
    if (std::ifstream file(options.directory / "server.conf"); file) {
        options.settings = parseSettings(std::string(std::istreambuf_iterator<char>(file), {}));
    }
    for (int i = 1; i < count; ++i) {
        const std::string_view argument = arguments[i];
        const auto equals = argument.find('=');
        if (argument == "--help") {
            options.help = true;
        } else if (argument.starts_with("--") && equals != argument.npos) {
            setSetting(options.settings, argument.substr(2, equals - 2), argument.substr(equals + 1));
        } else {
            throw SettingError("The option \"" + std::string(argument) + "\" is not correct. Use --name=value.");
        }
    }
    return options;
}

/** Write the options to the terminal. */
void showHelp() {
    std::puts("solidvnc-server shares the desktop of the current user.\n\nUsage: solidvnc-server [--name=value ...]\n");
    for (const SettingInfo& info : settingTable()) std::printf("  --%-18s %s\n", info.name, info.help);
}

/** Get the name of this computer. */
std::string computerName() {
    for (const char* variable : {"COMPUTERNAME", "HOSTNAME"}) {
        if (const char* value = std::getenv(variable); value && *value) return value;
    }
    std::string name;
#ifndef _WIN32
    char text[256] = {};
    if (gethostname(text, sizeof text - 1) == 0) name = text;
#endif
    return name.empty() ? "SolidVNC server" : name;
}

/**
 * Operate the server until the user stops it.
 * @param options  The values from the command line.
 */
void serve(const Options& options) {
    const std::string name = computerName();
    const tls::Credentials credentials = loadCredentials(options.directory, name);
    ActivityLog log([](std::string_view line) {
        std::printf("%.*s\n", static_cast<int>(line.size()), line.data());
        std::fflush(stdout);
    });
    const auto platform = makePlatform();
    UserDoorway doorway;
    VncServer server(options.settings, *platform, doorway, credentials, log, name);

    const ServerIdentity identity = credentials.identity();
    std::printf("Computer:    %s\nPort:        %d\nSignature:   %s\nCatchphrase: %s\n", name.c_str(), server.port(),
                identity.fingerprint.c_str(), identity.catchphrase.c_str());
    std::fflush(stdout);

    // A signal handler can only change a value, thus a thread looks at it.
    std::atomic<bool> ended{false};
    std::thread watcher([&] {
        while (!g_stop && !ended) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();
    });
    server.run();
    ended = true;
    watcher.join();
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
    try {
        const Options options = readOptions(count, arguments);
        if (options.help) showHelp();
        else serve(options);
        return 0;
    } catch (const SettingError& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
