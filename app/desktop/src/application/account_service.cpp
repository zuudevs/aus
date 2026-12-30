#include <aus/desktop/application/account_service.hpp>

#include <aus/desktop/application/base32.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sodium.h>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kMaxTextBytes   = 4096;
constexpr std::uint32_t kMinDigits    = 6;
constexpr std::uint32_t kMaxDigits    = 8;
constexpr std::size_t kAccountIdBytes = 16;
constexpr std::size_t kMaxIdAttempts  = 8;

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

VaultError locked_error() {
    return make_error(VaultErrorCode::Locked, "Vault is locked.");
}

bool is_ascii_whitespace(unsigned char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' ||
           character == '\n' || character == '\v' || character == '\f';
}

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

VaultResult<void> validate_settings(const domain::TotpSettings &settings) {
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

VaultError base32_error(const Base32Error &error) {
    return make_error(VaultErrorCode::InvalidBase32, error.message);
}

VaultResult<domain::SecureBytes> decode_secret(std::string_view encoded) {
    auto decoded = decode_base32_secret(encoded);
    if (!decoded) {
        return std::unexpected(base32_error(decoded.error()));
    }
    return std::move(*decoded);
}

std::optional<std::size_t>
find_account_index(const domain::VaultData &data, std::string_view id) {
    for (std::size_t index = 0; index < data.accounts.size(); ++index) {
        if (data.accounts[index].id == id) {
            return index;
        }
    }
    return std::nullopt;
}

VaultResult<std::string> generate_account_id() {
    if (sodium_init() < 0) {
        return std::unexpected(make_error(
            VaultErrorCode::CryptoFailure,
            "Failed to initialize secure randomness."
        ));
    }

    std::array<unsigned char, kAccountIdBytes> raw{};
    randombytes_buf(raw.data(), raw.size());

    std::array<char, (kAccountIdBytes * 2U) + 1U> hex{};
    sodium_bin2hex(hex.data(), hex.size(), raw.data(), raw.size());
    sodium_memzero(raw.data(), raw.size());

    return std::string(hex.data());
}

char fold_ascii(char character) noexcept {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool contains_ascii_case_insensitive(
    std::string_view haystack,
    std::string_view needle
) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const std::size_t last_start = haystack.size() - needle.size();
    for (std::size_t start = 0; start <= last_start; ++start) {
        bool matches = true;
        for (std::size_t offset = 0; offset < needle.size(); ++offset) {
            if (fold_ascii(haystack[start + offset]) !=
                fold_ascii(needle[offset])) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

std::string_view trim_whitespace(std::string_view text) noexcept {
    std::size_t begin = 0;
    while (begin < text.size() &&
           is_ascii_whitespace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin &&
           is_ascii_whitespace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return text.substr(begin, end - begin);
}

} // namespace

AccountService::AccountService(VaultService &vault) noexcept
    : vault_{vault} {}

VaultResult<std::string>
AccountService::add_account(const AccountInput &input) {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }

    auto issuer_check = validate_account_text("Issuer", input.issuer);
    if (!issuer_check) {
        return std::unexpected(issuer_check.error());
    }
    auto label_check = validate_account_text("Label", input.label);
    if (!label_check) {
        return std::unexpected(label_check.error());
    }
    auto settings_check = validate_settings(input.settings);
    if (!settings_check) {
        return std::unexpected(settings_check.error());
    }
    auto secret = decode_secret(input.secret_base32);
    if (!secret) {
        return std::unexpected(secret.error());
    }

    const domain::VaultData &current = *vault_.data();
    std::string id;
    for (std::size_t attempt = 0; attempt < kMaxIdAttempts; ++attempt) {
        auto candidate = generate_account_id();
        if (!candidate) {
            return std::unexpected(candidate.error());
        }
        if (!find_account_index(current, *candidate).has_value()) {
            id = std::move(*candidate);
            break;
        }
    }
    if (id.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::CryptoFailure,
            "Failed to generate a unique account identifier."
        ));
    }

    domain::VaultData next = domain::clone_vault_data(current);
    domain::TotpAccount account;
    account.id       = id;
    account.issuer   = input.issuer;
    account.label    = input.label;
    account.settings = input.settings;
    account.secret   = std::move(*secret);
    next.accounts.push_back(std::move(account));

    auto committed = vault_.commit(std::move(next));
    if (!committed) {
        return std::unexpected(committed.error());
    }
    return id;
}

VaultResult<void> AccountService::update_account(
    std::string_view id,
    const AccountUpdate &update
) {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }
    if (!find_account_index(*vault_.data(), id).has_value()) {
        return std::unexpected(make_error(
            VaultErrorCode::AccountNotFound,
            "Account was not found."
        ));
    }

    auto issuer_check = validate_account_text("Issuer", update.issuer);
    if (!issuer_check) {
        return std::unexpected(issuer_check.error());
    }
    auto label_check = validate_account_text("Label", update.label);
    if (!label_check) {
        return std::unexpected(label_check.error());
    }
    auto settings_check = validate_settings(update.settings);
    if (!settings_check) {
        return std::unexpected(settings_check.error());
    }

    std::optional<domain::SecureBytes> replacement_secret;
    if (update.secret_base32.has_value()) {
        auto decoded = decode_secret(*update.secret_base32);
        if (!decoded) {
            return std::unexpected(decoded.error());
        }
        replacement_secret = std::move(*decoded);
    }

    domain::VaultData next = domain::clone_vault_data(*vault_.data());
    auto account_index     = find_account_index(next, id);
    if (!account_index.has_value()) {
        return std::unexpected(make_error(
            VaultErrorCode::AccountNotFound,
            "Account was not found."
        ));
    }
    auto &account    = next.accounts[*account_index];
    account.issuer   = update.issuer;
    account.label    = update.label;
    account.settings = update.settings;
    if (replacement_secret.has_value()) {
        account.secret = std::move(*replacement_secret);
    }

    auto committed = vault_.commit(std::move(next));
    if (!committed) {
        return std::unexpected(committed.error());
    }
    return {};
}

VaultResult<void> AccountService::delete_account(std::string_view id) {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }
    if (!find_account_index(*vault_.data(), id).has_value()) {
        return std::unexpected(make_error(
            VaultErrorCode::AccountNotFound,
            "Account was not found."
        ));
    }

    domain::VaultData next = domain::clone_vault_data(*vault_.data());
    auto account_index     = find_account_index(next, id);
    if (!account_index.has_value()) {
        return std::unexpected(make_error(
            VaultErrorCode::AccountNotFound,
            "Account was not found."
        ));
    }
    next.accounts.erase(
        next.accounts.begin() + static_cast<std::ptrdiff_t>(*account_index)
    );

    auto committed = vault_.commit(std::move(next));
    if (!committed) {
        return std::unexpected(committed.error());
    }
    return {};
}

VaultResult<std::vector<AccountSummary>>
AccountService::search_accounts(std::string_view query) const {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }

    const std::string_view trimmed = trim_whitespace(query);
    std::vector<AccountSummary> results;
    for (const auto &account : vault_.data()->accounts) {
        if (!trimmed.empty() &&
            !contains_ascii_case_insensitive(account.issuer, trimmed) &&
            !contains_ascii_case_insensitive(account.label, trimmed)) {
            continue;
        }
        results.push_back(
            AccountSummary{
                account.id,
                account.issuer,
                account.label,
                account.settings,
            }
        );
    }
    return results;
}

} // namespace aus::desktop::application
