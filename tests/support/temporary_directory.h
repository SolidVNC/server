// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace solidvnc::server {

/** An empty directory that exists as long as the object. */
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic<int> count{0};
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("solidvnc-test-" + std::to_string(time) + "-" + std::to_string(++count));
        std::filesystem::create_directories(path_);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    /** Get the full path. */
    std::string path() const { return path_.string(); }

    /**
     * Make a file.
     * @param name  The name.
     * @param text  The data.
     * @return The full path.
     */
    std::string write(const std::string& name, std::string_view text) const {
        std::ofstream(path_ / name, std::ios::binary) << text;
        return (path_ / name).string();
    }

    /**
     * Read a file.
     * @param name  The name. Folders have "/" after them.
     * @return The data. It is empty if there is no such file.
     */
    std::string read(const std::string& name) const {
        std::ifstream file(path_ / std::filesystem::path(name), std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }

private:
    std::filesystem::path path_;
};

}  // namespace solidvnc::server
