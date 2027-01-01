// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <atomic>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "gui/style.h"
#include "window/chat_window.h"
#include "window/server_link.h"
#include "window/server_program.h"
#include "window/state_view.h"
#include "window/tray_icon.h"

namespace solidvnc::server {

/**
 * The window of the server. It shows how to connect, who is connected, and
 * how safe the connections are.
 *
 * The server is a different program. Thus it continues when the window closes.
 */
class ServerWindow : public gui::StyledDialog {
public:
    ServerWindow();
    ~ServerWindow() override;

protected:
    BOOL OnInitDialog() override;
    void OnOK() override {}  // The Return key must not close the window.
    void OnCancel() override;
    afx_msg void OnDestroy();
    afx_msg void OnMenu();
    afx_msg void OnOpen();
    afx_msg void OnOther();
    afx_msg void OnStartService();
    afx_msg void OnStartUser();
    afx_msg void OnDisconnect();
    afx_msg void OnChat() { chat_.open(); }
    afx_msg void OnSendFiles();
    afx_msg void OnRecord();
    afx_msg void OnCode();
    afx_msg void OnGateway();
    afx_msg void OnDropFiles(HDROP drop);
    afx_msg void OnSettings();
    afx_msg void OnAbout();
    afx_msg void OnExit();
    afx_msg LRESULT OnLink(WPARAM, LPARAM);
    afx_msg LRESULT OnCommandEnded(WPARAM, LPARAM);
    afx_msg LRESULT OnTray(WPARAM, LPARAM event);
    LRESULT WindowProc(UINT message, WPARAM wParam, LPARAM lParam) override;
    DECLARE_MESSAGE_MAP()

private:
    /** The commands that an administrator must permit. */
    enum class Task { None, Install, Change, Disconnect, Record, Code };

    /** Show the last state of the server. */
    void showState();

    /**
     * Show the addresses.
     * @param working  True if the server accepts connections.
     */
    void showConnectivity(bool working);

    /** Show the connected users. */
    void showGuests();

    /**
     * Send files and folders to all users who can get them.
     * @param paths  The full paths.
     */
    void sendFiles(const std::vector<std::string>& paths);

    /** Show the certificate and the encryption. */
    void showSecurity();

    /**
     * Show or hide some controls.
     * @param controls  The numbers of the controls.
     * @param visible   True to show them.
     */
    void setVisible(std::initializer_list<int> controls, bool visible);

    /**
     * Change the text and the size of a link.
     * @param control  The number of the control.
     * @param text     The text.
     */
    void setLink(int control, const TCHAR* text);

    /**
     * Change an icon. A warning is red.
     * @param index    The position in icons_.
     * @param control  The number of the control.
     * @param icon     The icon.
     */
    void changeIcon(std::size_t index, int control, gui::Icon icon);

    /**
     * Start the server program as an administrator. A thread waits for its end.
     * @param task       The purpose.
     * @param arguments  The arguments.
     */
    void runCommand(Task task, std::vector<std::string> arguments);

    /**
     * Change the server. In service mode, an administrator must permit it.
     * @param task       The purpose.
     * @param request    The request for a server in user mode.
     * @param arguments  The arguments for the server program in service mode.
     */
    void changeServer(Task task, const ControlMessage& request, std::vector<std::string> arguments);

    /**
     * Show the menu.
     * @param position  The position on the screen.
     */
    void showMenu(CPoint position);

    /**
     * Get an address as a person types it in the client.
     * @param address  The address or the name.
     * @param port     The port.
     */
    static std::string withPort(const std::string& address, const std::string& port);

    std::optional<ServerMode> mode_;  ///< Empty if no server operates.
    ControlMessage state_;
    ControlMessage transfers_;  ///< The file transfers that did not end.
    bool asked_ = false;     ///< The window asked how to start the server.
    bool expanded_ = false;  ///< The window shows the other addresses.
    bool newGateway_ = false;  ///< The person changed the gateway, and did not see its signature.
    bool hidden_ = false;    ///< The window is only an icon in the notification area.
    bool tray_ = false;      ///< There is an icon in the notification area.

    Task task_ = Task::None;
    std::atomic<CommandResult> result_{CommandResult::Done};
    std::thread command_;

    ChatWindow chat_;
    StateView stateView_;
    gui::IconButton menuButton_;
    gui::Divider divider_;
    std::array<gui::IconView, 5> icons_;
    std::array<gui::LinkButton, 5> links_;
    std::array<CRect, 5> linkAreas_;  ///< The full space for each link.
    std::unique_ptr<TrayIcon> icon_;
    std::unique_ptr<ServerLink> link_;
    UINT taskbarCreated_ = 0;
};

}  // namespace solidvnc::server
