// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "print_desk.h"

#include <utility>

#include "solidvnc/files/local_files.h"

namespace solidvnc::server {

// The second desk only reads, thus it needs no directory.
PrintDesk::PrintDesk(std::unique_ptr<FileDesk> files) : files_(std::move(files)), prints_(std::make_unique<LocalFiles>(std::string())) {}

PrintDesk::~PrintDesk() = default;

void PrintDesk::expect(const std::string& path) {
    const std::scoped_lock lock(mutex_);
    expected_.insert(path);
}

void PrintDesk::forget(const std::string& path) {
    const std::scoped_lock lock(mutex_);
    expected_.erase(path);
}

void PrintDesk::start(FileDeskListener& listener) {
    listener_ = &listener;
    prints_->start(results_);
    files_->start(*this);
}

FileDesk& PrintDesk::deskOf(DeskNumber number) {
    const std::scoped_lock lock(mutex_);
    return open_.contains(number) ? *prints_ : *files_;
}

void PrintDesk::receive(DeskNumber number, const FileInfo& info, const std::string& source) { files_->receive(number, info, source); }

void PrintDesk::write(DeskNumber number, FileBlock data) { files_->write(number, std::move(data)); }

void PrintDesk::finish(DeskNumber number) { files_->finish(number); }

void PrintDesk::open(DeskNumber number, const std::string& path) {
    {
        const std::scoped_lock lock(mutex_);
        if (expected_.contains(path)) open_.insert(number);
    }
    deskOf(number).open(number, path);
}

void PrintDesk::read(DeskNumber number, std::uint64_t position, std::size_t count) { deskOf(number).read(number, position, count); }

void PrintDesk::close(DeskNumber number, bool keepPart) {
    deskOf(number).close(number, keepPart);
    const std::scoped_lock lock(mutex_);
    open_.erase(number);
}

void PrintDesk::PrintResults::onFailed(DeskNumber number, FileStop reason) {
    {
        const std::scoped_lock lock(desk_.mutex_);
        desk_.open_.erase(number);
    }
    desk_.listener_->onFailed(number, reason);
}

void PrintDesk::onDeskChanged(const std::string& owner) {
    // The user of this desk now sees all numbers as closed.
    std::set<DeskNumber> open;
    {
        const std::scoped_lock lock(mutex_);
        open.swap(open_);
    }
    for (const DeskNumber number : open) prints_->close(number, false);
    listener_->onDeskChanged(owner);
}

}  // namespace solidvnc::server
