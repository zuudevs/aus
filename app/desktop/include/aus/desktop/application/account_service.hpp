#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/totp_account.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aus::desktop::application {

struct AccountInput {
    std::string issuer;
    std::string label;
    domain::AccountCategory category{domain::kDefaultAccountCategory};
    std::string secret_base32;
    domain::TotpSettings settings{};
};

struct AccountUpdate {
    std::string issuer;
    std::string label;
    /// When nullopt, the account keeps its existing category.
    std::optional<domain::AccountCategory> category;
    /// When omitted, the existing secret is kept unchanged.
    std::optional<std::string> secret_base32;
    domain::TotpSettings settings{};
};

/// Account metadata safe to display in lists and search results.
struct AccountSummary {
    std::string id;
    std::string issuer;
    std::string label;
    domain::AccountCategory category{domain::kDefaultAccountCategory};
    domain::TotpSettings settings{};
};

/// Vault-backed account CRUD and search. Every mutation validates its input,
/// writes a candidate vault atomically, and adopts it only after the write
/// succeeds, so failures leave memory and disk unchanged.
class AccountService {
public:
    explicit AccountService(VaultService &vault) noexcept;

    /// Decodes and validates the input, then persists a new account.
    [[nodiscard]] VaultResult<std::string>
    add_account(const AccountInput &input);

    /// Updates metadata and optionally replaces the secret when supplied.
    [[nodiscard]] VaultResult<void>
    update_account(std::string_view id, const AccountUpdate &update);

    [[nodiscard]] VaultResult<void> delete_account(std::string_view id);

    /// Searches issuer and label by ASCII case-insensitive substring. A blank
    /// query returns all accounts. Results never contain secret material.
    [[nodiscard]] VaultResult<std::vector<AccountSummary>>
    search_accounts(std::string_view query = {}) const;

private:
    VaultService &vault_;
};

} // namespace aus::desktop::application
