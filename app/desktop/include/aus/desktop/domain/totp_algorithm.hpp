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
};

} // namespace aus::desktop::domain
