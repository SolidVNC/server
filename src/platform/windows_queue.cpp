// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The print system of Windows 10 and later. It has a driver for all IPP printers.
#include "solidvnc/server/printer_queue.h"
#include "windows.h"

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

/** An entry of the print system. The comment shows the account of the server that made it. */
class WindowsQueue final : public PrinterQueue {
public:
    void add(const std::string& description, const std::string& address) override {
        // Windows accepts only the type "http" in this address.
        const std::string url = "http" + address.substr(address.find(':'));
        run("Add-Printer -Name " + expressionOf(description) + " -IppURL '" + url + "' -Comment " + kComment +
                " -ErrorAction Stop",
            60s);
    }

    void remove() override {
        try {
            run("Get-Printer | Where-Object Comment -eq " + std::string(kComment) + " | Remove-Printer", 30s);
        } catch (const std::exception&) {
            // The next add() tells the problem.
        }
    }

private:
    static constexpr const char* kComment = "('SolidVNC printer of ' + $env:USERNAME)";

    /**
     * Do a command of PowerShell.
     * @param command  The command, without double quotation marks.
     * @param timeout  The maximum time.
     * @throws NotAvailable  The command did not work.
     */
    static void run(const std::string& command, std::chrono::milliseconds timeout) {
        const ProgramResult result = runSystemProgram("WindowsPowerShell\\v1.0\\powershell.exe",
                                                      "-NoProfile -NonInteractive -Command \"$ProgressPreference = 'SilentlyContinue'; " + command + "\"", timeout);
        if (result.code == 0U) return;
        std::string cause = result.output.substr(0, result.output.find("\r\n"));
        if (!result.code) cause = "The command did not end.";
        throw NotAvailable("Windows did not accept the printer. " + cause);
    }
};

}  // namespace

std::unique_ptr<PrinterQueue> systemPrinterQueue() { return isWindows(10) ? std::make_unique<WindowsQueue>() : nullptr; }

}  // namespace solidvnc::server
