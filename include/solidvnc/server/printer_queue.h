// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>

namespace solidvnc::server {

/** The entry for the virtual printer in the print system. The functions can wait for some seconds. */
class PrinterQueue {
public:
    virtual ~PrinterQueue() = default;

    /**
     * Add the printer, thus all programs of the computer can use it.
     * @param description  The name for persons.
     * @param address      The address of the IPP printer.
     * @throws NotAvailable  The print system refused the printer.
     */
    virtual void add(const std::string& description, const std::string& address) = 0;

    /** Remove the printer and its waiting jobs. The function does nothing if there is no printer. */
    virtual void remove() = 0;
};

/**
 * Get the print system of this computer.
 * @return The entry for this program, or null if the server cannot use it.
 */
std::unique_ptr<PrinterQueue> systemPrinterQueue();

}  // namespace solidvnc::server
