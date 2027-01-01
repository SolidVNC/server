// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/settings_sheet.h"

#include <algorithm>
#include <array>

#include "gui/text.h"

namespace solidvnc::server {
namespace {

using gui::toCString;

/** The check boxes of the users page, and their permissions. */
constexpr std::array<std::pair<int, Permission>, 11> kPermissions{{{IDC_MAY_VIEW, Permission::View},
                                                                  {IDC_MAY_TYPE, Permission::Keyboard},
                                                                  {IDC_MAY_POINT, Permission::Mouse},
                                                                  {IDC_MAY_COPY, Permission::Clipboard},
                                                                  {IDC_MAY_CHAT, Permission::Chat},
                                                                  {IDC_MAY_SEND_FILES, Permission::SendFiles},
                                                                  {IDC_MAY_GET_FILES, Permission::GetFiles},
                                                                  {IDC_MAY_HEAR, Permission::Sound},
                                                                  {IDC_MAY_PRINT, Permission::Print},
                                                                  {IDC_MAY_RECORD, Permission::Record},
                                                                  {IDC_MAY_SKIP, Permission::SkipApproval}}};

}  // namespace

bool SettingValues::locked(const std::string& name) const {
    const std::vector<std::string> names = old_.all("locked");
    return std::ranges::find(names, name) != names.end();
}

void SettingValues::set(const std::string& name, const std::string& value) {
    if (locked(name)) return;
    for (auto& [key, text] : values_.values) {
        if (key == name) text = value;
    }
}

ControlMessage SettingValues::change() const {
    ControlMessage result{"change", {}};
    for (const auto& [name, value] : values_.values) {
        if (value != old_.value(name)) result.values.emplace_back(name, value);
    }
    return result;
}

bool SettingsPage::isCheckBox(int control) const {
    TCHAR name[32] = {};
    ::GetClassName(GetDlgItem(control)->GetSafeHwnd(), name, static_cast<int>(std::size(name)));
    return CString(name).CompareNoCase(_T("Button")) == 0;
}

BOOL SettingsPage::OnInitDialog() {
    // The lists need their contents before the base class selects an entry.
    for (const Binding& binding : bindings_) {
        for (const Choice& choice : binding.choices) {
            const CString text(choice.text);
            SendDlgItemMessage(binding.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(static_cast<LPCTSTR>(text)));
        }
    }
    for (const Binding& binding : bindings_) {
        if (values_.locked(binding.setting)) GetDlgItem(binding.control)->EnableWindow(FALSE);
    }
    return CPropertyPage::OnInitDialog();
}

void SettingsPage::DoDataExchange(CDataExchange* exchange) {
    CPropertyPage::DoDataExchange(exchange);
    for (const Binding& binding : bindings_) {
        std::string value = values_.get(binding.setting);
        if (!binding.choices.empty()) {
            int index = 0;
            while (index + 1 < static_cast<int>(binding.choices.size()) && binding.choices[index].value != value) ++index;
            DDX_CBIndex(exchange, binding.control, index);
            if (index >= 0) value = binding.choices[index].value;
        } else if (isCheckBox(binding.control)) {
            int checked = value == "on" ? BST_CHECKED : BST_UNCHECKED;
            DDX_Check(exchange, binding.control, checked);
            value = checked == BST_CHECKED ? "on" : "off";
        } else {
            CString text = toCString(value);
            DDX_Text(exchange, binding.control, text);
            value = gui::fromCString(text);
        }
        if (exchange->m_bSaveAndValidate) values_.set(binding.setting, value);
    }
}

BEGIN_MESSAGE_MAP(UsersPage, SettingsPage)
    ON_LBN_SELCHANGE(IDC_USER_LIST, OnSelect)
    ON_BN_CLICKED(IDC_USER_ADD, OnAdd)
    ON_BN_CLICKED(IDC_USER_REMOVE, OnRemove)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_MAY_VIEW, IDC_MAY_RECORD, OnPermission)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_MAY_PRINT, IDC_MAY_PRINT, OnPermission)
END_MESSAGE_MAP()

BOOL UsersPage::OnInitDialog() {
    SettingsPage::OnInitDialog();
    list_.SubclassDlgItem(IDC_USER_LIST, this);
    if (values_.locked("permissions")) {
        for (const int control : {IDC_USER_NAME, IDC_USER_ADD}) GetDlgItem(control)->EnableWindow(FALSE);
    }
    fill(entries_.empty() ? -1 : 0);
    return TRUE;
}

void UsersPage::DoDataExchange(CDataExchange* exchange) {
    SettingsPage::DoDataExchange(exchange);
    if (exchange->m_bSaveAndValidate) values_.set("permissions", formatAccess(entries_));
}

AccessEntry* UsersPage::selected() {
    const int index = list_.GetCurSel();
    return index >= 0 && index < static_cast<int>(entries_.size()) ? &entries_[static_cast<std::size_t>(index)] : nullptr;
}

void UsersPage::fill(int selection) {
    list_.ResetContent();
    for (const AccessEntry& entry : entries_) {
        list_.AddString(entry.name == "*" ? CString(_T("* (all users)")) : toCString(entry.name));
    }
    list_.SetCurSel(selection);
    SetDlgItemText(IDC_USERS_EMPTY,
                   entries_.empty() ? _T("Without a list, only an administrator can connect. In user mode, only you can.")
                                    : _T(""));
    OnSelect();
}

void UsersPage::OnSelect() {
    const AccessEntry* entry = selected();
    const bool mayChange = entry != nullptr && !values_.locked("permissions");
    for (const auto& [control, permission] : kPermissions) {
        GetDlgItem(control)->EnableWindow(mayChange);
        CheckDlgButton(control, entry && permits(entry->permission, permission) ? BST_CHECKED : BST_UNCHECKED);
    }
    GetDlgItem(IDC_USER_REMOVE)->EnableWindow(mayChange);
}

void UsersPage::OnAdd() {
    const std::string name = gui::controlText(*this, IDC_USER_NAME);
    try {
        // The name must be only one entry.
        const auto added = parseAccess(name + ":normal");
        if (added.size() != 1) throw std::runtime_error("Add one name at a time.");
        entries_.push_back(added.front());
    } catch (const std::exception& error) {
        AfxMessageBox(toCString(name.empty() ? "Type a name first." : error.what()));
        return;
    }
    SetDlgItemText(IDC_USER_NAME, _T(""));
    fill(static_cast<int>(entries_.size()) - 1);
}

void UsersPage::OnRemove() {
    const int index = list_.GetCurSel();
    if (!selected()) return;
    entries_.erase(entries_.begin() + index);
    fill(std::min(index, static_cast<int>(entries_.size()) - 1));
}

void UsersPage::OnPermission(UINT) {
    AccessEntry* entry = selected();
    if (!entry) return;
    entry->permission = Permission::None;
    for (const auto& [control, permission] : kPermissions) {
        if (IsDlgButtonChecked(control) == BST_CHECKED) entry->permission = entry->permission | permission;
    }
}

ControlMessage editSettings(const ControlMessage& settings, CWnd* parent) {
    SettingValues values(settings);
    SettingsPage connections(
        IDD_CONNECTIONS_PAGE, values,
        {{IDC_PORT, "port"},
         {IDC_ENCRYPTION_MODE,
          "encryption",
          {{"require-256", "Only 256-bit encryption"},
           {"require", "Each encrypted connection"},
           {"optional", "Also without encryption (not safe)"}}},
         {IDC_ADDRESS_RULES, "addresses"},
         {IDC_APPROVAL,
          "approval",
          {{"never", "Accept without a question"},
           {"always", "Ask me each time"},
           {"when-logged-on", "Ask only when a user is logged on"}}},
         {IDC_APPROVAL_SECONDS, "approval-seconds"},
         {IDC_IDLE_MINUTES, "idle-minutes"},
         {IDC_NOTIFY, "notify"},
         {IDC_ROUTER_PORT, "router-port"}});
    UsersPage users(values);
    SettingsPage signIn(IDD_SIGN_IN_PAGE, values,
                        {{IDC_PASSWORD, "password"},
                         {IDC_KERBEROS, "kerberos"},
                         {IDC_OPENID_ISSUER, "openid-issuer"},
                         {IDC_OPENID_CLIENT, "openid-client"},
                         {IDC_OPENID_SECRET, "openid-secret"}});
    SettingsPage privacy(IDD_PRIVACY_PAGE, values,
                         {{IDC_BLANK_SCREEN, "blank-screen"},
                          {IDC_BLOCK_INPUT, "block-local-input"},
                          {IDC_LAST_USER,
                           "last-user",
                           {{"nothing", "Do nothing"}, {"lock", "Lock the computer"}, {"log-off", "Log off"}}},
                          {IDC_PASS_SIGN_IN, "pass-sign-in"},
                          {IDC_RECORD, "record"}});
    SettingsPage desktop(IDD_DESKTOP_PAGE, values,
                         {{IDC_REMOVE_BACKGROUND, "remove-background"},
                          {IDC_DISABLE_EFFECTS, "disable-effects"},
                          {IDC_DIRECTX, "directx"},
                          {IDC_VIDEO, "video"},
                          {IDC_OWN_DESKTOP, "own-desktop"},
                          {IDC_DESKTOP_SIZE, "desktop-size"}});
    SettingsPage gateway(IDD_GATEWAY_PAGE, values, {{IDC_GATEWAY, "gateway"}, {IDC_GATEWAY_KEY, "gateway-key"}});
    SettingsPage secondFactor(IDD_SECOND_FACTOR_PAGE, values,
                              {{IDC_RADIUS_SERVER, "radius-server"},
                               {IDC_RADIUS_SECRET, "radius-secret"},
                               {IDC_RADIUS_SECONDS, "radius-seconds"},
                               {IDC_RADIUS_ASK, "radius-ask"}});
    CPropertySheet sheet(values.managed() ? _T("SolidVNC Server settings (some are locked)")
                                          : _T("SolidVNC Server settings"), parent);
    // There is no help, thus Windows must not show its button.
    constexpr DWORD kNoContextHelp = 0x02000000;
    sheet.m_psh.dwFlags |= PSH_NOAPPLYNOW | kNoContextHelp;
    for (CPropertyPage* page : {static_cast<CPropertyPage*>(&connections), static_cast<CPropertyPage*>(&users),
                                static_cast<CPropertyPage*>(&signIn),
                                static_cast<CPropertyPage*>(&privacy), static_cast<CPropertyPage*>(&desktop),
                                static_cast<CPropertyPage*>(&gateway), static_cast<CPropertyPage*>(&secondFactor)}) {
        page->m_psp.dwFlags &= ~static_cast<DWORD>(PSP_HASHELP);
        sheet.AddPage(page);
    }
    return sheet.DoModal() == IDOK ? values.change() : ControlMessage{"change", {}};
}

}  // namespace solidvnc::server
