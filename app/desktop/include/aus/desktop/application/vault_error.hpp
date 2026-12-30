#pragma once

#include <cstdint>
#include <expected>
#include <string>

namespace aus::desktop::application {

enum class VaultErrorCode : std::uint8_t {
    InvalidArgument,
    VaultAlreadyExists,
    VaultNotFound,
    IoError,
    InvalidFormat,
    UnsupportedVersion,
    InvalidKdfParameters,
    AuthenticationFailed,
    SerializationError,
    CryptoFailure,
    Locked,
    AccountNotFound,
    InvalidBase32,
    InvalidAccountField,
};

struct VaultError {
    VaultErrorCode code{VaultErrorCode::InvalidArgument};
    std::string message;
};

template <typename T> using VaultResult = std::expected<T, VaultError>;

[[nodiscard]] const char *vault_error_code_name(VaultErrorCode code) noexcept;

} // namespace aus::desktop::application
