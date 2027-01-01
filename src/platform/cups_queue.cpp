// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The print system of Linux and macOS.
#include <unistd.h>

#include <algorithm>

#include "run_program.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/server/printer_queue.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr const char* kProgram = "/usr/sbin/lpadmin";

/** An entry of CUPS. Each user mode has its own name, thus it does not remove the printer of the service. */
class CupsQueue final : public PrinterQueue {
public:
    void add(const std::string& description, const std::string& address) override {
        std::string text = description;
        std::ranges::replace_if(text, [](char c) { return static_cast<unsigned char>(c) < ' '; }, ' ');
        // "everywhere" makes the settings from the answers of the printer. This needs some seconds.
        const auto code = runProgram({kProgram, "-p", name_, "-E", "-v", address, "-m", "everywhere", "-D", text, "-o",
                                      "printer-is-shared=false", "-o", "printer-error-policy=abort-job"}, 40s, true, &cancelled());
        if (code != 0) throw NotAvailable("CUPS did not accept the printer. The server needs the rights of an administrator of printers.");
    }

    void remove() override { runProgram({kProgram, "-x", name_}, 10s, true); }

private:
    const std::string name_ = geteuid() == 0 ? "SolidVNC" : "SolidVNC-" + std::to_string(geteuid());
};

}  // namespace

std::unique_ptr<PrinterQueue> systemPrinterQueue() {
    return access(kProgram, X_OK) == 0 ? std::make_unique<CupsQueue>() : nullptr;
}

}  // namespace solidvnc::server
