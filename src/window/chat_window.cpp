// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/chat_window.h"

#include "gui/text.h"
#include "solidvnc/base/feature.h"
#include "window/resource.h"

namespace solidvnc::server {
namespace {

constexpr int kMaxHistory = 30000;  ///< In characters. The edit control of Windows 95 permits 64 KB.

/** One UTF-16 unit uses a maximum of three bytes in UTF-8. */
constexpr int kMaxInput = static_cast<int>(kMaxChat / 3);

}  // namespace

ChatWindow::ChatWindow(Sender sender) : StyledDialog(IDD_CHAT, nullptr), sender_(std::move(sender)) {}

bool ChatWindow::create(CWnd* parent) { return CreateIndirect(m_lpDialogTemplate, parent) != FALSE; }

BOOL ChatWindow::OnInitDialog() {
    StyledDialog::OnInitDialog();
    SetIcon(AfxGetApp()->LoadIcon(IDR_MAINFRAME), FALSE);
    SendDlgItemMessage(IDC_CHAT_TEXT, EM_LIMITTEXT, kMaxInput);
    SendDlgItemMessage(IDC_CHAT_HISTORY, EM_LIMITTEXT, kMaxHistory + 2 * static_cast<int>(kMaxChat));
    setUsers(0);
    return TRUE;
}

void ChatWindow::setUsers(std::size_t count) {
    CString text = _T("No connected user can chat now.");
    if (count == 1) text = _T("One connected user can read your messages.");
    if (count > 1) text.Format(_T("%d connected users can read your messages."), static_cast<int>(count));
    SetDlgItemText(IDC_CHAT_USERS, text);
    GetDlgItem(IDOK)->EnableWindow(count > 0);
}

void ChatWindow::receive(const std::string& sender, const std::string& text) {
    add(gui::toCString(sender), text);
    if (!IsWindowVisible()) ShowWindow(SW_SHOWNOACTIVATE);
    if (GetActiveWindow() != this) FlashWindow(TRUE);
}

void ChatWindow::open() {
    ShowWindow(SW_SHOWNORMAL);
    SetForegroundWindow();
    GetDlgItem(IDC_CHAT_TEXT)->SetFocus();
}

void ChatWindow::OnOK() {
    const std::string text = gui::controlText(*this, IDC_CHAT_TEXT);
    if (text.empty() || !GetDlgItem(IDOK)->IsWindowEnabled()) return;
    try {
        sender_(text);
    } catch (const std::exception& error) {
        AfxMessageBox(gui::toCString(error.what()));
        return;
    }
    add(_T("You"), text);
    SetDlgItemText(IDC_CHAT_TEXT, _T(""));
}

void ChatWindow::add(const CString& author, const std::string& text) {
    CEdit& history = *static_cast<CEdit*>(GetDlgItem(IDC_CHAT_HISTORY));
    if (history.GetWindowTextLength() > kMaxHistory) {
        // Remove the oldest half, in full lines.
        history.SetSel(0, history.LineIndex(history.LineFromChar(kMaxHistory / 2)), TRUE);
        history.ReplaceSel(_T(""));
    }
    CString lines = gui::toCString(text);
    lines.Replace(_T("\n"), _T("\r\n    "));
    const CString line = CTime::GetCurrentTime().Format(_T("%H:%M  ")) + author + _T(": ") + lines + _T("\r\n");
    const int end = history.GetWindowTextLength();
    history.SetSel(end, end);
    history.ReplaceSel(line);
}

}  // namespace solidvnc::server
