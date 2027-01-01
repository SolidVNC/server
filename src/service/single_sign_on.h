// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sign-in with a token of Kerberos or OpenID Connect, and without a password.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "access_list.h"
#include "settings.h"
#include "solidvnc/base/sign_in.h"
#include "solidvnc/sso/open_id.h"

namespace solidvnc::server {

/**
 * Examines the tokens of the clients. The settings select the methods. All
 * threads can use an object of this class.
 */
class SingleSignOn {
public:
    /** Sends an answer to the client and gets its next token. */
    using Exchange = std::function<std::vector<std::uint8_t>(std::span<const std::uint8_t> answer)>;

    /**
     * Find the methods that the server can use.
     * @param settings  The settings.
     * @param http      Sends the requests to the account service. Null selects the library of the system.
     * @throws SettingError  A client could not use any sign-in method.
     */
    explicit SingleSignOn(const ServerSettings& settings, std::unique_ptr<sso::HttpClient> http = nullptr);

    /** Get the methods for the clients. */
    const std::vector<TokenMethod>& methods() const { return methods_; }

    /** Get the reasons why the server does not offer a method of the settings. */
    const std::vector<std::string>& problems() const { return problems_; }

    /**
     * Examine a token. This proves who the user is, and not that the user can connect.
     * @param type      The method.
     * @param token     The first token of the client.
     * @param binding   The value that connects the token to this connection.
     * @param exchange  Continues the exchange of tokens.
     * @return The user, or nothing for the guest account of Windows.
     * @throws std::exception  The token is not correct. The message is only for the log.
     */
    std::optional<Account> check(TokenType type, std::span<const std::uint8_t> token, const SignInBinding& binding,
                                 const Exchange& exchange);

private:
    std::vector<TokenMethod> methods_;
    std::vector<std::string> problems_;
    std::unique_ptr<sso::HttpClient> http_;
    std::unique_ptr<sso::OpenIdVerifier> openId_;  ///< Null if the server does not use OpenID Connect.
};

}  // namespace solidvnc::server
