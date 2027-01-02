// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The print system of Windows 10 and later. It has a driver for all IPP printers.
#include "windows.h"

#include <winspool.h>

#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

#include "solidvnc/server/printer_queue.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

/**
 * Write a UTF-8 text as an expression of PowerShell. The expression has only numbers, thus a text from a client
 * cannot become a command.
 * @param text  The text.
 */
std::string expressionOf(const std::string& text) {
    std::string numbers;
    for (const char letter : text) numbers += (numbers.empty() ? "" : ",") + std::to_string(static_cast<unsigned char>(letter));
    return "([Text.Encoding]::UTF8.GetString([byte[]](" + numbers + ")))";
}

/**
 * Tell if the server made a printer. Windows replaces the comment of an IPP printer, thus only the name shows it.
 * @param name  The name of the printer in the code page of the system, or null.
 */
bool isOurs(const char* name) { return name && std::string_view(name).ends_with(kPrinterSuffix); }

/** A connection to a printer or to a port. */
class PrinterHandle {
public:
    /**
     * Open the object. Then examine if it is good.
     * @param name    The name of the object in the code page of the system.
     * @param access  The necessary rights.
     */
    PrinterHandle(std::string name, ACCESS_MASK access) {
        PRINTER_DEFAULTSA defaults{nullptr, nullptr, access};
        if (!OpenPrinterA(name.data(), &handle_, &defaults)) handle_ = nullptr;
    }
    ~PrinterHandle() {
        if (handle_) ClosePrinter(handle_);
    }
    PrinterHandle(const PrinterHandle&) = delete;
    PrinterHandle& operator=(const PrinterHandle&) = delete;

    /** Get the handle, or null. */
    HANDLE get() const { return handle_; }

private:
    HANDLE handle_ = nullptr;
};

/**
 * Tell if Windows has a printer port.
 * @param name  The name of the port in the code page of the system.
 */
bool hasPort(const std::string& name) {
    DWORD size = 0;
    DWORD count = 0;
    EnumPortsA(nullptr, 1, nullptr, 0, &size, &count);
    std::vector<BYTE> data(size);
    // Without the list, the port can be there.
    if (!EnumPortsA(nullptr, 1, data.data(), size, &size, &count)) return true;
    const std::span ports(reinterpret_cast<const PORT_INFO_1A*>(data.data()), count);
    return std::ranges::any_of(ports, [&](const PORT_INFO_1A& port) { return name == port.pName; });
}

/**
 * Remove the port of a printer that was removed. Windows makes one for each IPP printer, and does not remove it.
 * If a different printer uses the port, it stays.
 * @param name  The name of the port in the code page of the system.
 */
void removePort(const std::string& name) {
    using XcvData = BOOL WINAPI(HANDLE, LPCWSTR, BYTE*, DWORD, BYTE*, DWORD, DWORD*, DWORD*);
    static auto* const command = findFunction<XcvData>("winspool.drv", "XcvDataW");
    if (!command) return;
    // Windows removes the printer only after its last document, which can need some seconds.
    for (int i = 0; i < 100 && hasPort(name); ++i) {
        if (i > 0) Sleep(50);
        const PrinterHandle port(",XcvPort " + name, SERVER_ACCESS_ADMINISTER);
        DWORD needed = 0;
        DWORD status = ERROR_SUCCESS;
        // The loop looks for the port itself, and does not use the result of the command.
        if (port.get()) command(port.get(), L"CleanupPort", nullptr, 0, nullptr, 0, &needed, &status);
    }
}

/** The print system of Windows. */
class WindowsQueue final : public PrinterQueue {
public:
    void add(const std::string& description, const std::string& address) override {
        // Windows accepts only the type "http" in this address. Windows 10 gets the name from the printer.
        const std::string url = "http" + address.substr(address.find(':'));
        const std::string command = "$ProgressPreference = 'SilentlyContinue'; Add-Printer -Name " + expressionOf(description) +
                                    " -IppURL '" + url + "' -ErrorAction Stop";
        const ProgramResult result = runSystemProgram("WindowsPowerShell\\v1.0\\powershell.exe",
                                                      "-NoProfile -NonInteractive -Command \"" + command + "\"", 60s, &cancelled());
        if (result.code == 0U) return;
        const std::string cause = result.code ? result.output.substr(0, result.output.find("\r\n")) : "The command did not end.";
        throw NotAvailable("Windows did not accept the printer. " + cause);
    }

    void remove() override {
        // This must be fast, because the service does it at its end. Thus do not start PowerShell.
        DWORD size = 0;
        DWORD count = 0;
        EnumPrintersA(PRINTER_ENUM_LOCAL, nullptr, 2, nullptr, 0, &size, &count);
        std::vector<BYTE> data(size);
        if (!EnumPrintersA(PRINTER_ENUM_LOCAL, nullptr, 2, data.data(), size, &size, &count)) return;
        const auto* printers = reinterpret_cast<const PRINTER_INFO_2A*>(data.data());
        for (DWORD i = 0; i < count; ++i) {
            if (!isOurs(printers[i].pPrinterName)) continue;
            {
                const PrinterHandle printer(printers[i].pPrinterName, PRINTER_ALL_ACCESS);
                if (!printer.get()) continue;
                SetPrinterA(printer.get(), 0, nullptr, PRINTER_CONTROL_PURGE);
                DeletePrinter(printer.get());
            }
            if (printers[i].pPortName) removePort(printers[i].pPortName);
        }
    }
};

}  // namespace

std::unique_ptr<PrinterQueue> systemPrinterQueue() { return isWindows(10) ? std::make_unique<WindowsQueue>() : nullptr; }

}  // namespace solidvnc::server
