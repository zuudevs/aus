#pragma once

#include <aus/desktop/domain/secure_bytes.hpp>
#include <aus/desktop/domain/totp_algorithm.hpp>

#include <string>

namespace aus::desktop::domain {

struct TotpAccount {
    std::string id;
    std::string issuer;
    std::string label;
    TotpSettings settings{};
    SecureBytes secret;
};

} // namespace aus::desktop::domain
