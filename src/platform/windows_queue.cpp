// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/server/printer_queue.h"

namespace solidvnc::server {

// The server cannot print on Windows yet.
std::unique_ptr<PrinterQueue> systemPrinterQueue() { return nullptr; }

}  // namespace solidvnc::server
