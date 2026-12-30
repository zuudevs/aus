#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/secure_bytes.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <cstdint>
#include <span>

namespace aus::desktop::application {

inline constexpr std::uint32_t kVaultPayloadVersion = 1;

[[nodiscard]] VaultResult<domain::SecureBytes>
serialize_vault_data(const domain::VaultData &data);

[[nodiscard]] VaultResult<domain::VaultData>
deserialize_vault_data(std::span<const std::uint8_t> payload);

} // namespace aus::desktop::application
