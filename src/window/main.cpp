// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The window of the server. It shows the state, and changes the settings.
#include <afxwin.h>
#include <afxcmn.h>

#include <csignal>

#include "window/server_window.h"

namespace solidvnc::server {

/** The program. */
class ServerWindowApp : public CWinApp {
protected:
    BOOL InitInstance() override {
        CWinApp::InitInstance();
        INITCOMMONCONTROLSEX controls{sizeof controls, ICC_WIN95_CLASSES};
        InitCommonControlsEx(&controls);
#ifndef _WIN32
        // A server that ended must not stop the window.
        std::signal(SIGPIPE, SIG_IGN);
#endif
        ServerWindow().DoModal();
        return FALSE;  // The work is complete, thus do not start the message loop.
    }
};

}  // namespace solidvnc::server

solidvnc::server::ServerWindowApp theApp;
