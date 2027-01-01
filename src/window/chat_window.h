// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <string>

#include "gui/style.h"

namespace solidvnc::server {

/**
 * The window for the chat with the connected users.
 *
 * It stays in the memory when the person closes it, thus it keeps the
 * messages until the program ends.
 */
class ChatWindow : public gui::StyledDialog {
public:
    /** Sends a text to the users. It throws std::exception if nobody can get the text. */
    using Sender = std::function<void(const std::string& text)>;

    /** @param sender  Sends the texts of the person. */
    explicit ChatWindow(Sender sender);

    /**
     * Make the window. It is not visible.
     * @param parent  The window of the server.
     */
    bool create(CWnd* parent);

    /**
     * Show how many users can chat.
     * @param count  The number of users.
     */
    void setUsers(std::size_t count);

    /**
     * Show a message of a user. The window opens, but does not take the keyboard from a different program.
     * @param sender  The name of the user.
     * @param text    The UTF-8 text.
     */
    void receive(const std::string& sender, const std::string& text);

    /** Open the window for the person. */
    void open();

protected:
    BOOL OnInitDialog() override;
    void OnOK() override;
    void OnCancel() override { ShowWindow(SW_HIDE); }

private:
    /**
     * Add a message to the history.
     * @param author  The name of the author.
     * @param text    The UTF-8 text.
     */
    void add(const CString& author, const std::string& text);

    const Sender sender_;
};

}  // namespace solidvnc::server
