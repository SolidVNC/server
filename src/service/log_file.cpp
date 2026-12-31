// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "log_file.h"

#include <cstdio>
#include <memory>

#ifdef _WIN32
#include "platform/windows.h"
#include "solidvnc/base/unicode.h"
#endif

namespace solidvnc::server {
namespace {

constexpr long kMaxSize = 1024 * 1024;

/** Closes a file. */
struct FileCloser {
    void operator()(std::FILE* file) const { std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

/**
 * Change a path to the text type of the system.
 * @param path  The UTF-8 path.
 */
std::string native(const std::string& path) {
#ifdef _WIN32
    return wideToSystem(utf8ToWide(path));
#else
    return path;
#endif
}

/**
 * Open a file to add text at its end.
 * @param path  The UTF-8 path.
 */
File openToAppend(const std::string& path) { return File(std::fopen(native(path).c_str(), "ab")); }

/**
 * Give a file a new name, and replace the file that has this name.
 * @param from  The UTF-8 path.
 * @param to    The new UTF-8 path.
 */
void replaceFile(const std::string& from, const std::string& to) {
    // Windows does not replace a file.
    std::remove(native(to).c_str());
    std::rename(native(from).c_str(), native(to).c_str());
}

}  // namespace

void LogFile::add(std::string_view line) {
    File file = openToAppend(path_);
    if (!file) return;
    std::fseek(file.get(), 0, SEEK_END);
    if (std::ftell(file.get()) > kMaxSize) {
        file.reset();
        replaceFile(path_, path_ + ".old");
        file = openToAppend(path_);
        if (!file) return;
    }
    std::fwrite(line.data(), 1, line.size(), file.get());
    std::fputc('\n', file.get());
}

}  // namespace solidvnc::server
