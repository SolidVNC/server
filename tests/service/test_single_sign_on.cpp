// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <psa/crypto.h>

#include <array>
#include <chrono>

#include "service/accounts.h"
#include "service/gatekeeper.h"
#include "service/single_sign_on.h"
#include "solidvnc/base/text.h"

using namespace solidvnc::server;
using solidvnc::SignInBinding;
using solidvnc::TokenType;
using solidvnc::toBase64Url;

namespace {

const SignInBinding kBinding{1, 2, 3};

/**
 * Get the bytes of a text.
 * @param text  The text.
 */
std::span<const std::uint8_t> bytesOf(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/** An account service in memory. It signs the tokens of its users. */
class AccountService final : public solidvnc::sso::HttpClient {
public:
    AccountService() {
        REQUIRE(psa_crypto_init() == PSA_SUCCESS);
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
        psa_set_key_bits(&attributes, 256);
        psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
        REQUIRE(psa_generate_key(&attributes, &key_) == PSA_SUCCESS);
    }
    ~AccountService() override { psa_destroy_key(key_); }

    solidvnc::sso::HttpResponse send(const std::string& url, const std::string&) override {
        if (url == "https://id.test/.well-known/openid-configuration") {
            return {200, R"({"issuer": "https://id.test", "jwks_uri": "https://id.test/keys",
                "token_endpoint": "https://id.test/token", "authorization_endpoint": "https://id.test/auth"})"};
        }
        std::array<std::uint8_t, 65> point{};
        std::size_t size = 0;
        REQUIRE(psa_export_public_key(key_, point.data(), point.size(), &size) == PSA_SUCCESS);
        return {200, R"({"keys": [{"kty": "EC", "crv": "P-256", "kid": "one", "use": "sig", "x": ")" +
                         toBase64Url(std::span(point).subspan(1, 32)) + R"(", "y": ")" +
                         toBase64Url(std::span(point).subspan(33)) + "\"}]}"};
    }

    /**
     * Make a token for the program "solidvnc".
     * @param values  The JSON text of more values, for example the user.
     */
    std::string token(const std::string& values) const {
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const std::string claims = R"({"iss": "https://id.test", "aud": "solidvnc", "iat": )" + std::to_string(now) +
                                   ", \"exp\": " + std::to_string(now + 300) + ", \"nonce\": \"" +
                                   solidvnc::nonceText(kBinding) + "\", " + values + "}";
        const std::string text = toBase64Url(bytesOf(R"({"alg": "ES256", "kid": "one"})")) + "." + toBase64Url(bytesOf(claims));
        std::array<std::uint8_t, 64> signature{};
        std::size_t size = 0;
        REQUIRE(psa_sign_message(key_, PSA_ALG_ECDSA(PSA_ALG_SHA_256), bytesOf(text).data(), text.size(),
                                 signature.data(), signature.size(), &size) == PSA_SUCCESS);
        return text + "." + toBase64Url(signature);
    }

private:
    psa_key_id_t key_ = PSA_KEY_ID_NULL;
};

/** A computer where each account gets all permissions if the settings have no list. */
class OpenDoorway : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest&) override { return std::nullopt; }
    Permission defaultPermission(const Account&) override { return Permission::Administrator; }
    bool someoneLoggedOn() override { return false; }
    bool askPerson(const Account&, const std::string&, std::chrono::seconds) override { return false; }
};

/** A server with an account service. */
struct Fixture {
    /** @param permissions  The setting "permissions". */
    explicit Fixture(const std::string& permissions)
        : settings(settingsWith(permissions)),
          log([this](std::string_view line) { text += std::string(line) + "\n"; }),
          gate(settings, doorway, log) {
        auto http = std::make_unique<AccountService>();
        service = http.get();
        signOn = std::make_unique<SingleSignOn>(settings, std::move(http));
    }

    /**
     * Get the settings of the server.
     * @param permissions  The setting "permissions".
     */
    static ServerSettings settingsWith(const std::string& permissions) {
        ServerSettings settings;
        settings.openIdIssuer = "https://id.test";
        settings.openIdClient = "solidvnc";
        settings.permissions = permissions;
        return settings;
    }

    /**
     * Sign in with a token.
     * @param token    The token.
     * @param binding  The connection.
     */
    std::optional<Visitor> signIn(const std::string& token, const SignInBinding& binding = kBinding) {
        return gate.signIn("10.0.0.1", [&] { return signOn->check(TokenType::OpenIdConnect, bytesOf(token), binding, {}); });
    }

    const ServerSettings settings;
    std::string text;
    OpenDoorway doorway;
    ActivityLog log;
    Gatekeeper gate;
    AccountService* service = nullptr;
    std::unique_ptr<SingleSignOn> signOn;
};

constexpr const char* kAlice = R"("sub": "Ab1", "email": "alice@id.test", "email_verified": true, "groups": ["support"])";

}  // namespace

TEST_CASE("a user of an account service needs an entry with the number of the user") {
    Fixture f("openid:Ab1:view+keyboard");
    REQUIRE(f.signOn->methods().size() == 1);
    const auto visitor = f.signIn(f.service->token(kAlice));
    REQUIRE(visitor);
    CHECK(visitor->permission == (Permission::View | Permission::Keyboard));
    CHECK(visitor->account.name == "openid:Ab1");
    CHECK(visitor->account.shownName() == "alice@id.test");
    CHECK_FALSE(f.signIn(f.service->token(R"("sub": "aB1")")));
    CHECK_FALSE(f.signIn(f.service->token(kAlice), {1, 2, 4}));
    CHECK_FALSE(f.signIn("no token"));
}

TEST_CASE("a group of an account service gives permissions") {
    Fixture f("@openid:support:view");
    CHECK(f.signIn(f.service->token(kAlice)));
    CHECK_FALSE(f.signIn(f.service->token(R"("sub": "Cd2", "groups": ["other"])")));
}

TEST_CASE("the entries for the accounts of the computer are not for an account service") {
    std::string permissions;
    SUBCASE("no list of users") {}
    SUBCASE("all users") { permissions = "*:admin"; }
    SUBCASE("the address, a local group and a local user") { permissions = "alice@id.test:admin, @support:admin, Ab1:admin"; }
    Fixture f(permissions);
    CHECK_FALSE(f.signIn(f.service->token(kAlice)));
    // The administrator finds the name for the entry in the log.
    CHECK(f.text.find("user=\"openid:Ab1\"") != f.text.npos);
    CHECK(f.text.find("alice@id.test") != f.text.npos);
}

TEST_CASE("an address that the account service did not examine is not shown") {
    Fixture f("openid:Ab1:view");
    const auto visitor = f.signIn(f.service->token(R"("sub": "Ab1", "email": "chief@id.test", "email_verified": false)"));
    REQUIRE(visitor);
    CHECK(visitor->account.shownName() == "openid:Ab1");
}

TEST_CASE("the server tells which single sign-on method it cannot use") {
    ServerSettings settings;
    CHECK(SingleSignOn(settings).methods().empty());
    CHECK(SingleSignOn(settings).problems().empty());
    settings.openIdIssuer = "https://id.test";
    CHECK(SingleSignOn(settings).problems().size() == 1);
    settings.password = false;
    CHECK_THROWS_AS(SingleSignOn{settings}, SettingError);
    CHECK_THROWS_AS(setSetting(settings, "openid-issuer", "http://id.test"), SettingError);
}
