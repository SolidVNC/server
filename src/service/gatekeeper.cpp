// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "gatekeeper.h"

namespace solidvnc::server {

Gatekeeper::Gatekeeper(const ServerSettings& settings, Doorway& doorway, ActivityLog& log)
    : addresses_(settings.addresses),
      access_(settings.permissions),
      approval_(settings.approval),
      approvalTime_(settings.approvalSeconds),
      doorway_(doorway),
      log_(log),
      secondFactor_(makeSecondFactor(settings)) {}

bool Gatekeeper::permitsAddress(const std::string& address) {
    if (addresses_.permits(address)) return true;
    log_.add({Activity::Refused, address, {}, "The address rules do not permit this address."});
    return false;
}

std::optional<Visitor> Gatekeeper::signIn(const SignInRequest& request) {
    return admit(request.address, request.user, [&] { return doorway_.signIn(request); },
                 [&](const Account& account) {
                     if (secondFactor_) secondFactor_->check(account, request);
                 });
}

std::optional<Visitor> Gatekeeper::signIn(const std::string& address, const std::function<std::optional<Account>()>& check) {
    return admit(address, {}, check, [](const Account&) {});
}

std::optional<Visitor> Gatekeeper::admit(const std::string& address, const std::string& user,
                                         const std::function<std::optional<Account>()>& check,
                                         const std::function<void(const Account&)>& confirm) {
    const auto refuse = [&](Activity activity, const std::string& name, const std::string& cause) {
        log_.add({activity, address, name, cause});
        return std::nullopt;
    };
    if (!guard_.begin(address)) return refuse(Activity::Refused, user, "Too many wrong passwords.");
    std::optional<Account> account;
    try {
        account = check();
    } catch (const std::exception& error) {
        return refuse(Activity::SignInFailed, user, error.what());
    }
    if (!account) return refuse(Activity::SignInFailed, user, "The user name or the password is not correct.");
    const Permission permission = permissionOf(*account);
    // Without this permission the attempt stays a failure. A client could otherwise
    // use one good account to clear the wait and try the passwords of a different user.
    if (!permits(permission, Permission::View)) {
        // The administrator can copy the name from the log to the setting "permissions".
        return refuse(Activity::Refused, user.empty() ? account->name : user,
                      "This user has no permission." + (account->label.empty() ? "" : " The address is " + account->label + "."));
    }
    // This is the last step. A stranger without the password cannot send messages to the telephone of the user.
    try {
        confirm(*account);
    } catch (const std::exception& error) {
        return refuse(Activity::SignInFailed, user, error.what());
    }
    guard_.succeeded(address);
    return Visitor{*account, address, permission};
}

void Gatekeeper::stop() {
    if (secondFactor_) secondFactor_->cancel();
}

Permission Gatekeeper::permissionOf(const Account& account) {
    if (!access_.empty()) return access_.find(account);
    return account.outside ? Permission::None : doorway_.defaultPermission(account);
}

bool Gatekeeper::needsApproval(const Visitor& visitor) {
    if (approval_ == Approval::Never || permits(visitor.permission, Permission::SkipApproval)) return false;
    return approval_ == Approval::Always || doorway_.someoneLoggedOn();
}

bool Gatekeeper::approve(const Visitor& visitor) {
    std::string cause = "The person at the computer did not accept.";
    try {
        if (!needsApproval(visitor)) return true;
        if (doorway_.askPerson(visitor.account, visitor.address, approvalTime_)) return true;
    } catch (const std::exception& error) {
        cause = error.what();
    }
    log_.add({Activity::Refused, visitor.address, visitor.account.name, cause});
    return false;
}

}  // namespace solidvnc::server
