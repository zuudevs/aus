#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/secure_bytes.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace aus::desktop::application {

inline constexpr std::size_t kVaultSaltBytes    = 16;
inline constexpr std::size_t kVaultNonceBytes   = 24;
inline constexpr std::size_t kVaultKeyBytes     = 32;
inline constexpr std::size_t kMaxContainerBytes = 64ULL * 1024ULL * 1024ULL;

enum class ContainerKind : std::uint8_t {
    Vault  = 0,
    Backup = 1,
};

struct KdfParameters {
    std::uint64_t opslimit{0};
    std::uint64_t memlimit{0};

    friend bool
    operator==(const KdfParameters &, const KdfParameters &) = default;
};

[[nodiscard]] KdfParameters default_kdf_parameters() noexcept;
[[nodiscard]] bool kdf_parameters_in_range(KdfParameters params) noexcept;

struct VaultKeyMaterial {
    domain::SecureBytes key;
    std::array<std::uint8_t, kVaultSaltBytes> salt{};
    KdfParameters kdf{};
};

struct OpenedContainer {
    domain::SecureBytes plaintext;
    VaultKeyMaterial material;
};

[[nodiscard]] VaultResult<domain::SecureBytes> derive_key(
    std::string_view password,
    std::span<const std::uint8_t> salt,
    KdfParameters params
);

[[nodiscard]] VaultResult<VaultKeyMaterial> create_key_material(
    std::string_view password,
    KdfParameters params = default_kdf_parameters()
);

[[nodiscard]] VaultResult<std::vector<std::uint8_t>> seal_container(
    ContainerKind kind,
    std::span<const std::uint8_t> plaintext,
    const VaultKeyMaterial &material
);

[[nodiscard]] VaultResult<OpenedContainer> open_container(
    ContainerKind kind,
    std::span<const std::uint8_t> container,
    std::string_view password
);

} // namespace aus::desktop::application
