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

/// Explicit deep copies for transactional updates; each secret is duplicated
/// into a new SecureBytes buffer and wiped with its owner.
[[nodiscard]] TotpAccount clone_account(const TotpAccount &account);
[[nodiscard]] VaultData clone_vault_data(const VaultData &data);

} // namespace aus::desktop::domain
