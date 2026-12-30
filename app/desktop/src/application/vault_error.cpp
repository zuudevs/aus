#include <aus/desktop/application/vault_error.hpp>

namespace aus::desktop::application {

const char *vault_error_code_name(VaultErrorCode code) noexcept {
    switch (code) {
    case VaultErrorCode::InvalidArgument:      return "InvalidArgument";
    case VaultErrorCode::VaultAlreadyExists:   return "VaultAlreadyExists";
    case VaultErrorCode::VaultNotFound:        return "VaultNotFound";
    case VaultErrorCode::IoError:              return "IoError";
    case VaultErrorCode::InvalidFormat:        return "InvalidFormat";
    case VaultErrorCode::UnsupportedVersion:   return "UnsupportedVersion";
    case VaultErrorCode::InvalidKdfParameters: return "InvalidKdfParameters";
    case VaultErrorCode::AuthenticationFailed: return "AuthenticationFailed";
    case VaultErrorCode::SerializationError:   return "SerializationError";
    case VaultErrorCode::CryptoFailure:        return "CryptoFailure";
    case VaultErrorCode::Locked:               return "Locked";
    case VaultErrorCode::AccountNotFound:      return "AccountNotFound";
    case VaultErrorCode::InvalidBase32:        return "InvalidBase32";
    case VaultErrorCode::InvalidAccountField:  return "InvalidAccountField";
    }
    return "Unknown";
}

} // namespace aus::desktop::application
