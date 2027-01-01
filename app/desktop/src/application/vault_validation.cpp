#include "vault_validation.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace aus::desktop::application::detail {

namespace {

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

bool is_ascii_whitespace(unsigned char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' ||
           character == '\n' || character == '\v' || character == '\f';
}

} // namespace

bool is_valid_utf8(std::string_view text) noexcept {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first <= 0x7FU) {
            ++index;
            continue;
        }

        std::size_t extra_bytes  = 0;
        std::uint32_t code_point = 0;
        if ((first & 0xE0U) == 0xC0U) {
            extra_bytes = 1;
            code_point  = first & 0x1FU;
        } else if ((first & 0xF0U) == 0xE0U) {
            extra_bytes = 2;
            code_point  = first & 0x0FU;
        } else if ((first & 0xF8U) == 0xF0U) {
            extra_bytes = 3;
            code_point  = first & 0x07U;
        } else {
            return false;
        }

        if (index + extra_bytes >= text.size()) {
            return false;
        }
        for (std::size_t offset = 1; offset <= extra_bytes; ++offset) {
            const auto continuation =
                static_cast<unsigned char>(text[index + offset]);
            if ((continuation & 0xC0U) != 0x80U) {
                return false;
            }
            code_point = (code_point << 6U) | (continuation & 0x3FU);
        }

        if ((extra_bytes == 1 && code_point < 0x80U) ||
            (extra_bytes == 2 && code_point < 0x800U) ||
            (extra_bytes == 3 && code_point < 0x10000U) ||
            code_point > 0x10FFFFU ||
            (code_point >= 0xD800U && code_point <= 0xDFFFU)) {
            return false;
        }
        index += extra_bytes + 1U;
    }
    return true;
}

VaultResult<void>
validate_account_text(const char *field_name, const std::string &value) {
    if (value.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            std::string(field_name) + " is required."
        ));
    }
    if (value.size() > kMaxTextBytes) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            std::string(field_name) + " is too long (maximum " +
                std::to_string(kMaxTextBytes) + " bytes)."
        ));
    }
    bool only_whitespace = true;
    for (const char raw_character : value) {
        const auto character = static_cast<unsigned char>(raw_character);
        if (character < 0x20U || character == 0x7FU) {
            return std::unexpected(make_error(
                VaultErrorCode::InvalidAccountField,
                std::string(field_name) +
                    " must not contain control characters."
            ));
        }
        if (!is_ascii_whitespace(character)) {
            only_whitespace = false;
        }
    }
    if (only_whitespace) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            std::string(field_name) + " must not be blank."
        ));
    }
    if (!is_valid_utf8(value)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            std::string(field_name) + " must be valid UTF-8 text."
        ));
    }
    return {};
}

VaultResult<void> validate_totp_settings(const domain::TotpSettings &settings) {
    if (!domain::is_valid_algorithm(settings.algorithm)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            "Unsupported TOTP algorithm. Use SHA-1, SHA-256, or SHA-512."
        ));
    }
    if (settings.digits < kMinDigits || settings.digits > kMaxDigits) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            "Digits must be between 6 and 8."
        ));
    }
    if (settings.period_seconds == 0) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            "Period must be at least 1 second."
        ));
    }
    return {};
}

VaultResult<void> validate_vault_data(const domain::VaultData &data) {
    if (data.settings.auto_lock_seconds > kMaxAutoLockSeconds) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            "Auto-lock timeout is out of range."
        ));
    }
    if (data.accounts.size() > kMaxAccounts) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidAccountField,
            "Vault has too many accounts."
        ));
    }

    std::unordered_set<std::string_view> account_ids;
    account_ids.reserve(data.accounts.size());
    for (const auto &account : data.accounts) {
        auto id_check = validate_account_text("Account ID", account.id);
        if (!id_check) {
            return std::unexpected(id_check.error());
        }
        auto issuer_check = validate_account_text("Issuer", account.issuer);
        if (!issuer_check) {
            return std::unexpected(issuer_check.error());
        }
        auto label_check = validate_account_text("Label", account.label);
        if (!label_check) {
            return std::unexpected(label_check.error());
        }
        if (!domain::is_valid_category(account.category)) {
            return std::unexpected(make_error(
                VaultErrorCode::InvalidAccountField,
                "Account category is invalid."
            ));
        }
        auto settings_check = validate_totp_settings(account.settings);
        if (!settings_check) {
            return std::unexpected(settings_check.error());
        }
        if (account.secret.empty() || account.secret.size() > kMaxSecretBytes) {
            return std::unexpected(make_error(
                VaultErrorCode::InvalidAccountField,
                "Account secret length is invalid."
            ));
        }
        if (!account_ids.insert(account.id).second) {
            return std::unexpected(make_error(
                VaultErrorCode::InvalidAccountField,
                "Account identifiers must be unique."
            ));
        }
    }
    return {};
}

} // namespace aus::desktop::application::detail
