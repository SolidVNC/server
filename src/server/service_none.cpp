// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service.h"

#include "solidvnc/server/platform.h"

namespace solidvnc::server {
namespace {

/** Tell the user that service mode is not ready on this system. */
[[noreturn]] void refuse() { throw NotAvailable("This version has service mode only on Windows."); }

}  // namespace

int runService() { refuse(); }
int runHelper(const std::string&, bool) { refuse(); }
void installService() { refuse(); }
void removeService() { refuse(); }

}  // namespace solidvnc::server
