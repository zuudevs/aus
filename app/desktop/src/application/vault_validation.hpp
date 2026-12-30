#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/totp_algorithm.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace aus::desktop::application::detail {

inline constexpr std::size_t kMaxTextBytes         = 4096;
inline constexpr std::size_t kMaxAccounts          = 10000;
inline constexpr std::size_t kMaxSecretBytes       = 64;
inline constexpr std::uint32_t kMinDigits          = 6;
inline constexpr std::uint32_t kMaxDigits          = 8;
inline constexpr std::uint32_t kMaxAutoLockSeconds = 7U * 24U * 60U * 60U;

[[nodiscard]] bool is_valid_utf8(std::string_view text) noexcept;

[[nodiscard]] VaultResult<void>
validate_account_text(const char *field_name, const std::string &value);

[[nodiscard]] VaultResult<void>
validate_totp_settings(const domain::TotpSettings &settings);

[[nodiscard]] VaultResult<void>
validate_vault_data(const domain::VaultData &data);

} // namespace aus::desktop::application::detail
