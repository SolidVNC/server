// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The own desktops of the users of a Linux computer. Each one has an X server
// without a monitor. The program "--desktop" operates it.
#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "desktop_source.h"

namespace solidvnc::server {

class LinuxDesktop;

/** Keeps the desktops until their users log off, or until the service stops. All threads can use it. */
class LinuxDesktops : public DesktopSource {
public:
    LinuxDesktops();
    ~LinuxDesktops() override;

    std::unique_ptr<Platform> open(const Account& account, const ServerSettings& settings,
                                   std::function<void(const std::string&)> problem) override;
    void closeAll() override;

private:
    std::mutex mutex_;
    std::map<uid_t, std::shared_ptr<LinuxDesktop>> desktops_;
};

/** The variables that tell the program "--desktop" its work. */
namespace desktop_variable {
inline constexpr char kUser[] = "SOLIDVNC_DESKTOP_USER";
inline constexpr char kSize[] = "SOLIDVNC_DESKTOP_SIZE";
inline constexpr char kCommand[] = "SOLIDVNC_DESKTOP_COMMAND";
}  // namespace desktop_variable

/** The first letter of the answer of the program "--desktop". */
enum class DesktopAnswer : char {
    Ready = '+',   ///< The variables for the helper follow, one on each line.
    Failed = '-',  ///< The cause follows.
};

}  // namespace solidvnc::server
