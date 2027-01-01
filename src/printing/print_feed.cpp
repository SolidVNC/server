// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "print_feed.h"

#include <filesystem>
#include <utility>

#include "solidvnc/base/files.h"

namespace solidvnc::server {

PrintFeed::PrintFeed(std::unique_ptr<PrinterQueue> queue, Sender sender, Problem problem)
    : queue_(std::move(queue)), sender_(std::move(sender)), problem_(std::move(problem)) {
    if (queue_) thread_ = std::thread([this] { run(); });
}

PrintFeed::~PrintFeed() { stop(); }

void PrintFeed::select(const Printer& printer, int owner) {
    {
        const std::scoped_lock lock(mutex_);
        wanted_ = {printer, owner};
    }
    changed_.notify_all();
}

void PrintFeed::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    if (queue_) queue_->cancel();
    changed_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void PrintFeed::run() {
    // An entry can remain after a crash. Its jobs are not for the next user.
    queue_->remove();
    Choice current;
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [&] { return stopped_ || wanted_ != current; });
        const bool last = stopped_;
        const Choice next = last ? Choice{} : wanted_;
        lock.unlock();
        if (next != current) {
            try {
                apply(next);
            } catch (const std::exception& error) {
                if (!queue_->cancelled()) problem_(std::string("The printer of the user does not operate. ") + error.what());
            }
            current = next;
        }
        lock.lock();
        if (last) break;
    }
    // After this, finish() does not use the printer.
    for (const auto& [path, job] : std::exchange(documents_, {})) removeFile(path);
    lock.unlock();
    printer_.reset();
    if (!directory_.empty()) {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
}

void PrintFeed::apply(const Choice& choice) {
    if (printer_) {
        // This also removes the jobs that wait for the user before.
        printer_->setPrinter({}, 0);
        queue_->remove();
    }
    if (choice.printer.name.empty()) return;
    if (!printer_) {
        directory_ = joinPath(std::filesystem::temp_directory_path().string(), "solidvnc-" + randomName());
        printer_ = std::make_unique<IppPrinter>(directory_, [this](const ReceivedDocument& document) { receive(document); });
    }
    printer_->setPrinter(choice.printer, choice.owner);
    queue_->add(choice.printer.name + kPrinterSuffix, printer_->address());
}

void PrintFeed::receive(const ReceivedDocument& document) {
    {
        const std::scoped_lock lock(mutex_);
        if (stopped_) return removeFile(document.path);
        documents_[document.path] = document.job;
    }
    if (!sender_(document)) finish(document.path, false);
}

void PrintFeed::finish(const std::string& path, bool done) {
    const std::scoped_lock lock(mutex_);
    const auto found = documents_.find(path);
    if (found == documents_.end()) return;
    removeFile(path);
    printer_->finish(found->second, done);
    documents_.erase(found);
}

}  // namespace solidvnc::server
