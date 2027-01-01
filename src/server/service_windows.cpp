// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// Declare all functions of Windows Vista. This file finds the new ones when the program operates.
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0600
#define WINVER 0x0600

#include "service.h"

#include "platform/windows.h"

#include <sddl.h>
#include <winsvc.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "logon/logon_pipe.h"
#include "run_server.h"
#include "server_host.h"
#include "service/credentials.h"
#include "service/log_file.h"
#include "service/seat_windows.h"
#include "solidvnc/base/files.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::server {
namespace {

char g_name[] = "SolidVNCServer";
constexpr char kPolicyKey[] = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
constexpr char kPolicy[] = "SoftwareSASGeneration";
const std::string kClassKey = std::string("SOFTWARE\\Classes\\CLSID\\") + kLogonProviderId;
const std::string kProviderKey =
    std::string("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\") + kLogonProviderId;

std::atomic<bool> g_stop{false};
SERVICE_STATUS_HANDLE g_status = nullptr;

/** Closes a handle of the service manager. */
struct ServiceCloser {
    void operator()(SC_HANDLE handle) const { CloseServiceHandle(handle); }
};
using ServiceHandle = std::unique_ptr<SC_HANDLE__, ServiceCloser>;

/** Releases memory from LocalAlloc. */
struct LocalRelease {
    void operator()(void* memory) const { LocalFree(memory); }
};

/**
 * Tell if the administrators or the system own a directory.
 * @param path  The path.
 */
bool administratorsOwn(const std::string& path) {
    DWORD size = 0;
    GetFileSecurityA(path.c_str(), OWNER_SECURITY_INFORMATION, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    PSID owner = nullptr;
    BOOL isDefault = FALSE;
    if (!GetFileSecurityA(path.c_str(), OWNER_SECURITY_INFORMATION, data.data(), size, &size) ||
        !GetSecurityDescriptorOwner(data.data(), &owner, &isDefault) || !owner) {
        return false;
    }
    for (const WELL_KNOWN_SID_TYPE type : {WinLocalSystemSid, WinBuiltinAdministratorsSid}) {
        if (IsWellKnownSid(owner, type)) return true;
    }
    return false;
}

/**
 * Get the directory for the settings of the service, and make it if necessary.
 *
 * Only administrators can open the directory, because it contains the secret key.
 * @throws std::runtime_error  A different user made the directory, thus its files are not safe.
 */
std::string serviceDirectory() {
    char base[MAX_PATH] = {};
    const auto find = findFunction<HRESULT WINAPI(HWND, int, HANDLE, DWORD, LPSTR)>("shell32.dll", "SHGetFolderPathA");
    constexpr int kCommonData = 0x23;  // CSIDL_COMMON_APPDATA
    if (!find || FAILED(find(nullptr, kCommonData, nullptr, 0, base))) {
        throw NotAvailable("This Windows has no directory for services.");
    }
    const std::string path = std::string(base) + "\\SolidVNC";

    // The owner is the group of the administrators. The system and the
    // administrators have all rights, and nobody inherits other rights.
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
            "O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1, &security, nullptr)) {
        throw windowsError("ConvertStringSecurityDescriptorToSecurityDescriptor");
    }
    const std::unique_ptr<void, LocalRelease> owner(security);
    SECURITY_ATTRIBUTES attributes{sizeof attributes, security, FALSE};
    if (!CreateDirectoryA(path.c_str(), &attributes)) {
        if (GetLastError() != ERROR_ALREADY_EXISTS) throw windowsError("CreateDirectory");
        if (!administratorsOwn(path)) {
            throw std::runtime_error("The directory " + wideToUtf8(systemToWide(path)) +
                                     " belongs to a user who is not an administrator. Remove it, and try again.");
        }
        if (!SetFileSecurityA(path.c_str(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, security)) {
            throw windowsError("SetFileSecurity");
        }
    }
    return wideToUtf8(systemToWide(path));
}

/**
 * Tell the service manager the state.
 * @param state  The state.
 * @param code   The result, for the state "stopped".
 */
void reportState(DWORD state, DWORD code = NO_ERROR) {
    SERVICE_STATUS status{};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = state;
    status.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    status.dwWin32ExitCode = code;
    status.dwWaitHint = 10000;
    SetServiceStatus(g_status, &status);
}

/** Operate the server for the service manager. */
void serve() {
    const std::string directory = serviceDirectory();
    LogFile file(joinPath(directory, "activity.log"));
    ActivityLog log([&](std::string_view line) { file.add(line); });
    WindowsSeat seat;
    SeatHost(directory, seat, log, [] { reportState(g_stop ? SERVICE_STOP_PENDING : SERVICE_RUNNING); }).run(g_stop);
}

/**
 * Do what the service manager asks.
 * @param control  The request.
 */
void WINAPI serviceControl(DWORD control) {
    if (control != SERVICE_CONTROL_STOP && control != SERVICE_CONTROL_SHUTDOWN) return;
    g_stop = true;
    reportState(SERVICE_STOP_PENDING);
}

/**
 * Write the cause of a failed start to the event log of Windows. The activity log is possibly not open.
 * @param text  The cause.
 */
void reportFailure(const char* text) {
    const HANDLE log = RegisterEventSourceA(nullptr, g_name);
    if (!log) return;
    ReportEventA(log, EVENTLOG_ERROR_TYPE, 0, 0, nullptr, 1, 0, &text, nullptr);
    DeregisterEventSource(log);
}

/** The start function for the service manager. */
void WINAPI serviceMain(DWORD, LPSTR*) {
    g_status = RegisterServiceCtrlHandlerA(g_name, serviceControl);
    reportState(SERVICE_START_PENDING);
    try {
        serve();
        reportState(SERVICE_STOPPED);
    } catch (const std::exception& error) {
        reportFailure(error.what());
        reportState(SERVICE_STOPPED, ERROR_SERVICE_SPECIFIC_ERROR);
    }
}

/** Connect to the service manager with the rights of an administrator. */
ServiceHandle openManager() {
    ServiceHandle manager(OpenSCManagerA(nullptr, nullptr, SC_MANAGER_ALL_ACCESS));
    if (!manager && GetLastError() == ERROR_ACCESS_DENIED) {
        throw NotPermitted("Start this command as an administrator.");
    }
    if (!manager) throw windowsError("OpenSCManager");
    return manager;
}

/** Get the path of this program. */
std::string programPath() {
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, path, MAX_PATH - 1) == 0) throw windowsError("GetModuleFileName");
    return path;
}

/**
 * Change the rule for the server in the firewall of Windows.
 * @param arguments  The arguments after "netsh advfirewall firewall".
 */
void changeFirewall(const std::string& arguments) {
    char system[MAX_PATH] = {};
    GetSystemDirectoryA(system, MAX_PATH);
    const std::string program = std::string(system) + "\\netsh.exe";
    std::string command = "\"" + program + "\" advfirewall firewall " + arguments;
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process)) {
        throw windowsError("netsh");
    }
    CloseHandle(process.hThread);
    const Handle owner(process.hProcess);
    WaitForSingleObject(owner.get(), 30000);
}

/** Permit a service to press Ctrl+Alt+Delete, if the administrator made no other decision. */
void permitSecureAttention() {
    HKEY key = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, kPolicyKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (RegQueryValueExA(key, kPolicy, nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND) {
        const DWORD services = 1;
        RegSetValueExA(key, kPolicy, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&services), sizeof services);
    }
    RegCloseKey(key);
}

/**
 * Write a text into the registry of the computer.
 * @param path   The key.
 * @param name   The name of the value, or null for the default value.
 * @param value  The text.
 */
void writeRegistry(const std::string& path, const char* name, const std::string& value) {
    HKEY key = nullptr;
    LONG error = RegCreateKeyExA(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (error == ERROR_SUCCESS) {
        error = RegSetValueExA(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                               static_cast<DWORD>(value.size() + 1));
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS) throw std::runtime_error("The program cannot change the registry.");
}

/** Remove solidvnc-logon.dll from the logon screen. */
void removeLogonProvider() {
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, kProviderKey.c_str());
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, (kClassKey + "\\InprocServer32").c_str());
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, kClassKey.c_str());
}

/** Add solidvnc-logon.dll to the logon screen, if it is in the directory of this program. */
void addLogonProvider() {
    const std::string program = programPath();
    const std::string library = program.substr(0, program.rfind('\\') + 1) + "solidvnc-logon.dll";
    if (GetFileAttributesA(library.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    writeRegistry(kClassKey, nullptr, "SolidVNC");
    writeRegistry(kClassKey + "\\InprocServer32", nullptr, library);
    writeRegistry(kClassKey + "\\InprocServer32", "ThreadingModel", "Apartment");
    writeRegistry(kProviderKey, nullptr, "SolidVNC");
}

/**
 * Stop a service, and wait for its end.
 * @param service  The service.
 */
void stopService(SC_HANDLE service) {
    SERVICE_STATUS status{};
    ControlService(service, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 100 && QueryServiceStatus(service, &status) && status.dwCurrentState != SERVICE_STOPPED; ++i) {
        Sleep(100);
    }
}

constexpr char kDeleteRule[] = "delete rule name=\"SolidVNC Server\"";

}  // namespace

int runService() {
    const SERVICE_TABLE_ENTRYA table[] = {{g_name, serviceMain}, {nullptr, nullptr}};
    if (StartServiceCtrlDispatcherA(table)) return 0;
    if (GetLastError() == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
        throw std::runtime_error("Only Windows can start the service. Use --install.");
    }
    throw windowsError("StartServiceCtrlDispatcher");
}

int runHelper(const std::string& connection, bool system) { return runWindowsHelper(connection, system); }

void installService() {
    const ServiceHandle manager = openManager();
    const std::string directory = serviceDirectory();
    const ServerSettings settings = loadSettings(directory);
    const tls::Credentials credentials = loadCredentials(directory, computerName());

    const std::string program = programPath();
    const std::string command = "\"" + program + "\" --service";
    ServiceHandle service(OpenServiceA(manager.get(), g_name, SERVICE_ALL_ACCESS));
    if (service) {
        stopService(service.get());
        if (!ChangeServiceConfigA(service.get(), SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE,
                                  command.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
            throw windowsError("ChangeServiceConfig");
        }
    } else {
        service.reset(CreateServiceA(manager.get(), g_name, "SolidVNC Server", SERVICE_ALL_ACCESS,
                                     SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                     command.c_str(), nullptr, nullptr, "Tcpip\0", nullptr, nullptr));
        if (!service) throw windowsError("CreateService");
    }
    char text[] = "Shares the screen of this computer with the users that you select.";
    SERVICE_DESCRIPTIONA description{text};
    ChangeServiceConfig2A(service.get(), SERVICE_CONFIG_DESCRIPTION, &description);
    SC_ACTION restart{SC_ACTION_RESTART, 5000};
    SERVICE_FAILURE_ACTIONSA failure{86400, nullptr, nullptr, 1, &restart};
    ChangeServiceConfig2A(service.get(), SERVICE_CONFIG_FAILURE_ACTIONS, &failure);

    permitSecureAttention();
    addLogonProvider();
    changeFirewall(kDeleteRule);
    changeFirewall("add rule name=\"SolidVNC Server\" dir=in action=allow program=\"" + program + "\"");
    if (!StartServiceA(service.get(), 0, nullptr)) throw windowsError("StartService");
    showIdentity(credentials, settings.port);
}

void removeService() {
    const ServiceHandle manager = openManager();
    const ServiceHandle service(OpenServiceA(manager.get(), g_name, SERVICE_ALL_ACCESS));
    if (!service) throw std::runtime_error("The service is not installed.");
    stopService(service.get());
    if (!DeleteService(service.get())) throw windowsError("DeleteService");
    removeLogonProvider();
    changeFirewall(kDeleteRule);
}

}  // namespace solidvnc::server
