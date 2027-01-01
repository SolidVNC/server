// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The accounts of Linux and macOS. PAM examines the password with the rules
// of the system, thus LDAP and other directories also work.
#include "accounts.h"

#include <grp.h>
#include <netdb.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <span>
#include <utility>

#include "solidvnc/base/text.h"

namespace solidvnc::server {
namespace {

constexpr const char* kService = "solidvnc";  ///< The name of the file in /etc/pam.d.

/**
 * Tell if a text is the address of a computer, and not a name.
 * @param text  The text.
 */
bool isNetworkAddress(const std::string& text) {
    addrinfo hints{}, *result = nullptr;
    hints.ai_flags = AI_NUMERICHOST;
    if (getaddrinfo(text.c_str(), nullptr, &hints, &result) != 0) return false;
    freeaddrinfo(result);
    return true;
}

/** Answers the questions of PAM. */
class Conversation {
public:
    /** @param request  The data from the client. It must exist longer than this object. */
    explicit Conversation(const SignInRequest& request) : request_(request) {}

    /**
     * Get the function for pam_start(). The other parameter is the object.
     * @param count     The number of messages.
     * @param messages  The messages.
     * @param answers   Gets the answers. PAM releases them with free().
     * @param data      The object.
     */
    static int answer(int count, const pam_message** messages, pam_response** answers, void* data) {
        if (count <= 0 || count > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
        std::vector<std::string> texts;
        try {
            texts = static_cast<Conversation*>(data)->find({messages, static_cast<std::size_t>(count)});
        } catch (const std::exception&) {
            // The connection stopped. An exception must not go through the library.
            return PAM_CONV_ERR;
        }
        auto* list = static_cast<pam_response*>(std::calloc(texts.size(), sizeof(pam_response)));
        if (!list) return PAM_BUF_ERR;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            if (!texts[i].empty()) list[i].resp = strdup(texts[i].c_str());
            wipe(texts[i]);
        }
        *answers = list;
        return PAM_SUCCESS;
    }

private:
    /**
     * Find the answers. The first secret question is for the password. The client gets the others.
     * @param messages  The messages of PAM.
     * @return A text for each message. It is empty if there is no answer, and the sign-in then fails.
     */
    std::vector<std::string> find(std::span<const pam_message*> messages) {
        std::vector<std::string> texts(messages.size());
        std::vector<std::size_t> positions;
        SignInQuestions questions;
        for (std::size_t i = 0; i < messages.size(); ++i) {
            const std::string text = messages[i]->msg ? messages[i]->msg : "";
            const int style = messages[i]->msg_style;
            if (style != PAM_PROMPT_ECHO_OFF && style != PAM_PROMPT_ECHO_ON) {
                text_ += (text_.empty() ? "" : "\n") + text;
            } else if (style == PAM_PROMPT_ECHO_OFF && !std::exchange(passwordUsed_, true)) {
                texts[i] = request_.password;
            } else {
                positions.push_back(i);
                questions.questions.push_back({text, style == PAM_PROMPT_ECHO_OFF});
            }
        }
        if (positions.empty() || !request_.ask) return texts;
        questions.text = std::exchange(text_, {});
        const auto answers = request_.ask(questions);
        for (std::size_t i = 0; answers && i < std::min(answers->size(), positions.size()); ++i) {
            texts[positions[i]] = (*answers)[i];
        }
        return texts;
    }

    const SignInRequest& request_;
    bool passwordUsed_ = false;
    std::string text_;  ///< The information that the client gets with the next question.
};

/** One PAM session. The destructor closes it. */
class PamSession {
public:
    /**
     * Start the session.
     * @param request  The data from the client. It must exist longer than this object.
     */
    explicit PamSession(const SignInRequest& request)
        : conversation_(request), callback_{Conversation::answer, &conversation_} {
        result_ = pam_start(kService, request.user.c_str(), &callback_, &handle_);
        // PAM asks DNS for a name, which can take many seconds. A client of a gateway has only a name.
        if (result_ == PAM_SUCCESS && isNetworkAddress(request.address)) {
            result_ = pam_set_item(handle_, PAM_RHOST, request.address.c_str());
        }
    }
    ~PamSession() {
        if (handle_) pam_end(handle_, result_);
    }
    PamSession(const PamSession&) = delete;
    PamSession& operator=(const PamSession&) = delete;

    /**
     * Examine the password, and if the account can be used now.
     * @return The name of the account, or nothing.
     */
    std::optional<std::string> verify() {
        if (result_ == PAM_SUCCESS) result_ = pam_authenticate(handle_, PAM_DISALLOW_NULL_AUTHTOK | PAM_SILENT);
        if (result_ == PAM_SUCCESS) result_ = pam_acct_mgmt(handle_, PAM_DISALLOW_NULL_AUTHTOK | PAM_SILENT);
        // PAM can change the name, for example if it accepts an email address.
        const void* name = nullptr;
        if (result_ == PAM_SUCCESS) result_ = pam_get_item(handle_, PAM_USER, &name);
        if (result_ != PAM_SUCCESS || !name) return std::nullopt;
        return static_cast<const char*>(name);
    }

private:
    Conversation conversation_;
    pam_conv callback_;
    pam_handle_t* handle_ = nullptr;
    int result_;
};

/**
 * Get the names of the groups of a user.
 * @param user  The user.
 */
std::vector<std::string> groupsOf(const passwd& user) {
#ifdef __APPLE__
    using GroupId = int;
#else
    using GroupId = gid_t;
#endif
    int count = 64;
    std::vector<GroupId> ids(static_cast<std::size_t>(count));
    const auto primary = static_cast<GroupId>(user.pw_gid);
    // macOS does not always give the necessary size, thus double it.
    while (getgrouplist(user.pw_name, primary, ids.data(), &count) < 0 && ids.size() < 65536) {
        count = static_cast<int>(ids.size() * 2);
        ids.resize(static_cast<std::size_t>(count));
    }
    ids.resize(std::min(ids.size(), static_cast<std::size_t>(count)));
    std::vector<std::string> names;
    std::vector<char> buffer(65536);
    for (const GroupId id : ids) {
        group entry{};
        group* found = nullptr;
        if (getgrgid_r(static_cast<gid_t>(id), &entry, buffer.data(), buffer.size(), &found) == 0 && found) {
            names.emplace_back(found->gr_name);
        }
    }
    return names;
}

/**
 * Get an account from the list of the system.
 * @param find  Calls getpwnam_r or getpwuid_r.
 */
template <class Find>
std::optional<Account> lookUp(Find find) {
    passwd entry{};
    passwd* found = nullptr;
    std::vector<char> buffer(65536);
    if (find(&entry, buffer.data(), buffer.size(), &found) != 0 || !found) return std::nullopt;
    Account account{found->pw_name, groupsOf(*found), found->pw_uid == 0};
    // The members of these groups can use sudo. macOS and old Ubuntu have "admin".
    for (const char* group : {"sudo", "wheel", "admin"}) {
        if (std::ranges::find(account.groups, group) != account.groups.end()) account.administrator = true;
    }
    return account;
}

}  // namespace

std::optional<Account> signIn(const SignInRequest& request) {
    // The functions of C stop at a zero byte, thus they would see a different text.
    const auto usable = [](const std::string& text) { return !text.empty() && text.find('\0') == text.npos; };
    if (!usable(request.user) || !usable(request.password)) return std::nullopt;
    const auto name = PamSession(request).verify();
    if (!name) return std::nullopt;
    return lookUp([&](auto... arguments) { return getpwnam_r(name->c_str(), arguments...); });
}

std::optional<Account> ticketAccount(const std::string& name, void*) {
    // The realm can have persons that have no account on this computer.
    Account account{name, {}};
    account.outside = true;
    return account;
}

Account currentAccount() {
    return lookUp([](auto... arguments) { return getpwuid_r(geteuid(), arguments...); }).value_or(Account{});
}

}  // namespace solidvnc::server
