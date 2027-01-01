// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/files.h"
#include "solidvnc/files/local_files.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

std::unique_ptr<PrinterQueue> Platform::printerQueue() { return systemPrinterQueue(); }

std::unique_ptr<FileDesk> Platform::fileDesk() { return std::make_unique<LocalFiles>(downloadsDirectory()); }

}  // namespace solidvnc::server
