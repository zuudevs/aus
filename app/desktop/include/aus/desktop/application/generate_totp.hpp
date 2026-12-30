#pragma once

#include <aus/desktop/domain/totp_algorithm.hpp>

#include <cstdint>
#include <span>
#include <string>

namespace aus::desktop::application {

enum class TotpStatus : std::uint8_t {
    Ok                  = 0,
    InvalidSecretLength = 1,
    InvalidParameter    = 2,
};

struct TotpCode {
    std::string otp;
    std::string base32;
    TotpStatus status{TotpStatus::InvalidParameter};

    [[nodiscard]] bool ok() const noexcept { return status == TotpStatus::Ok; }
};

[[nodiscard]] TotpCode generate_totp(
    std::span<const unsigned char> secret,
    std::uint64_t unix_time,
    const domain::TotpSettings &settings
);

} // namespace aus::desktop::application
