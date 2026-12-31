// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "gatekeeper.h"

namespace solidvnc::server {

Gatekeeper::Gatekeeper(const ServerSettings& settings, Doorway& doorway, ActivityLog& log)
    : addresses_(settings.addresses),
      access_(settings.permissions),
      approval_(settings.approval),
      approvalTime_(settings.approvalSeconds),
      doorway_(doorway),
      log_(log) {}

bool Gatekeeper::permitsAddress(const std::string& address) {
    if (addresses_.permits(address)) return true;
    log_.add({Activity::Refused, address, {}, "The address rules do not permit this address."});
    return false;
}

std::optional<Visitor> Gatekeeper::signIn(const SignInRequest& request) {
    const auto refuse = [&](Activity activity, const std::string& cause) {
        log_.add({activity, request.address, request.user, cause});
        return std::nullopt;
    };
    if (!guard_.begin(request.address)) return refuse(Activity::Refused, "Too many wrong passwords.");
    std::optional<Account> account;
    try {
        account = doorway_.signIn(request);
    } catch (const std::exception& error) {
        return refuse(Activity::SignInFailed, error.what());
    }
    if (!account) return refuse(Activity::SignInFailed, "The user name or the password is not correct.");
    const Permission permission = access_.empty() ? doorway_.defaultPermission(*account) : access_.find(*account);
    // Without this permission the attempt stays a failure. A client could otherwise
    // use one good account to clear the wait and try the passwords of a different user.
    if (!permits(permission, Permission::View)) return refuse(Activity::Refused, "This user has no permission.");
    guard_.succeeded(request.address);
    return Visitor{*account, request.address, permission};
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
