#include <aus/desktop/application/vault_codec.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sodium.h>
#include <yyjson.h>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kMaxAccounts       = 10000;
constexpr std::size_t kMaxTextLength     = 4096;
constexpr std::size_t kMaxSecretBytes    = 64;
constexpr std::uint32_t kMinDigits       = 6;
constexpr std::uint32_t kMaxDigits       = 8;
constexpr std::uint32_t kMaxAutoLockSecs = 7U * 24U * 60U * 60U;

struct alignas(std::max_align_t) AllocationHeader {
    std::size_t size;
};

void *secure_malloc(void * /*ctx*/, std::size_t size) {
    if (size == 0) {
        size = 1;
    }
    if (size >
        std::numeric_limits<std::size_t>::max() - sizeof(AllocationHeader)) {
        return nullptr;
    }
    auto *header = static_cast<AllocationHeader *>(
        std::malloc(sizeof(AllocationHeader) + size)
    );
    if (header == nullptr) {
        return nullptr;
    }
    header->size = size;
    return header + 1;
}

void secure_free(void * /*ctx*/, void *ptr) {
    if (ptr == nullptr) {
        return;
    }
    auto *header = static_cast<AllocationHeader *>(ptr) - 1;
    sodium_memzero(ptr, header->size);
    std::free(header);
}

void *
secure_realloc(void *ctx, void *ptr, std::size_t old_size, std::size_t size) {
    if (ptr == nullptr) {
        return secure_malloc(ctx, size);
    }
    if (size == 0) {
        secure_free(ctx, ptr);
        return nullptr;
    }
    void *next = secure_malloc(ctx, size);
    if (next == nullptr) {
        return nullptr;
    }
    std::memcpy(next, ptr, std::min(old_size, size));
    secure_free(ctx, ptr);
    return next;
}

class ZeroingAllocator {
public:
    ZeroingAllocator() noexcept {
        alc_.malloc  = &secure_malloc;
        alc_.realloc = &secure_realloc;
        alc_.free    = &secure_free;
        alc_.ctx     = nullptr;
    }

    [[nodiscard]] const yyjson_alc *get() const noexcept { return &alc_; }
    [[nodiscard]] yyjson_alc *mutable_alc() noexcept { return &alc_; }

private:
    yyjson_alc alc_{};
};

VaultError codec_error(std::string message) {
    return VaultError{VaultErrorCode::SerializationError, std::move(message)};
}

const char *algorithm_name(domain::TotpAlgorithm algorithm) noexcept {
    switch (algorithm) {
    case domain::TotpAlgorithm::Sha1:   return "SHA1";
    case domain::TotpAlgorithm::Sha256: return "SHA256";
    case domain::TotpAlgorithm::Sha512: return "SHA512";
    }
    return "";
}

std::expected<domain::TotpAlgorithm, VaultError>
parse_algorithm(const yyjson_val *value) {
    if (!yyjson_is_str(value)) {
        return std::unexpected(
            codec_error("Account algorithm must be a string.")
        );
    }
    const std::string_view name(yyjson_get_str(value), yyjson_get_len(value));
    if (name == "SHA1") {
        return domain::TotpAlgorithm::Sha1;
    }
    if (name == "SHA256") {
        return domain::TotpAlgorithm::Sha256;
    }
    if (name == "SHA512") {
        return domain::TotpAlgorithm::Sha512;
    }
    return std::unexpected(codec_error("Account algorithm is not supported."));
}

const char *category_name(domain::AccountCategory category) noexcept {
    switch (category) {
    case domain::AccountCategory::Work:     return "WORK";
    case domain::AccountCategory::Finance:  return "FINANCE";
    case domain::AccountCategory::Personal: return "PERSONAL";
    }
    return "";
}

std::expected<domain::AccountCategory, VaultError>
parse_category(const yyjson_val *value) {
    if (!yyjson_is_str(value)) {
        return std::unexpected(
            codec_error("Account category must be a string.")
        );
    }
    const std::string_view name(yyjson_get_str(value), yyjson_get_len(value));
    if (name == "WORK") {
        return domain::AccountCategory::Work;
    }
    if (name == "FINANCE") {
        return domain::AccountCategory::Finance;
    }
    if (name == "PERSONAL") {
        return domain::AccountCategory::Personal;
    }
    return std::unexpected(codec_error("Account category is not supported."));
}

std::size_t
encode_base64(std::span<const std::uint8_t> bytes, std::span<char> out) {
    if (bytes.empty()) {
        return 0;
    }
    const std::size_t required =
        sodium_base64_ENCODED_LEN(bytes.size(), sodium_base64_VARIANT_ORIGINAL);
    if (out.size() < required) {
        return 0;
    }
    sodium_bin2base64(
        out.data(),
        out.size(),
        bytes.data(),
        bytes.size(),
        sodium_base64_VARIANT_ORIGINAL
    );
    return std::strlen(out.data());
}

VaultResult<domain::SecureBytes> decode_secret(const yyjson_val *value) {
    if (!yyjson_is_str(value)) {
        return std::unexpected(codec_error("Account secret must be a string."));
    }
    const char *encoded           = yyjson_get_str(value);
    const std::size_t encoded_len = yyjson_get_len(value);
    if (encoded_len == 0 || encoded_len > 1024) {
        return std::unexpected(
            codec_error("Account secret encoding is invalid.")
        );
    }

    std::array<std::uint8_t, kMaxSecretBytes> decoded{};
    std::size_t decoded_len = 0;
    const char *end         = nullptr;
    const int status        = sodium_base642bin(
        decoded.data(),
        decoded.size(),
        encoded,
        encoded_len,
        nullptr,
        &decoded_len,
        &end,
        sodium_base64_VARIANT_ORIGINAL
    );
    if (status != 0 || decoded_len == 0 || end != encoded + encoded_len) {
        sodium_memzero(decoded.data(), decoded.size());
        return std::unexpected(
            codec_error("Account secret encoding is invalid.")
        );
    }

    domain::SecureBytes secret(
        std::span<const std::uint8_t>(decoded.data(), decoded_len)
    );
    sodium_memzero(decoded.data(), decoded.size());
    return secret;
}

bool read_text(const yyjson_val *object, const char *key, std::string &out) {
    const yyjson_val *value = yyjson_obj_get(object, key);
    if (!yyjson_is_str(value)) {
        return false;
    }
    const std::size_t length = yyjson_get_len(value);
    if (length > kMaxTextLength) {
        return false;
    }
    out.assign(yyjson_get_str(value), length);
    return true;
}

bool read_uint(const yyjson_val *object, const char *key, std::uint64_t &out) {
    const yyjson_val *value = yyjson_obj_get(object, key);
    if (!yyjson_is_uint(value)) {
        return false;
    }
    out = yyjson_get_uint(value);
    return true;
}

} // namespace

VaultResult<domain::SecureBytes>
serialize_vault_data(const domain::VaultData &data) {
    if (data.accounts.size() > kMaxAccounts) {
        return std::unexpected(codec_error("Vault has too many accounts."));
    }
    if (data.settings.auto_lock_seconds > kMaxAutoLockSecs) {
        return std::unexpected(
            codec_error("Auto-lock timeout is out of range.")
        );
    }

    ZeroingAllocator allocator;
    std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> doc(
        yyjson_mut_doc_new(allocator.get()),
        &yyjson_mut_doc_free
    );
    if (!doc) {
        return std::unexpected(
            VaultError{
                VaultErrorCode::CryptoFailure,
                "Failed to allocate JSON document."
            }
        );
    }

    yyjson_mut_val *root = yyjson_mut_obj(doc.get());
    if (root == nullptr) {
        return std::unexpected(codec_error("Failed to create vault payload."));
    }
    yyjson_mut_doc_set_root(doc.get(), root);

    if (!yyjson_mut_obj_add_uint(
            doc.get(),
            root,
            "version",
            kVaultPayloadVersion
        )) {
        return std::unexpected(codec_error("Failed to write vault version."));
    }

    yyjson_mut_val *settings = yyjson_mut_obj(doc.get());
    if (settings == nullptr ||
        !yyjson_mut_obj_add_uint(
            doc.get(),
            settings,
            "auto_lock_seconds",
            data.settings.auto_lock_seconds
        ) ||
        !yyjson_mut_obj_add_val(doc.get(), root, "settings", settings)) {
        return std::unexpected(codec_error("Failed to write vault settings."));
    }

    yyjson_mut_val *accounts =
        yyjson_mut_obj_add_arr(doc.get(), root, "accounts");
    if (accounts == nullptr) {
        return std::unexpected(codec_error("Failed to write account list."));
    }

    for (const auto &account : data.accounts) {
        if (account.id.size() > kMaxTextLength ||
            account.issuer.size() > kMaxTextLength ||
            account.label.size() > kMaxTextLength) {
            return std::unexpected(
                codec_error("Account text field is too long.")
            );
        }
        if (account.secret.empty() || account.secret.size() > kMaxSecretBytes) {
            return std::unexpected(
                codec_error("Account secret length is invalid.")
            );
        }
        if (account.settings.digits < kMinDigits ||
            account.settings.digits > kMaxDigits ||
            account.settings.period_seconds == 0) {
            return std::unexpected(
                codec_error("Account TOTP settings are invalid.")
            );
        }
        if (!domain::is_valid_category(account.category)) {
            return std::unexpected(codec_error("Account category is invalid."));
        }

        yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc.get(), accounts);
        if (item == nullptr) {
            return std::unexpected(codec_error("Failed to write account."));
        }

        std::array<char, 128> secret_b64{};
        const std::size_t secret_b64_len =
            encode_base64(account.secret.bytes(), secret_b64);
        const bool ok = secret_b64_len != 0 &&
                        yyjson_mut_obj_add_strncpy(
                            doc.get(),
                            item,
                            "id",
                            account.id.data(),
                            account.id.size()
                        ) &&
                        yyjson_mut_obj_add_strncpy(
                            doc.get(),
                            item,
                            "issuer",
                            account.issuer.data(),
                            account.issuer.size()
                        ) &&
                        yyjson_mut_obj_add_strncpy(
                            doc.get(),
                            item,
                            "label",
                            account.label.data(),
                            account.label.size()
                        ) &&
                        yyjson_mut_obj_add_str(
                            doc.get(),
                            item,
                            "category",
                            category_name(account.category)
                        ) &&
                        yyjson_mut_obj_add_strncpy(
                            doc.get(),
                            item,
                            "secret",
                            secret_b64.data(),
                            secret_b64_len
                        ) &&
                        yyjson_mut_obj_add_str(
                            doc.get(),
                            item,
                            "algorithm",
                            algorithm_name(account.settings.algorithm)
                        ) &&
                        yyjson_mut_obj_add_uint(
                            doc.get(),
                            item,
                            "digits",
                            account.settings.digits
                        ) &&
                        yyjson_mut_obj_add_uint(
                            doc.get(),
                            item,
                            "period",
                            account.settings.period_seconds
                        );
        sodium_memzero(secret_b64.data(), secret_b64.size());
        if (!ok) {
            return std::unexpected(
                codec_error("Failed to write account fields.")
            );
        }
    }

    std::size_t length = 0;
    yyjson_write_err error{};
    char *written =
        yyjson_mut_write_opts(doc.get(), 0, allocator.get(), &length, &error);
    if (written == nullptr) {
        return std::unexpected(
            codec_error("Failed to serialize vault payload.")
        );
    }

    domain::SecureBytes output(
        std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(written),
            length
        )
    );
    allocator.mutable_alc()->free(allocator.mutable_alc()->ctx, written);
    return output;
}

VaultResult<domain::VaultData>
deserialize_vault_data(std::span<const std::uint8_t> payload) {
    if (payload.empty()) {
        return std::unexpected(codec_error("Vault payload is empty."));
    }

    ZeroingAllocator allocator;
    yyjson_read_err parse_error{};
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read_opts(
            reinterpret_cast<char *>(
                const_cast<std::uint8_t *>(payload.data())
            ),
            payload.size(),
            0,
            allocator.get(),
            &parse_error
        ),
        &yyjson_doc_free
    );
    if (!doc) {
        return std::unexpected(codec_error("Vault payload is not valid JSON."));
    }

    const yyjson_val *root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        return std::unexpected(
            codec_error("Vault payload root must be an object.")
        );
    }

    std::uint64_t version = 0;
    if (!read_uint(root, "version", version)) {
        return std::unexpected(
            codec_error("Vault payload version is missing.")
        );
    }
    if (version != kVaultPayloadVersion) {
        return std::unexpected(
            VaultError{
                VaultErrorCode::UnsupportedVersion,
                "Unsupported vault payload version " + std::to_string(version) +
                    "."
            }
        );
    }

    const yyjson_val *settings = yyjson_obj_get(root, "settings");
    if (!yyjson_is_obj(settings)) {
        return std::unexpected(
            codec_error("Vault settings object is missing.")
        );
    }
    std::uint64_t auto_lock_seconds = 0;
    if (!read_uint(settings, "auto_lock_seconds", auto_lock_seconds) ||
        auto_lock_seconds > kMaxAutoLockSecs) {
        return std::unexpected(codec_error("Auto-lock timeout is invalid."));
    }

    const yyjson_val *accounts = yyjson_obj_get(root, "accounts");
    if (!yyjson_is_arr(accounts)) {
        return std::unexpected(codec_error("Vault accounts array is missing."));
    }
    const std::size_t account_count = yyjson_arr_size(accounts);
    if (account_count > kMaxAccounts) {
        return std::unexpected(codec_error("Vault has too many accounts."));
    }

    domain::VaultData data{};
    data.settings.auto_lock_seconds =
        static_cast<std::uint32_t>(auto_lock_seconds);
    data.accounts.reserve(account_count);

    for (std::size_t index = 0; index < account_count; ++index) {
        const yyjson_val *item = yyjson_arr_get(accounts, index);
        if (!yyjson_is_obj(item)) {
            return std::unexpected(
                codec_error("Account entry must be an object.")
            );
        }

        domain::TotpAccount account{};
        if (!read_text(item, "id", account.id) ||
            !read_text(item, "issuer", account.issuer) ||
            !read_text(item, "label", account.label)) {
            return std::unexpected(
                codec_error("Account text field is invalid.")
            );
        }

        // The category is optional: payloads written before categories existed
        // omit it, and those accounts keep the default category. A present but
        // unrecognized category is rejected as corruption.
        if (const yyjson_val *category_value = yyjson_obj_get(item, "category");
            category_value != nullptr) {
            auto category = parse_category(category_value);
            if (!category) {
                return std::unexpected(category.error());
            }
            account.category = *category;
        }

        auto algorithm = parse_algorithm(yyjson_obj_get(item, "algorithm"));
        if (!algorithm) {
            return std::unexpected(algorithm.error());
        }
        account.settings.algorithm = *algorithm;

        std::uint64_t digits = 0;
        std::uint64_t period = 0;
        if (!read_uint(item, "digits", digits) || digits < kMinDigits ||
            digits > kMaxDigits || !read_uint(item, "period", period) ||
            period == 0 || period > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                codec_error("Account TOTP settings are invalid.")
            );
        }
        account.settings.digits         = static_cast<std::uint32_t>(digits);
        account.settings.period_seconds = static_cast<std::uint32_t>(period);

        auto secret = decode_secret(yyjson_obj_get(item, "secret"));
        if (!secret) {
            return std::unexpected(secret.error());
        }
        account.secret = std::move(*secret);
        data.accounts.push_back(std::move(account));
    }

    return data;
}

} // namespace aus::desktop::application
