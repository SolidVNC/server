// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <string_view>

namespace solidvnc::server {

/**
 * A text file for the lines of the activity log.
 *
 * If the file is larger than 1 MiB, it gets the name ending ".old", and
 * replaces the old one. Thus the log cannot fill the disk.
 */
class LogFile {
public:
    /** @param path  The UTF-8 path. */
    explicit LogFile(std::string path) : path_(std::move(path)) {}

    /**
     * Add a line. A failure has no effect, because the server is more important than its log.
     * @param line  The line, without its end.
     */
    void add(std::string_view line);

private:
    std::string path_;
};

}  // namespace solidvnc::server
