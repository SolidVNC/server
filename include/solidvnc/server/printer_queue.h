// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <memory>
#include <string>

namespace solidvnc::server {

/** The end of the name of each virtual printer. */
inline constexpr const char* kPrinterSuffix = " (SolidVNC)";

/** The entry for the virtual printer in the print system. The functions can wait for some seconds. */
class PrinterQueue {
public:
    virtual ~PrinterQueue() = default;

    /**
     * Add the printer, thus all programs of the computer can use it.
     * @param description  The name for persons. It must end with kPrinterSuffix.
     * @param address      The address of the IPP printer.
     * @throws NotAvailable  The print system refused the printer.
     */
    virtual void add(const std::string& description, const std::string& address) = 0;

    /** Remove the printer and its waiting jobs. The function does nothing if there is no printer. */
    virtual void remove() = 0;

    /** Stop add() in a different thread, and refuse the next calls of it. */
    void cancel() { cancelled_ = true; }

    /** Tell if there was a call of cancel(). */
    const std::atomic<bool>& cancelled() const { return cancelled_; }

private:
    std::atomic<bool> cancelled_{false};
};

/**
 * Get the print system of this computer.
 * @return The entry for this program, or null if the server cannot use it.
 */
std::unique_ptr<PrinterQueue> systemPrinterQueue();

/**
 * Get an entry for the own desktop of a user. The other users of the computer cannot see the printer.
 * Only Linux has this function.
 * @param user  The name of the user.
 * @param id    The number of the user.
 * @return The entry, or null if there is no print system.
 */
std::unique_ptr<PrinterQueue> desktopPrinterQueue(const std::string& user, unsigned id);

}  // namespace solidvnc::server
