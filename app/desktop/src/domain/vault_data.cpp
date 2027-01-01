#include <aus/desktop/domain/vault_data.hpp>

namespace aus::desktop::domain {

TotpAccount clone_account(const TotpAccount &account) {
    TotpAccount copy;
    copy.id       = account.id;
    copy.issuer   = account.issuer;
    copy.label    = account.label;
    copy.category = account.category;
    copy.settings = account.settings;
    copy.secret   = account.secret.clone();
    return copy;
}

VaultData clone_vault_data(const VaultData &data) {
    VaultData copy;
    copy.settings = data.settings;
    copy.accounts.reserve(data.accounts.size());
    for (const auto &account : data.accounts) {
        copy.accounts.push_back(clone_account(account));
    }
    return copy;
}

} // namespace aus::desktop::domain
