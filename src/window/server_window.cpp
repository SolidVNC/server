// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/server_window.h"

#include <algorithm>
#include <array>
#include <sstream>

#include "gui/text.h"
#include "solidvnc/files/local_files.h"
#include "window/resource.h"
#include "window/settings_sheet.h"

namespace solidvnc::server {
namespace {

using gui::Icon;
using gui::toCString;

constexpr UINT kLinkMessage = WM_APP + 1;
constexpr UINT kCommandMessage = WM_APP + 2;
constexpr UINT kTrayMessage = WM_APP + 3;
constexpr int kBandHeight = 28;  ///< In dialog units.
constexpr const char* kUsualPort = "5900";

/** The links, in the sequence of links_. */
constexpr std::array<int, 5> kLinks{IDC_OTHER, IDC_START_SERVICE, IDC_START_USER, IDC_DISCONNECT, IDC_CHAT};

/**
 * Get the state from a message.
 * @param state  The "state" message.
 */
Condition conditionOf(const ControlMessage& state) {
    const std::string condition = state.value("condition");
    return condition == "ready" ? Condition::Ready : condition == "connected" ? Condition::Connected : Condition::Problem;
}

/**
 * Make one text from some lines.
 * @param lines  The lines.
 */
CString joined(const std::vector<std::string>& lines) {
    std::string result;
    for (const std::string& line : lines) result += (result.empty() ? "" : "\r\n") + line;
    return toCString(result);
}

/**
 * Divide a signature into lines, and do not divide a number.
 * @param signature  The numbers, with a colon between them.
 */
std::vector<std::string> signatureLines(const std::string& signature) {
    constexpr std::size_t kLine = 11 * 3;  // 11 numbers with two digits and a colon.
    std::vector<std::string> lines;
    for (std::size_t at = 0; at < signature.size(); at += kLine) lines.push_back(signature.substr(at, kLine));
    return lines;
}

/**
 * Describe the file transfers in one direction.
 * @param verb   The first word.
 * @param value  The number of files, the position and the size, with spaces between them.
 */
std::string transferText(const char* verb, const std::string& value) {
    std::istringstream numbers(value);
    double count = 0, position = 0, size = 0;
    numbers >> count >> position >> size;
    const int percent = size > 0 ? static_cast<int>(100 * position / size) : 0;
    return std::string(verb) + " " + std::to_string(static_cast<int>(count)) + (count == 1 ? " file, " : " files, ") +
           std::to_string(percent) + "%";
}

}  // namespace

BEGIN_MESSAGE_MAP(ServerWindow, gui::StyledDialog)
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_MENU, OnMenu)
    ON_BN_CLICKED(IDC_OTHER, OnOther)
    ON_BN_CLICKED(IDC_START_SERVICE, OnStartService)
    ON_BN_CLICKED(IDC_START_USER, OnStartUser)
    ON_BN_CLICKED(IDC_DISCONNECT, OnDisconnect)
    ON_BN_CLICKED(IDC_CHAT, OnChat)
    ON_COMMAND(ID_SERVER_OPEN, OnOpen)
    ON_COMMAND(ID_SERVER_CHAT, OnChat)
    ON_COMMAND(ID_SERVER_SEND_FILES, OnSendFiles)
    ON_COMMAND(ID_SERVER_RECORD, OnRecord)
    ON_COMMAND(ID_SERVER_CODE, OnCode)
    ON_COMMAND(ID_SERVER_GATEWAY, OnGateway)
    ON_WM_DROPFILES()
    ON_COMMAND(ID_SERVER_SETTINGS, OnSettings)
    ON_COMMAND(ID_SERVER_DISCONNECT, OnDisconnect)
    ON_COMMAND(ID_SERVER_SERVICE, OnStartService)
    ON_COMMAND(ID_SERVER_ABOUT, OnAbout)
    ON_COMMAND(ID_SERVER_EXIT, OnExit)
    ON_MESSAGE(kLinkMessage, OnLink)
    ON_MESSAGE(kCommandMessage, OnCommandEnded)
    ON_MESSAGE(kTrayMessage, OnTray)
END_MESSAGE_MAP()

ServerWindow::ServerWindow()
    : StyledDialog(IDD_SERVER, nullptr), chat_([this](const std::string& text) {
          if (!mode_) throw std::runtime_error("The server does not operate.");
          askServer(*mode_, makeChat(text));
      }) {}

ServerWindow::~ServerWindow() {
    if (command_.joinable()) command_.join();
}

BOOL ServerWindow::OnInitDialog() {
    StyledDialog::OnInitDialog();
    showBand(kBandHeight);
    const HICON icon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
    SetIcon(icon, TRUE);
    SetIcon(icon, FALSE);
    setFont(fonts_.heading, {IDC_CONNECTIVITY, IDC_SECURITY});
    setFont(fonts_.bold, {IDC_ADDRESS, IDC_GUESTS, IDC_IDENTITY, IDC_CATCHPHRASE, IDC_SIGN_IN, IDC_ENCRYPTION});
    removeMargins({IDC_ADDRESS, IDC_OTHER_LIST, IDC_CATCHPHRASE, IDC_SIGNATURE});
    stateView_.SubclassDlgItem(IDC_STATE, this);
    divider_.SubclassDlgItem(IDC_DIVIDER, this);
    menuButton_.SubclassDlgItem(IDC_MENU, this);
    menuButton_.setBackground(gui::palette().band);
    menuButton_.setIcon(Icon::Menu, gui::palette().bandText);
    const std::pair<int, Icon> icons[] = {{IDC_ADDRESS_ICON, Icon::Computer},
                                          {IDC_GUESTS_ICON, Icon::Share},
                                          {IDC_IDENTITY_ICON, Icon::Eye},
                                          {IDC_SIGN_IN_ICON, Icon::Person},
                                          {IDC_ENCRYPTION_ICON, Icon::Lock}};
    for (std::size_t i = 0; i < icons_.size(); ++i) icons_[i].attach(icons[i].first, this, icons[i].second);
    for (std::size_t i = 0; i < links_.size(); ++i) {
        links_[i].SubclassDlgItem(kLinks[i], this);
        links_[i].SetFont(&fonts_.link);
        links_[i].GetWindowRect(linkAreas_[i]);
        ScreenToClient(linkAreas_[i]);
        links_[i].fitToText();
    }
    taskbarCreated_ = RegisterWindowMessage(_T("TaskbarCreated"));
    icon_ = std::make_unique<TrayIcon>(m_hWnd, kTrayMessage);
    chat_.create(this);
    showState();
    link_ = std::make_unique<ServerLink>(m_hWnd, kLinkMessage);
    SetFocus();  // The person comes to read, thus no button needs the keyboard.
    return FALSE;
}

void ServerWindow::OnDestroy() {
    link_.reset();
    icon_.reset();
    StyledDialog::OnDestroy();
}

LRESULT ServerWindow::WindowProc(UINT message, WPARAM wParam, LPARAM lParam) {
    // The taskbar started again, and has no icons.
    if (taskbarCreated_ != 0 && message == taskbarCreated_) showState();
    return StyledDialog::WindowProc(message, wParam, lParam);
}

void ServerWindow::setVisible(std::initializer_list<int> controls, bool visible) {
    for (const int control : controls) GetDlgItem(control)->ShowWindow(visible ? SW_SHOW : SW_HIDE);
}

void ServerWindow::setLink(int control, const TCHAR* text) {
    const auto index = static_cast<std::size_t>(std::ranges::find(kLinks, control) - kLinks.begin());
    links_[index].SetWindowText(text);
    links_[index].MoveWindow(linkAreas_[index]);
    links_[index].fitToText();
}

void ServerWindow::changeIcon(std::size_t index, int control, gui::Icon icon) {
    icons_[index].UnsubclassWindow();
    icons_[index].attach(control, this, icon, icon == Icon::Warning ? gui::palette().warning : gui::palette().icon);
    icons_[index].Invalidate();
}

std::string ServerWindow::withPort(const std::string& address, const std::string& port) {
    return port == kUsualPort ? address : address + "::" + port;
}

void ServerWindow::showState() {
    const bool working = mode_ && conditionOf(state_) != Condition::Problem;
    const Condition condition = mode_ ? conditionOf(state_) : Condition::Problem;
    const char* text = !mode_                              ? "Not started"
                       : condition == Condition::Problem   ? "Problem"
                       : condition == Condition::Connected ? "Connected"
                                                           : "Ready";
    stateView_.show(condition, CString(text));
    band_.subtitle = !mode_ ? _T("Server") : *mode_ == ServerMode::Service ? _T("Server, service mode") : _T("Server, user mode");
    Invalidate();
    tray_ = icon_->show(condition, std::string("SolidVNC Server: ") + text);
    showConnectivity(working);
    showGuests();
    showSecurity();
}

void ServerWindow::showConnectivity(bool working) {
    setVisible({IDC_OTHER}, working);
    setVisible({IDC_OTHER_LIST}, working && expanded_);
    setVisible({IDC_START_SERVICE, IDC_START_USER}, !mode_);
    changeIcon(0, IDC_ADDRESS_ICON, working ? Icon::Computer : Icon::Warning);
    if (!mode_) {
        SetDlgItemText(IDC_ADDRESS, _T("The server does not operate"));
        SetDlgItemText(IDC_ADDRESS_TEXT, task_ == Task::Install ? _T("The system asks an administrator for the permission.")
                                                                : _T("Select how to share this computer."));
        return;
    }
    if (!working) {
        SetDlgItemText(IDC_ADDRESS, _T("Nobody can connect now"));
        SetDlgItemText(IDC_ADDRESS_TEXT, toCString(state_.value("problem")));
        return;
    }
    const std::vector<std::string> addresses = state_.all("address");
    const std::string computer = state_.value("computer");
    const std::string port = state_.value("port");
    SetDlgItemText(IDC_ADDRESS, toCString(withPort(addresses.empty() ? computer : addresses.front(), port)));
    SetDlgItemText(IDC_ADDRESS_TEXT, _T("Type this address in the SolidVNC client on the other computer."));
    setLink(IDC_OTHER, expanded_ ? _T("&Hide the other ways to connect") : _T("&Other ways to connect"));
    std::vector<std::string> others{withPort(computer, port) + " (in the same network)"};
    for (const auto& [name, kind] : {std::pair{"code", " (code)"}, std::pair{"one-time-code", " (code for one connection)"}}) {
        if (const std::string code = state_.value(name); !code.empty()) others.push_back(code + kind);
    }
    for (const std::string& address : state_.all("tailscale-address")) {
        others.push_back(withPort(address, port) + " (Tailscale)");
    }
    if (const std::string internet = state_.value("internet-address"); !internet.empty()) {
        // The value is the address and the port, with a space between them.
        const std::size_t space = internet.find(' ');
        others.push_back(withPort(internet.substr(0, space), internet.substr(space + 1)) + " (from the internet)");
    }
    for (const auto& [name, part] : {std::pair{"router-problem", ""}, std::pair{"gateway-problem", "Gateway: "}}) {
        if (const std::string problem = state_.value(name); !problem.empty()) others.push_back(part + problem);
    }
    for (std::size_t i = 1; i < addresses.size(); ++i) others.push_back(withPort(addresses[i], port));
    SetDlgItemText(IDC_OTHER_LIST, joined(others));
}

void ServerWindow::showGuests() {
    // Each value is the number, the address and the user name, with spaces between them.
    std::vector<std::string> guests;
    std::vector<std::string> lines;
    for (const auto& [verb, name] : {std::pair{"Receiving", "receiving"}, std::pair{"Sending", "sending"}}) {
        if (const std::string value = transfers_.value(name); !value.empty()) lines.push_back(transferText(verb, value));
    }
    if (!state_.value("recording").empty()) lines.push_back("This server records the session.");
    const std::vector<std::string> recorders = state_.all("record-guest");
    for (const std::string& guest : state_.all("guest")) {
        const std::size_t address = guest.find(' ') + 1;
        const std::size_t user = guest.find(' ', address) + 1;
        guests.push_back(guest.substr(user) + " (" + guest.substr(address, user - address - 1) + ")" +
                         (std::ranges::count(recorders, guest.substr(0, address - 1)) > 0 ? ", records the session" : ""));
    }
    CString title = _T("Nobody is connected");
    if (guests.size() == 1) title = _T("One user is connected");
    if (guests.size() > 1) title.Format(_T("%d users are connected"), static_cast<int>(guests.size()));
    SetDlgItemText(IDC_GUESTS, title);
    lines.insert(lines.end(), guests.begin(), guests.end());
    SetDlgItemText(IDC_GUEST_LIST, joined(lines));
    DragAcceptFiles(!state_.all("file-guest").empty());
    setVisible({IDC_DISCONNECT}, !guests.empty());
    const std::size_t readers = state_.all("chat-guest").size();
    setVisible({IDC_CHAT}, readers > 0);
    chat_.setUsers(readers);
}

void ServerWindow::showSecurity() {
    const std::string phrase = state_.value("catchphrase");
    SetDlgItemText(IDC_CATCHPHRASE, toCString(phrase));
    SetDlgItemText(IDC_SIGNATURE, joined(signatureLines(state_.value("signature"))));
    const std::string encryption = state_.value("encryption");
    const bool weak = encryption == "optional";
    changeIcon(4, IDC_ENCRYPTION_ICON, weak ? Icon::Warning : Icon::Lock);
    SetDlgItemText(IDC_ENCRYPTION_TEXT,
                   encryption == "require-256" ? _T("Each connection has 256-bit encryption.")
                   : weak                      ? _T("Old clients can connect without encryption.")
                   : mode_ ? _T("Each connection is encrypted. The SolidVNC client uses 256-bit AES.")
                           : _T("The server starts with encryption for each connection."));
}

LRESULT ServerWindow::OnLink(WPARAM, LPARAM) {
    while (const auto event = link_ ? link_->next() : std::nullopt) {
        if (event->message.type == "event") {
            icon_->tell(event->message.value("text"));
            continue;
        }
        if (event->message.type == "chat") {
            // Other persons can see the message of the icon, thus it does not have the text.
            const std::string sender = event->message.value("sender");
            icon_->tell(sender + " sent a chat message.");
            chat_.receive(sender, chatText(event->message));
            continue;
        }
        if (event->message.type == "transfers") {
            transfers_ = event->message;
            showGuests();
            continue;
        }
        if (!event->mode) transfers_ = {};
        mode_ = event->mode;
        state_ = event->message;
        showState();
        if (!mode_ && !asked_) OnStartService();
        asked_ = true;
    }
    // A question here would stop the messages of the server, thus it has its own message.
    if (newGateway_ && !state_.value("new-gateway-signature").empty()) {
        newGateway_ = false;
        PostMessage(WM_COMMAND, ID_SERVER_GATEWAY);
    }
    return 0;
}

void ServerWindow::runCommand(Task task, std::vector<std::string> arguments) {
    if (task_ != Task::None) return;
    if (command_.joinable()) command_.join();
    task_ = task;
    command_ = std::thread([this, window = m_hWnd, arguments = std::move(arguments)] {
        result_ = runAsAdministrator(arguments);
        ::PostMessage(window, kCommandMessage, 0, 0);
    });
}

LRESULT ServerWindow::OnCommandEnded(WPARAM, LPARAM) {
    const Task task = std::exchange(task_, Task::None);
    const CommandResult result = result_;
    showState();
    if (task == Task::Install) {
        if (result == CommandResult::Done) {
            // The service waits until the server in user mode releases the port.
            if (mode_ == ServerMode::User) {
                try {
                    askServer(ServerMode::User, {"stop", {}});
                } catch (const std::exception&) {
                    // It already ended.
                }
            }
        } else if (result == CommandResult::Failed) {
            AfxMessageBox(_T("The service did not start. An administrator can start \"solidvnc-server --install\" to see the cause."));
        } else if (!mode_ && AfxMessageBox(_T("Without an administrator, the server cannot start with the computer.\n\n")
                                           _T("Do you want to share only this desktop, until you log off?"),
                                           MB_YESNO | MB_ICONQUESTION) == IDYES) {
            OnStartUser();
        }
    } else if (result == CommandResult::Failed) {
        AfxMessageBox(_T("The server did not accept the change."));
    } else if (result != CommandResult::Done) {
        AfxMessageBox(_T("Only an administrator can change the service."));
    }
    return 0;
}

void ServerWindow::changeServer(Task task, const ControlMessage& request, std::vector<std::string> arguments) {
    if (!mode_) return;
    if (*mode_ == ServerMode::Service) return runCommand(task, std::move(arguments));
    try {
        askServer(*mode_, request);
    } catch (const std::exception& error) {
        AfxMessageBox(toCString(error.what()));
    }
}

void ServerWindow::OnStartService() {
    if (mode_ == ServerMode::Service) return;
    runCommand(Task::Install, {"--install"});
    showState();
}

void ServerWindow::OnStartUser() {
    try {
        startUserServer();
    } catch (const std::exception& error) {
        AfxMessageBox(toCString(error.what()));
    }
}

void ServerWindow::OnDisconnect() { changeServer(Task::Disconnect, {"disconnect", {{"guest", "0"}}}, {"--disconnect"}); }

void ServerWindow::OnRecord() {
    const bool start = state_.value("recording").empty();
    changeServer(Task::Record, {"record", {{"on", start ? "on" : "off"}}}, {start ? "--start-recording" : "--stop-recording"});
}

void ServerWindow::OnCode() {
    expanded_ = true;
    changeServer(Task::Code, {"one-time-code", {{"on", "on"}}}, {"--one-time-code"});
    showState();
}

void ServerWindow::OnGateway() {
    const std::string signature = state_.value("new-gateway-signature");
    if (signature.empty()) return;
    const CString question = _T("Compare these values with those that the gateway shows at its start:\n\n") +
                             toCString(state_.value("new-gateway-catchphrase")) + _T("\n\n") + joined(signatureLines(signature)) +
                             _T("\n\nAre they the same? The server then uses the gateway ") + toCString(state_.value("gateway")) + _T(".");
    if (AfxMessageBox(question, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    changeServer(Task::Change, {"change", {{"gateway-signature", signature}}}, {"--change", "--gateway-signature=" + signature});
}

void ServerWindow::OnSendFiles() {
    constexpr int kMaxPaths = 32 * 1024;  ///< In characters, for all of the paths.
    CFileDialog dialog(TRUE, nullptr, nullptr, OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_ALLOWMULTISELECT | OFN_EXPLORER,
                       _T("All files (*.*)|*.*||"), this);
    std::vector<TCHAR> buffer(kMaxPaths);
    dialog.m_ofn.lpstrFile = buffer.data();
    dialog.m_ofn.nMaxFile = kMaxPaths;
    if (dialog.DoModal() != IDOK) return;
    std::vector<std::string> paths;
    for (POSITION position = dialog.GetStartPosition(); position != nullptr;) {
        paths.push_back(gui::fromCString(dialog.GetNextPathName(position)));
    }
    sendFiles(paths);
}

void ServerWindow::OnDropFiles(HDROP drop) {
    std::vector<std::string> paths;
    const UINT count = ::DragQueryFile(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        CString path;
        const UINT length = ::DragQueryFile(drop, i, nullptr, 0);
        ::DragQueryFile(drop, i, path.GetBuffer(static_cast<int>(length) + 1), length + 1);
        path.ReleaseBuffer();
        paths.push_back(gui::fromCString(path));
    }
    ::DragFinish(drop);
    sendFiles(paths);
}

void ServerWindow::sendFiles(const std::vector<std::string>& paths) {
    constexpr std::size_t kMaxFiles = 50;  ///< In one message, which has a maximum length.
    if (!mode_) return;
    try {
        ControlMessage request;
        const auto send = [&] {
            if (!request.values.empty()) askServer(*mode_, request);
            request = {"send-files", {{"guest", "0"}}};
        };
        send();
        std::size_t files = 0;
        for (const std::string& path : paths) {
            for (const FileToSend& file : filesToSend(path)) {
                request.values.emplace_back("path", file.path);
                request.values.emplace_back("name", file.name);
                if (++files % kMaxFiles == 0) send();
            }
        }
        if (files % kMaxFiles != 0) send();
        if (files == 0) AfxMessageBox(_T("There are no files to send."));
    } catch (const std::exception& error) {
        AfxMessageBox(toCString(error.what()));
    }
}

void ServerWindow::OnSettings() {
    if (!mode_) return;
    ControlMessage change;
    try {
        change = editSettings(askServer(*mode_, {"settings", {}}), this);
    } catch (const std::exception& error) {
        AfxMessageBox(toCString(error.what()));
    }
    if (change.values.empty()) return;
    if (!state_.all("guest").empty() &&
        AfxMessageBox(_T("The server starts again with the new settings, and disconnects all users. Continue?"),
                      MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    if (!change.value("gateway").empty()) newGateway_ = expanded_ = true;
    std::vector<std::string> arguments{"--change"};
    for (const auto& [name, value] : change.values) arguments.push_back("--" + name + "=" + value);
    changeServer(Task::Change, change, std::move(arguments));
}

void ServerWindow::OnOther() {
    expanded_ = !expanded_;
    showConnectivity(true);
}

void ServerWindow::showMenu(CPoint position) {
    CMenu menu;
    menu.LoadMenu(IDR_MENU);
    CMenu& items = *menu.GetSubMenu(0);
    const auto enable = [&](UINT item, bool enabled) {
        items.EnableMenuItem(item, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
    };
    enable(ID_SERVER_SETTINGS, mode_.has_value());
    enable(ID_SERVER_CHAT, mode_.has_value());
    enable(ID_SERVER_SEND_FILES, !state_.all("file-guest").empty());
    enable(ID_SERVER_CODE, !state_.value("code").empty());
    enable(ID_SERVER_RECORD, !state_.all("guest").empty());
    items.CheckMenuItem(ID_SERVER_RECORD, MF_BYCOMMAND | (state_.value("recording").empty() ? MF_UNCHECKED : MF_CHECKED));
    enable(ID_SERVER_DISCONNECT, !state_.all("guest").empty());
    enable(ID_SERVER_SERVICE, mode_ != ServerMode::Service);
    if (state_.value("new-gateway-signature").empty()) items.DeleteMenu(ID_SERVER_GATEWAY, MF_BYCOMMAND);
    if (!hidden_) items.DeleteMenu(ID_SERVER_OPEN, MF_BYCOMMAND);
    items.TrackPopupMenu(TPM_LEFTALIGN | TPM_RIGHTBUTTON, position.x, position.y, this);
}

void ServerWindow::OnMenu() {
    CRect area;
    menuButton_.GetWindowRect(area);
    showMenu({area.left, area.bottom});
}

LRESULT ServerWindow::OnTray(WPARAM, LPARAM event) {
    if (event == WM_LBUTTONUP) OnOpen();
    if (event == WM_RBUTTONUP) {
        CPoint position;
        GetCursorPos(&position);
        // Without these two calls, the menu stays open after a click outside it.
        SetForegroundWindow();
        showMenu(position);
        PostMessage(WM_NULL);
    }
    return 0;
}

void ServerWindow::OnOpen() {
    hidden_ = false;
    ShowWindow(SW_SHOWNORMAL);
    SetForegroundWindow();
}

void ServerWindow::OnCancel() {
    if (!tray_) return OnExit();
    hidden_ = true;
    ShowWindow(SW_HIDE);
}

void ServerWindow::OnAbout() {
    AfxMessageBox(_T("SolidVNC Server ") _T(SOLIDVNC_VERSION)
                  _T("\n\nCopyright (C) 2026 the SolidVNC project owner and the SolidVNC contributors\n")
                  _T("Free software under the GNU AGPL, version 3. There is no warranty."),
                  MB_OK | MB_ICONINFORMATION);
}

void ServerWindow::OnExit() {
    if (mode_ == ServerMode::User) {
        if (AfxMessageBox(_T("The server stops, and nobody can connect. Continue?"), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        try {
            askServer(ServerMode::User, {"stop", {}});
        } catch (const std::exception&) {
            // It already ended.
        }
    }
    EndDialog(IDCANCEL);
}

}  // namespace solidvnc::server
