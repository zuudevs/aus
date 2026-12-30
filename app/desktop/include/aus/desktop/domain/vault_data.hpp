#pragma once

#include <aus/desktop/domain/totp_account.hpp>

#include <cstdint>
#include <vector>

namespace aus::desktop::domain {

inline constexpr std::uint32_t kDefaultAutoLockSeconds = 300;

struct VaultSettings {
    std::uint32_t auto_lock_seconds{kDefaultAutoLockSeconds};
};

struct VaultData {
    std::vector<TotpAccount> accounts;
    VaultSettings settings{};
};

} // namespace aus::desktop::domain
