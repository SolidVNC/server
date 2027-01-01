// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <afxwin.h>
#include <afxcmn.h>
#include <afxdlgs.h>

#include <string>
#include <vector>

#include "control/message.h"
#include "service/access_list.h"
#include "window/resource.h"

namespace solidvnc::server {

/** The settings as text. The pages change them. */
class SettingValues {
public:
    /** @param settings  The "settings" message of the server. */
    explicit SettingValues(const ControlMessage& settings) : old_(settings), values_(settings) {}

    /**
     * Get a setting.
     * @param name  The name. It is the same as in the settings file.
     */
    std::string get(const std::string& name) const { return values_.value(name); }

    /**
     * Tell if the organization manages a setting. Then the person cannot change it.
     * @param name  The name.
     */
    bool locked(const std::string& name) const;

    /** Tell if the organization manages one setting or more. */
    bool managed() const { return !old_.value("locked").empty(); }

    /**
     * Change a setting. A name that the server does not know, and a locked setting, do not change.
     * @param name   The name.
     * @param value  The new value.
     */
    void set(const std::string& name, const std::string& value);

    /** Get a "change" message with the settings that are different now. */
    ControlMessage change() const;

private:
    const ControlMessage old_;
    ControlMessage values_;
};

/**
 * The base class of the pages.
 *
 * A page gives a table that connects its controls to settings. Thus a new
 * setting needs only a control and a table row.
 */
class SettingsPage : public CPropertyPage {
public:
    /** An entry of a list, and the value in the settings file. */
    struct Choice {
        const char* value;
        const char* text;
    };

    /** A control and its setting. */
    struct Binding {
        int control;
        const char* setting;
        std::vector<Choice> choices = {};  ///< For a list. If it is empty, the control is a check box or a field.
    };

    /**
     * Make a page.
     * @param page      The number of the dialog resource.
     * @param values    The settings. They must exist longer than this object.
     * @param bindings  The controls.
     */
    SettingsPage(UINT page, SettingValues& values, std::vector<Binding> bindings)
        : CPropertyPage(page), values_(values), bindings_(std::move(bindings)) {}

protected:
    BOOL OnInitDialog() override;
    void DoDataExchange(CDataExchange* exchange) override;

    SettingValues& values_;

private:
    /**
     * Tell if a control is a check box.
     * @param control  The number of the control.
     */
    bool isCheckBox(int control) const;

    const std::vector<Binding> bindings_;
};

/** The page with the users and their permissions. */
class UsersPage : public SettingsPage {
public:
    /** @param values  The settings. They must exist longer than this object. */
    explicit UsersPage(SettingValues& values)
        : SettingsPage(IDD_USERS_PAGE, values, {}), entries_(parseAccess(values.get("permissions"))) {}

protected:
    BOOL OnInitDialog() override;
    void DoDataExchange(CDataExchange* exchange) override;
    afx_msg void OnSelect();
    afx_msg void OnAdd();
    afx_msg void OnRemove();
    afx_msg void OnPermission(UINT control);
    DECLARE_MESSAGE_MAP()

private:
    /** Get the entry that the list shows, or null. */
    AccessEntry* selected();

    /**
     * Show the entries in the list.
     * @param selection  The entry to select, or -1.
     */
    void fill(int selection);

    std::vector<AccessEntry> entries_;
    CListBox list_;
};

/**
 * Show the settings window.
 * @param settings  The "settings" message of the server.
 * @param parent    The window below.
 * @return A "change" message. It has no values if the person changed nothing or selected Cancel.
 */
ControlMessage editSettings(const ControlMessage& settings, CWnd* parent);

}  // namespace solidvnc::server
