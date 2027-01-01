// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <mutex>
#include <set>
#include <string>

#include "solidvnc/files/file_desk.h"

namespace solidvnc::server {

/**
 * Reads the print jobs of this program, and gives all other files to a
 * different desk. In service mode, that desk has only the rights of the person
 * at the computer, who must not read the print jobs of other users.
 */
class PrintDesk final : public FileDesk, private FileDeskListener {
public:
    /** @param files  The desk for the files that are not print jobs. */
    explicit PrintDesk(std::unique_ptr<FileDesk> files);
    ~PrintDesk() override;

    /**
     * Permit to open a print job. All threads can call this function.
     * @param path  The path of the print job. No person can guess it.
     */
    void expect(const std::string& path);

    /**
     * End the permission of expect().
     * @param path  The path.
     */
    void forget(const std::string& path);

    void start(FileDeskListener& listener) override;
    void receive(DeskNumber number, const FileInfo& info, const std::string& source) override;
    void write(DeskNumber number, FileBlock data) override;
    void finish(DeskNumber number) override;
    void open(DeskNumber number, const std::string& path) override;
    void read(DeskNumber number, std::uint64_t position, std::size_t count) override;
    void close(DeskNumber number, bool keepPart) override;

private:
    /** Passes the results of the print jobs on. */
    class PrintResults final : public FileDeskListener {
    public:
        /** @param desk  The desk. */
        explicit PrintResults(PrintDesk& desk) : desk_(desk) {}
        void onDeskChanged(const std::string&) override {}
        void onWritten(DeskNumber, std::uint64_t) override {}
        void onSaved(DeskNumber, const std::string&) override {}
        void onOpened(DeskNumber number, const FileInfo& info) override { desk_.listener_->onOpened(number, info); }
        void onRead(DeskNumber number, FileBlock data) override { desk_.listener_->onRead(number, std::move(data)); }
        void onFailed(DeskNumber number, FileStop reason) override;

    private:
        PrintDesk& desk_;
    };

    void onDeskChanged(const std::string& owner) override;
    void onWritten(DeskNumber number, std::uint64_t position) override { listener_->onWritten(number, position); }
    void onSaved(DeskNumber number, const std::string& path) override { listener_->onSaved(number, path); }
    void onOpened(DeskNumber number, const FileInfo& info) override { listener_->onOpened(number, info); }
    void onRead(DeskNumber number, FileBlock data) override { listener_->onRead(number, std::move(data)); }
    void onFailed(DeskNumber number, FileStop reason) override { listener_->onFailed(number, reason); }

    /**
     * Get the desk for an open file.
     * @param number  The file.
     */
    FileDesk& deskOf(DeskNumber number);

    FileDeskListener* listener_ = nullptr;
    std::mutex mutex_;  ///< Protects the two sets.
    std::set<std::string> expected_;
    std::set<DeskNumber> open_;  ///< The open print jobs.
    PrintResults results_{*this};
    std::unique_ptr<FileDesk> files_;
    std::unique_ptr<FileDesk> prints_;
};

}  // namespace solidvnc::server
