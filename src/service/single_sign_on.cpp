// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "single_sign_on.h"

#include <utility>

#include "accounts.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/sso/kerberos.h"

namespace solidvnc::server {
namespace {

/** The start of the names, thus they are different from the accounts of the computer. */
constexpr const char* kOpenIdPrefix = "openid:";

/**
 * Make an account from a correct user of OpenID Connect.
 * @param user  The user.
 */
Account openIdAccount(const sso::OpenIdUser& user) {
    Account account{kOpenIdPrefix + user.subject, {}};
    for (const std::string& group : user.groups) account.groups.push_back(kOpenIdPrefix + group);
    account.outside = true;
    // Only the subject never changes, thus the address is only for persons to read.
    if (user.emailVerified) account.label = user.email;
    return account;
}

}  // namespace

SingleSignOn::SingleSignOn(const ServerSettings& settings, std::unique_ptr<sso::HttpClient> http) : http_(std::move(http)) {
    if (settings.kerberos) {
        if (sso::canCheckKerberos()) {
            methods_.push_back({TokenType::Kerberos, {}, {}, {}});
        } else {
            problems_.push_back("This computer cannot examine the tickets of Kerberos.");
        }
    }
    if (settings.openIdIssuer.empty() != settings.openIdClient.empty()) {
        problems_.push_back("OpenID Connect needs the two settings openid-issuer and openid-client.");
    } else if (!settings.openIdIssuer.empty()) {
        if (!http_) http_ = sso::makeHttpClient();
        if (http_) {
            methods_.push_back({TokenType::OpenIdConnect, settings.openIdIssuer, settings.openIdClient, "openid email",
                                settings.openIdSecret});
            openId_ = std::make_unique<sso::OpenIdVerifier>(*http_, methods_.back());
        } else {
            problems_.push_back("This computer has no library for web requests, thus it cannot use OpenID Connect.");
        }
    }
    if (!settings.password && methods_.empty()) {
        throw SettingError("No client can sign in. Set \"password\" to on, or set up single sign-on." +
                           (problems_.empty() ? "" : " " + problems_.front()));
    }
}

std::optional<Account> SingleSignOn::check(TokenType type, std::span<const std::uint8_t> token,
                                           const SignInBinding& binding, const Exchange& exchange) {
    if (type == TokenType::Kerberos) {
        const sso::KerberosUser user = sso::checkKerberos(token, binding, exchange);
        return ticketAccount(user.name, user.accessToken.get());
    }
    if (!openId_) throw NotAvailable("The server does not use OpenID Connect.");
    return openIdAccount(openId_->check(token, binding));
}

}  // namespace solidvnc::server
