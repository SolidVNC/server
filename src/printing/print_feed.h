// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "ipp_printer.h"
#include "solidvnc/server/printer_queue.h"

namespace solidvnc::server {

/**
 * Shows the printer of a user in the print system of this computer.
 *
 * The class has its own thread, because the print system can need some seconds.
 * The entry is there only while the user is connected.
 */
class PrintFeed {
public:
    /**
     * Gives a document to its user, in a thread of the printer.
     * It returns false if the user is not connected now.
     */
    using Sender = std::function<bool(const ReceivedDocument& document)>;
    using Problem = std::function<void(const std::string& text)>;

    /**
     * Prepare the feed.
     * @param queue    The print system, or null if there is none.
     * @param sender   Gets the documents. finish() must follow for each one.
     * @param problem  Gets the cause if the printer does not operate.
     */
    PrintFeed(std::unique_ptr<PrinterQueue> queue, Sender sender, Problem problem);
    ~PrintFeed();
    PrintFeed(const PrintFeed&) = delete;
    PrintFeed& operator=(const PrintFeed&) = delete;

    /** Tell if this computer has a print system. */
    bool available() const { return queue_ != nullptr; }

    /**
     * Use the printer of a user. The function does not wait.
     * @param printer  The printer. Without a name, there is none.
     * @param owner    The number of the user.
     */
    void select(const Printer& printer, int owner);

    /**
     * Tell the result of a document, and delete it.
     * @param path  The path of the document.
     * @param done  True if the document is at the user.
     */
    void finish(const std::string& path, bool done);

    /** Remove the printer from the print system, and wait for the end of the work. */
    void stop();

private:
    /** A printer and its user. */
    struct Choice {
        Printer printer;
        int owner = 0;
        bool operator==(const Choice&) const = default;
    };

    /** Change the print system until stop(). */
    void run();

    /**
     * Change the print system.
     * @param choice  The new printer.
     */
    void apply(const Choice& choice);

    /**
     * Keep a document, and give it to its user.
     * @param document  The document.
     */
    void receive(const ReceivedDocument& document);

    const std::unique_ptr<PrinterQueue> queue_;
    const Sender sender_;
    const Problem problem_;
    std::mutex mutex_;  ///< Protects the values below.
    std::condition_variable changed_;
    Choice wanted_;
    bool stopped_ = false;
    std::map<std::string, int> documents_;  ///< The jobs of the documents on the disk.
    std::string directory_;                 ///< The documents. Only the owner can read it.
    std::unique_ptr<IppPrinter> printer_;   ///< Null before the first use.
    std::thread thread_;
};

}  // namespace solidvnc::server
