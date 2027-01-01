// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>

#include "access_list.h"
#include "accounts.h"
#include "activity_log.h"
#include "address_rules.h"
#include "second_factor.h"
#include "settings.h"
#include "sign_in_guard.h"

namespace solidvnc::server {

/** The parts of the computer that the gatekeeper asks. User mode and service mode have different ones. */
class Doorway {
public:
    virtual ~Doorway() = default;

    /**
     * Examine a user name and a password.
     * @param request  The data from the client.
     * @return The user, or nothing if the sign-in is not correct.
     */
    virtual std::optional<Account> signIn(const SignInRequest& request) = 0;

    /**
     * Get the permissions of a user if the settings have no list of users.
     * @param account  The user.
     */
    virtual Permission defaultPermission(const Account& account) = 0;

    /** Tell if a person is logged on at the computer. */
    virtual bool someoneLoggedOn() = 0;

    /**
     * Ask the person at the computer to accept a connection.
     * @param account  The user that wants to connect.
     * @param address  The address of the client.
     * @param timeout  The maximum time to wait.
     * @return True only if the person accepted.
     */
    virtual bool askPerson(const Account& account, const std::string& address, std::chrono::seconds timeout) = 0;

    /**
     * Use the sign-in of a connected user for the logon screen or the lock screen.
     * @param request  The correct sign-in. The function must not keep the password after its work.
     * @param account  The user.
     */
    virtual void passSignIn(const SignInRequest& request, const Account& account) {
        static_cast<void>(request);
        static_cast<void>(account);
    }
};

/** A user that the server accepted. */
struct Visitor {
    Account account;
    std::string address;
    Permission permission = Permission::None;
};

/**
 * Decides who can connect.
 *
 * Call permitsAddress() before the encryption starts, then signIn(), then
 * approve(). Each function writes a refusal to the activity log. The client
 * must get the same answer for each refusal of signIn(), so that a stranger
 * cannot find the names of users. All threads can use an object of this class.
 */
class Gatekeeper {
public:
    /**
     * Read the access rules.
     * @param settings  The settings.
     * @param doorway   The computer. It must exist longer than this object.
     * @param log       The activity log. It must exist longer than this object.
     * @throws SettingError  The access rules or the settings of the second factor are not correct.
     */
    Gatekeeper(const ServerSettings& settings, Doorway& doorway, ActivityLog& log);

    /**
     * Tell if an address can connect.
     * @param address  The address of the client.
     */
    bool permitsAddress(const std::string& address);

    /**
     * Examine a sign-in, and find the permissions of the user.
     * @param request  The data from the client.
     * @return The user, or nothing to refuse.
     */
    std::optional<Visitor> signIn(const SignInRequest& request);

    /**
     * Examine a single sign-on, and find the permissions of the user. The account service can ask for a second factor,
     * thus this function does not.
     * @param address  The address of the client.
     * @param check    Examines the token. It gives the user, or an exception if the token is not correct.
     * @return The user, or nothing to refuse.
     */
    std::optional<Visitor> signIn(const std::string& address, const std::function<std::optional<Account>()>& check);

    /**
     * Ask the person at the computer, if the settings say so.
     * @param visitor  The user that wants to connect.
     * @return False to refuse.
     */
    bool approve(const Visitor& visitor);

    /** Stop the functions that wait for a second factor. */
    void stop();

private:
    /**
     * Examine a sign-in of each type.
     * @param address  The address of the client.
     * @param user     The user name from the client, or an empty text before the server knows it.
     * @param check    Finds the account.
     * @param confirm  Examines a user that has a permission. An exception refuses the user.
     */
    std::optional<Visitor> admit(const std::string& address, const std::string& user,
                                 const std::function<std::optional<Account>()>& check,
                                 const std::function<void(const Account&)>& confirm);

    /**
     * Find the permissions of a user.
     * @param account  The user.
     */
    Permission permissionOf(const Account& account);

    /** Tell if the person at the computer must accept this user. */
    bool needsApproval(const Visitor& visitor);

    AddressRules addresses_;
    AccessList access_;
    Approval approval_;
    std::chrono::seconds approvalTime_;
    Doorway& doorway_;
    ActivityLog& log_;
    SignInGuard guard_;
    const std::unique_ptr<SecondFactor> secondFactor_;  ///< Null if the password is sufficient.
};

}  // namespace solidvnc::server
