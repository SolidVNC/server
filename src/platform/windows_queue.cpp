// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The print system of Windows 10 and later. It has a driver for all IPP printers.
#include "windows.h"

#include <winspool.h>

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
            PRINTER_DEFAULTSA access{nullptr, nullptr, PRINTER_ALL_ACCESS};
            HANDLE printer = nullptr;
            if (!OpenPrinterA(printers[i].pPrinterName, &printer, &access)) continue;
            SetPrinterA(printer, 0, nullptr, PRINTER_CONTROL_PURGE);
            DeletePrinter(printer);
            ClosePrinter(printer);
            // Each IPP printer has its own port.
            DeletePortA(nullptr, nullptr, printers[i].pPortName);
        }
    }
};

}  // namespace

std::unique_ptr<PrinterQueue> systemPrinterQueue() { return isWindows(10) ? std::make_unique<WindowsQueue>() : nullptr; }

}  // namespace solidvnc::server
