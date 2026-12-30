#pragma once

#include <cstdint>

namespace aus::desktop::domain {

enum class TotpAlgorithm : std::uint8_t {
    Sha1,
    Sha256,
    Sha512,
};

struct TotpSettings {
    TotpAlgorithm algorithm{TotpAlgorithm::Sha1};
    std::uint32_t period_seconds{30};
    std::uint32_t digits{6};

    friend bool
    operator==(const TotpSettings &, const TotpSettings &) = default;
};

[[nodiscard]] constexpr bool
is_valid_algorithm(TotpAlgorithm algorithm) noexcept {
    switch (algorithm) {
    case TotpAlgorithm::Sha1:
    case TotpAlgorithm::Sha256:
    case TotpAlgorithm::Sha512: return true;
    }
    return false;
}

} // namespace aus::desktop::domain
