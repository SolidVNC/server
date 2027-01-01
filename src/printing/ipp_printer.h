// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The virtual printer. It is an IPP printer that only programs of this
// computer can reach. CUPS and Windows can use such a printer without a driver.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "ipp_message.h"
#include "local_http.h"
#include "solidvnc/base/printing.h"
#include "solidvnc/base/tcp_listener.h"

namespace solidvnc::server {

/** A document that is on the disk. */
struct ReceivedDocument {
    int job = 0;
    int owner = 0;  ///< The user whose printer was active at the start of the job.
    std::string path;
    PrintJob settings;
};

/** Make a file name that no person can guess. */
std::string randomName();

/** Make the text of a random UUID of version 4 (RFC 9562). */
std::string randomId();

/** Receives print jobs. All threads can use an object of this class. */
class IppPrinter {
public:
    /** Gets a document, in the thread of its connection. finish() must follow for each one. */
    using Receiver = std::function<void(const ReceivedDocument& document)>;

    /**
     * Start the printer. It refuses jobs until setPrinter().
     * @param directory  The directory for the documents. Only the owner must be able to read it.
     * @param receiver   Gets the documents.
     * @throws NetworkError  The computer has no free port.
     */
    IppPrinter(std::string directory, Receiver receiver);
    ~IppPrinter();
    IppPrinter(const IppPrinter&) = delete;
    IppPrinter& operator=(const IppPrinter&) = delete;

    /** Get the address for the print system. Each printer has its own address. Call this in the thread of setPrinter(). */
    std::string address() const;

    /**
     * Use the properties of a printer at a client.
     * @param printer  The printer. Without a name, this printer refuses jobs.
     * @param owner    The number of the user with the printer. Jobs that started before keep their owner.
     */
    void setPrinter(const Printer& printer, int owner);

    /**
     * Tell the result of a job to the program that prints.
     * @param job   The number.
     * @param done  True if the document is at the client.
     */
    void finish(int job, bool done);

private:
    /** The states of a job, with the numbers of the protocol. */
    enum class JobState { Pending = 3, Processing = 5, Canceled = 7, Aborted = 8, Completed = 9 };

    /** What the print system can ask about a job. */
    struct Job {
        int owner = 0;
        std::string user;
        PrintJob settings;
        JobState state = JobState::Pending;
        std::chrono::steady_clock::time_point created, ended;
        bool document = false;  ///< The document came, or comes now.
    };

    /** A connection and its thread. */
    struct Connection {
        std::unique_ptr<TcpStream> stream;
        std::atomic<bool> ended{false};
        std::thread thread;
    };

    /** Accept connections until the end of this object. */
    void accept();

    /**
     * Answer the requests of a connection.
     * @param stream  The connection.
     */
    void serve(TcpStream& stream);

    /**
     * Do an operation.
     * @param request  The message.
     * @param body     The document comes from here.
     */
    IppMessage perform(const IppMessage& request, InputStream& body);

    // The operations. They change the answer.
    void createJob(const IppMessage& request, IppMessage& answer, InputStream* document);
    void sendDocument(const IppMessage& request, IppMessage& answer, InputStream& document);
    void cancelJob(const IppMessage& request);
    void describeJobs(const IppMessage& request, IppMessage& answer);
    void describePrinter(const IppMessage& request, IppMessage& answer);

    /**
     * Write a document to the disk, and give it to the receiver.
     * @param number   The number of the job.
     * @param request  The request with the format.
     * @param in       The document.
     */
    void receive(int number, const IppMessage& request, InputStream& in);

    /**
     * Find the job of a request. The caller has the lock.
     * @param request  The request.
     */
    std::map<int, Job>::iterator findJob(const IppMessage& request);

    /**
     * Add the attributes of a job. The caller has the lock.
     * @param number  The number of the job.
     * @param job     The job.
     * @param answer  Gets a new group.
     */
    void describe(int number, const Job& job, IppMessage& answer) const;

    /**
     * Change the state of a job. The caller has the lock.
     * @param job    The job.
     * @param state  The new state.
     */
    static void setState(Job& job, JobState state);

    /** Get the seconds since the start of the printer. */
    std::int32_t uptime(std::chrono::steady_clock::time_point time) const;

    const std::string directory_;
    const Receiver receiver_;
    const std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
    TcpListener listener_;
    std::mutex mutex_;  ///< Protects the values below.
    Printer printer_;
    std::string id_ = randomId();  ///< A UUID of version 4. Windows refuses a printer that it knows.
    int owner_ = 0;
    std::map<int, Job> jobs_;
    int lastJob_ = 0;
    std::list<Connection> connections_;  ///< Only accept() uses it.
    std::thread thread_;
};

}  // namespace solidvnc::server
