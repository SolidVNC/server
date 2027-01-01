// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The accounts of Windows NT 4.0 and later, also from a domain.
#include "accounts_windows.h"

#include "control/pipe_windows.h"
#include "solidvnc/base/unicode.h"

#include <memory>

namespace solidvnc::server {
namespace {

/**
 * Read data from an access token.
 * @param token  The token.
 * @param type   The type of the data.
 */
std::vector<BYTE> tokenData(HANDLE token, TOKEN_INFORMATION_CLASS type) {
    DWORD size = 0;
    GetTokenInformation(token, type, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    if (!GetTokenInformation(token, type, data.data(), size, &size)) throw windowsError("GetTokenInformation");
    return data;
}

/**
 * Get a function for accounts. Windows 95 has only empty versions of them.
 * @param name  The name of the function.
 */
template <typename Function>
Function* accountFunction(const char* name) {
    auto* function = findFunction<Function>("advapi32.dll", name);
    if (!function) throw NotAvailable(std::string("This Windows does not have ") + name + ".");
    return function;
}

/**
 * Get the name of a user or a group.
 *
 * A name from a domain is "DOMAIN\\name". Thus a user of a domain does not get
 * the permissions of a local user with the same name.
 * @param sid  The number of the user or the group.
 * @return The name, or an empty text.
 */
std::string nameOf(PSID sid) {
    wchar_t name[256];
    wchar_t domain[256];
    DWORD nameSize = 256;
    DWORD domainSize = 256;
    SID_NAME_USE use;
    static auto* const lookUp = accountFunction<decltype(LookupAccountSidW)>("LookupAccountSidW");
    if (!lookUp(nullptr, sid, name, &nameSize, domain, &domainSize, &use)) return {};
    const std::wstring owner(domain, domainSize);
    // Windows translates the domain name of its own groups, thus look at the number.
    const bool builtIn = use == SidTypeWellKnownGroup || (*GetSidSubAuthorityCount(sid) > 0 &&
                                                         *GetSidSubAuthority(sid, 0) == SECURITY_BUILTIN_DOMAIN_RID);
    const std::string plain = wideToUtf8(std::wstring(name, nameSize));
    return builtIn || owner.empty() || owner == localDomain() ? plain : wideToUtf8(owner) + "\\" + plain;
}

/**
 * Tell if a user is the guest account. If it is on, Windows can use it for
 * each user name that does not exist.
 * @param sid  The number of the user.
 */
bool isGuest(PSID sid) {
    const DWORD parts = *GetSidSubAuthorityCount(sid);
    return parts > 0 && *GetSidSubAuthority(sid, parts - 1) == DOMAIN_USER_RID_GUEST;
}

/**
 * Tell if a group is the administrators of this computer. Its name is a translation, thus look at the number.
 * @param sid  The number of the group.
 */
bool isAdministrators(PSID sid) {
    return *GetSidSubAuthorityCount(sid) == 2 && *GetSidSubAuthority(sid, 0) == SECURITY_BUILTIN_DOMAIN_RID &&
           *GetSidSubAuthority(sid, 1) == DOMAIN_ALIAS_RID_ADMINS;
}

/** Tell if this is Windows 95, 98 or ME. */
bool hasNoAccounts() { return (GetVersion() & 0x80000000) != 0; }

}  // namespace

std::wstring localDomain() {
    char name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = sizeof(name);
    return GetComputerNameA(name, &size) ? systemToWide(std::string(name, size)) : std::wstring();
}

std::optional<Account> accountOf(HANDLE token) {
    const auto userData = tokenData(token, TokenUser);
    const PSID user = reinterpret_cast<const TOKEN_USER*>(userData.data())->User.Sid;
    if (isGuest(user)) return std::nullopt;
    Account account{nameOf(user), {}, false};
    const auto groupData = tokenData(token, TokenGroups);
    const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(groupData.data());
    for (DWORD i = 0; i < groups->GroupCount; ++i) {
        if (isAdministrators(groups->Groups[i].Sid)) account.administrator = true;
        const std::string name = nameOf(groups->Groups[i].Sid);
        if (!name.empty()) account.groups.push_back(name);
    }
    return account;
}

std::optional<Account> signIn(const SignInRequest& request) {
    if (hasNoAccounts()) throw NotAvailable("This Windows has no accounts with passwords.");
    const auto usable = [](const std::string& text) { return !text.empty() && text.find('\0') == text.npos; };
    if (!usable(request.user) || !usable(request.password)) return std::nullopt;

    std::wstring user = utf8ToWide(request.user);
    std::wstring domain = L".";
    if (const auto slash = user.find(L'\\'); slash != user.npos) {
        domain = user.substr(0, slash);
        user.erase(0, slash + 1);
    } else if (user.find(L'@') != user.npos) {
        domain.clear();
    }
    std::wstring password = utf8ToWide(request.password);
    auto* const logon = accountFunction<decltype(LogonUserW)>("LogonUserW");
    HANDLE token = nullptr;
    const BOOL correct = logon(user.c_str(), domain.empty() ? nullptr : domain.c_str(), password.c_str(),
                               LOGON32_LOGON_NETWORK, LOGON32_PROVIDER_DEFAULT, &token);
    SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    if (!correct) return std::nullopt;
    return accountOf(Handle(token).get());
}

std::optional<Account> ticketAccount(const std::string&, void* token) {
    // This is the same account as with a password, with the same groups.
    return token ? accountOf(token) : std::nullopt;
}

Account currentAccount() {
    HANDLE token = nullptr;
    if (hasNoAccounts() || !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    const Handle owner(token);
    return accountOf(token).value_or(Account{});
}

}  // namespace solidvnc::server
