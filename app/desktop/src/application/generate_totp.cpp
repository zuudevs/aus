#include <aus/desktop/application/generate_totp.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

#include <sodium.h>
#include <totp.hpp>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kMaxSecretLength = kMaxRawKeySize;
constexpr std::uint32_t kMinDigits     = kMinOTPDigits;
constexpr std::uint32_t kMaxDigits     = kMaxOTPDigits;

struct TotpSlotGuard {
    TOTPSlot slot{};

    TotpSlotGuard()                                 = default;
    TotpSlotGuard(const TotpSlotGuard &)            = delete;
    TotpSlotGuard &operator=(const TotpSlotGuard &) = delete;

    ~TotpSlotGuard() noexcept { sodium_memzero(&slot, sizeof(slot)); }
};

TotpCode invoke(
    TOTPSlot &slot,
    std::size_t secret_length,
    std::uint64_t unix_time,
    const domain::TotpSettings &settings
) {
    switch (settings.algorithm) {
    case domain::TotpAlgorithm::Sha1:
        ProcessTOTP_SHA1(
            &slot,
            secret_length,
            unix_time,
            settings.period_seconds,
            settings.digits
        );
        break;
    case domain::TotpAlgorithm::Sha256:
        ProcessTOTP_SHA256(
            &slot,
            secret_length,
            unix_time,
            settings.period_seconds,
            settings.digits
        );
        break;
    case domain::TotpAlgorithm::Sha512:
        ProcessTOTP_SHA512(
            &slot,
            secret_length,
            unix_time,
            settings.period_seconds,
            settings.digits
        );
        break;
    }

    TotpCode result{};
    result.status =
        static_cast<TotpStatus>(static_cast<unsigned char>(slot.status));
    if (!result.ok()) {
        return result;
    }

    result.otp.assign(
        reinterpret_cast<const char *>(slot.otp_out),
        settings.digits
    );
    return result;
}

} // namespace

TotpCode generate_totp(
    std::span<const unsigned char> secret,
    std::uint64_t unix_time,
    const domain::TotpSettings &settings
) {
    if (secret.empty() || secret.size() > kMaxSecretLength) {
        TotpCode result{};
        result.status = TotpStatus::InvalidSecretLength;
        return result;
    }

    if (!domain::is_valid_algorithm(settings.algorithm) ||
        settings.period_seconds == 0 || settings.digits < kMinDigits ||
        settings.digits > kMaxDigits) {
        TotpCode result{};
        result.status = TotpStatus::InvalidParameter;
        return result;
    }

    TotpSlotGuard slot;
    std::copy(secret.begin(), secret.end(), slot.slot.raw_secret);

    return invoke(slot.slot, secret.size(), unix_time, settings);
}

} // namespace aus::desktop::application
