#include <aus/desktop/application/generate_totp.hpp>
#include <aus/desktop/domain/totp_account.hpp>
#include <aus/desktop/version.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string_view>

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

void run_tests() {
    static_assert(
        AUS_DESKTOP_VERSION == AUS_DESKTOP_VERSION_CHECK(
                                   AUS_DESKTOP_VERSION_MAJOR,
                                   AUS_DESKTOP_VERSION_MINOR,
                                   AUS_DESKTOP_VERSION_PATCH
                               ),
        "desktop version macros must agree"
    );
    static_assert(
        AUS_DESKTOP_VERSION >= AUS_DESKTOP_VERSION_CHECK(0, 1, 0),
        "minimum desktop version"
    );

    const auto sha1_secret = [] {
        constexpr std::string_view secret = "12345678901234567890";
        std::array<unsigned char, secret.size()> bytes{};
        for (std::size_t index = 0; index < secret.size(); ++index) {
            bytes[index] = static_cast<unsigned char>(secret[index]);
        }
        return bytes;
    }();

    aus::desktop::domain::TotpSettings settings{};
    settings.algorithm      = aus::desktop::domain::TotpAlgorithm::Sha1;
    settings.period_seconds = 30;
    settings.digits         = 8;

    const auto result =
        aus::desktop::application::generate_totp(sha1_secret, 59, settings);
    expect(result.ok(), "SHA-1 result status");
    expect(result.otp == "94287082", "SHA-1 RFC 6238 vector");
    expect(result.base32 == "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", "SHA-1 Base32");

    settings.period_seconds = 0;
    const auto invalid_period =
        aus::desktop::application::generate_totp(sha1_secret, 59, settings);
    expect(
        invalid_period.status ==
            aus::desktop::application::TotpStatus::InvalidParameter,
        "zero period is rejected"
    );

    const std::array<unsigned char, 0> empty_secret{};
    const auto invalid_secret =
        aus::desktop::application::generate_totp(empty_secret, 59, settings);
    expect(
        invalid_secret.status ==
            aus::desktop::application::TotpStatus::InvalidSecretLength,
        "empty secret is rejected"
    );

    aus::desktop::domain::TotpAccount account{};
    account.id     = "test-account";
    account.issuer = "Aus";
    account.label  = "test@example.com";
    expect(!account.id.empty(), "account model is usable");
}

} // namespace

int main() {
    try {
        run_tests();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
