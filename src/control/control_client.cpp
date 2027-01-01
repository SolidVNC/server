// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "control/control_client.h"

#include <stdexcept>

namespace solidvnc::server {

std::unique_ptr<ControlClient> ControlClient::connect(ServerMode mode) {
    auto stream = connectLocal(controlAddress(mode), mode);
    return stream ? std::make_unique<ControlClient>(std::move(stream)) : nullptr;
}

ControlMessage ControlClient::ask(const ControlMessage& request) {
    send(request);
    auto answer = receive();
    if (!answer) throw std::runtime_error("The server ended the connection.");
    if (answer->type == "refused") throw std::runtime_error(answer->value("cause"));
    return std::move(*answer);
}

}  // namespace solidvnc::server
