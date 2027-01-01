// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The print system of Linux and macOS.
#include <unistd.h>

#include <algorithm>
#include <utility>

#include "run_program.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/server/printer_queue.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr const char* kProgram = "/usr/sbin/lpadmin";

/** An entry of CUPS. */
class CupsQueue final : public PrinterQueue {
public:
    /**
     * Prepare the entry.
     * @param name  The name in the print system.
     * @param user  The only user who can print, or an empty text for all users.
     */
    explicit CupsQueue(std::string name, const std::string& user = {})
        : name_(std::move(name)), users_("allow:" + (user.empty() ? "all" : user)) {}

    void add(const std::string& description, const std::string& address) override {
        std::string text = description;
        std::ranges::replace_if(text, [](char c) { return static_cast<unsigned char>(c) < ' '; }, ' ');
        // "everywhere" makes the settings from the answers of the printer. This needs some seconds.
        const auto code = runProgram({kProgram, "-p", name_, "-E", "-v", address, "-m", "everywhere", "-D", text, "-u", users_, "-o",
                                      "printer-is-shared=false", "-o", "printer-error-policy=abort-job"}, 40s, true, &cancelled());
        if (code != 0) throw NotAvailable("CUPS did not accept the printer. The server needs the rights of an administrator of printers.");
    }

    void remove() override { runProgram({kProgram, "-x", name_}, 10s, true); }

private:
    const std::string name_;
    const std::string users_;  ///< The value for lpadmin.
};

/**
 * Make an entry, if the computer has CUPS.
 * @param arguments  The parameters of CupsQueue.
 */
template <class... Arguments>
std::unique_ptr<PrinterQueue> makeQueue(Arguments&&... arguments) {
    return access(kProgram, X_OK) == 0 ? std::make_unique<CupsQueue>(std::forward<Arguments>(arguments)...) : nullptr;
}

}  // namespace

std::unique_ptr<PrinterQueue> systemPrinterQueue() {
    // Each user mode has its own name, thus it does not remove the printer of the service.
    return makeQueue(geteuid() == 0 ? "SolidVNC" : "SolidVNC-" + std::to_string(geteuid()));
}

std::unique_ptr<PrinterQueue> desktopPrinterQueue(const std::string& user, unsigned id) {
    return makeQueue("SolidVNC-desktop-" + std::to_string(id), user);
}

}  // namespace solidvnc::server
