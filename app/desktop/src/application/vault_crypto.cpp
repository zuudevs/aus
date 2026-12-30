#include <aus/desktop/application/vault_crypto.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <sodium.h>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kHeaderSize            = 76;
constexpr std::uint16_t kFormatVersion       = 1;
constexpr std::uint16_t kKdfArgon2id13       = 1;
constexpr std::uint16_t kCipherXChaCha20Poly = 1;
constexpr std::uint64_t kMaxOpslimit         = 10;
constexpr std::uint64_t kMaxMemlimit         = 1024ULL * 1024ULL * 1024ULL;

constexpr std::array<std::uint8_t, 4> kVaultMagic{'A', 'U', 'S', 'V'};
constexpr std::array<std::uint8_t, 4> kBackupMagic{'A', 'U', 'S', 'B'};

constexpr std::size_t kMagicOffset    = 0;
constexpr std::size_t kVersionOffset  = 4;
constexpr std::size_t kKdfOffset      = 6;
constexpr std::size_t kCipherOffset   = 8;
constexpr std::size_t kReservedOffset = 10;
constexpr std::size_t kOpsOffset      = 12;
constexpr std::size_t kMemOffset      = 20;
constexpr std::size_t kSaltOffset     = 28;
constexpr std::size_t kNonceOffset    = 44;
constexpr std::size_t kLengthOffset   = 68;

struct ParsedHeader {
    KdfParameters kdf;
    std::array<std::uint8_t, kVaultSaltBytes> salt{};
    std::array<std::uint8_t, kVaultNonceBytes> nonce{};
    std::uint64_t ciphertext_length{0};
};

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

VaultResult<void> ensure_sodium() {
    static const int init_result = sodium_init();
    if (init_result < 0) {
        return std::unexpected(make_error(
            VaultErrorCode::CryptoFailure,
            "Failed to initialize libsodium."
        ));
    }
    return {};
}

void write_u16(std::uint8_t *out, std::uint16_t value) noexcept {
    out[0] = static_cast<std::uint8_t>(value & 0xFFU);
    out[1] = static_cast<std::uint8_t>((value >> 8U) & 0xFFU);
}

void write_u64(std::uint8_t *out, std::uint64_t value) noexcept {
    for (std::size_t index = 0; index < 8; ++index) {
        out[index] = static_cast<std::uint8_t>((value >> (index * 8U)) & 0xFFU);
    }
}

std::uint16_t read_u16(const std::uint8_t *in) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(in[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(in[1]) << 8U)
    );
}

std::uint64_t read_u64(const std::uint8_t *in) noexcept {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(in[index]) << (index * 8U);
    }
    return value;
}

const std::array<std::uint8_t, 4> &magic_for(ContainerKind kind) noexcept {
    return kind == ContainerKind::Vault ? kVaultMagic : kBackupMagic;
}

std::string kind_name(ContainerKind kind) {
    return kind == ContainerKind::Vault ? "vault" : "backup";
}

void write_header(
    std::uint8_t *out,
    ContainerKind kind,
    KdfParameters kdf,
    const std::array<std::uint8_t, kVaultSaltBytes> &salt,
    const std::array<std::uint8_t, kVaultNonceBytes> &nonce,
    std::uint64_t ciphertext_length
) noexcept {
    const auto &magic = magic_for(kind);
    std::copy(magic.begin(), magic.end(), out + kMagicOffset);
    write_u16(out + kVersionOffset, kFormatVersion);
    write_u16(out + kKdfOffset, kKdfArgon2id13);
    write_u16(out + kCipherOffset, kCipherXChaCha20Poly);
    write_u16(out + kReservedOffset, 0);
    write_u64(out + kOpsOffset, kdf.opslimit);
    write_u64(out + kMemOffset, kdf.memlimit);
    std::copy(salt.begin(), salt.end(), out + kSaltOffset);
    std::copy(nonce.begin(), nonce.end(), out + kNonceOffset);
    write_u64(out + kLengthOffset, ciphertext_length);
}

VaultResult<ParsedHeader>
parse_header(ContainerKind kind, std::span<const std::uint8_t> container) {
    if (container.size() < kHeaderSize) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidFormat,
            "Container is shorter than its header."
        ));
    }

    const auto &expected_magic = magic_for(kind);
    if (!std::equal(
            expected_magic.begin(),
            expected_magic.end(),
            container.begin() + kMagicOffset
        )) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidFormat,
            "Container magic does not match a " + kind_name(kind) + "."
        ));
    }

    const std::uint16_t version = read_u16(container.data() + kVersionOffset);
    if (version != kFormatVersion) {
        return std::unexpected(make_error(
            VaultErrorCode::UnsupportedVersion,
            "Unsupported container format version " + std::to_string(version) +
                "."
        ));
    }

    if (read_u16(container.data() + kKdfOffset) != kKdfArgon2id13) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidFormat,
            "Unsupported key derivation algorithm."
        ));
    }

    if (read_u16(container.data() + kCipherOffset) != kCipherXChaCha20Poly) {
        return std::unexpected(
            make_error(VaultErrorCode::InvalidFormat, "Unsupported cipher.")
        );
    }

    if (read_u16(container.data() + kReservedOffset) != 0) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidFormat,
            "Container reserved header field is not zero."
        ));
    }

    ParsedHeader header{};
    header.kdf.opslimit = read_u64(container.data() + kOpsOffset);
    header.kdf.memlimit = read_u64(container.data() + kMemOffset);
    if (!kdf_parameters_in_range(header.kdf)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidKdfParameters,
            "Container key derivation parameters are out of range."
        ));
    }

    std::copy_n(
        container.begin() + kSaltOffset,
        header.salt.size(),
        header.salt.begin()
    );
    std::copy_n(
        container.begin() + kNonceOffset,
        header.nonce.size(),
        header.nonce.begin()
    );
    header.ciphertext_length = read_u64(container.data() + kLengthOffset);

    const std::size_t actual_ciphertext = container.size() - kHeaderSize;
    const auto auth_error               = make_error(
        VaultErrorCode::AuthenticationFailed,
        "Incorrect password or corrupted " + kind_name(kind) + "."
    );
    if (header.ciphertext_length < crypto_aead_xchacha20poly1305_ietf_ABYTES ||
        header.ciphertext_length > kMaxContainerBytes ||
        header.ciphertext_length != actual_ciphertext) {
        return std::unexpected(auth_error);
    }

    return header;
}

VaultResult<void> validate_material(const VaultKeyMaterial &material) {
    if (material.key.size() != kVaultKeyBytes) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Vault key must be 32 bytes."
        ));
    }
    if (!kdf_parameters_in_range(material.kdf)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidKdfParameters,
            "Vault key derivation parameters are out of range."
        ));
    }
    return {};
}

} // namespace

KdfParameters default_kdf_parameters() noexcept {
    return {
        static_cast<std::uint64_t>(crypto_pwhash_OPSLIMIT_INTERACTIVE),
        static_cast<std::uint64_t>(crypto_pwhash_MEMLIMIT_INTERACTIVE),
    };
}

bool kdf_parameters_in_range(KdfParameters params) noexcept {
    const auto min_ops = static_cast<std::uint64_t>(crypto_pwhash_OPSLIMIT_MIN);
    const auto max_ops = std::min(
        static_cast<std::uint64_t>(crypto_pwhash_OPSLIMIT_MAX),
        kMaxOpslimit
    );
    const auto min_mem = static_cast<std::uint64_t>(crypto_pwhash_MEMLIMIT_MIN);
    const auto max_mem = std::min(
        static_cast<std::uint64_t>(crypto_pwhash_MEMLIMIT_MAX),
        kMaxMemlimit
    );
    return params.opslimit >= min_ops && params.opslimit <= max_ops &&
           params.memlimit >= min_mem && params.memlimit <= max_mem;
}

VaultResult<domain::SecureBytes> derive_key(
    std::string_view password,
    std::span<const std::uint8_t> salt,
    KdfParameters params
) {
    if (password.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Password must not be empty."
        ));
    }
    if (salt.size() != kVaultSaltBytes) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Salt must be 16 bytes."
        ));
    }
    if (!kdf_parameters_in_range(params)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidKdfParameters,
            "Key derivation parameters are out of range."
        ));
    }
    if (auto init = ensure_sodium(); !init) {
        return std::unexpected(init.error());
    }

    std::array<std::uint8_t, kVaultKeyBytes> key_buffer{};
    const int status = crypto_pwhash(
        key_buffer.data(),
        key_buffer.size(),
        password.data(),
        static_cast<unsigned long long>(password.size()),
        salt.data(),
        static_cast<unsigned long long>(params.opslimit),
        static_cast<std::size_t>(params.memlimit),
        crypto_pwhash_ALG_ARGON2ID13
    );
    if (status != 0) {
        sodium_memzero(key_buffer.data(), key_buffer.size());
        return std::unexpected(
            make_error(VaultErrorCode::CryptoFailure, "Key derivation failed.")
        );
    }

    domain::SecureBytes key(key_buffer);
    sodium_memzero(key_buffer.data(), key_buffer.size());
    return key;
}

VaultResult<VaultKeyMaterial>
create_key_material(std::string_view password, KdfParameters params) {
    if (auto init = ensure_sodium(); !init) {
        return std::unexpected(init.error());
    }
    if (password.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Password must not be empty."
        ));
    }
    if (!kdf_parameters_in_range(params)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidKdfParameters,
            "Key derivation parameters are out of range."
        ));
    }

    VaultKeyMaterial material{};
    material.kdf = params;
    randombytes_buf(material.salt.data(), material.salt.size());

    auto key = derive_key(password, material.salt, params);
    if (!key) {
        return std::unexpected(key.error());
    }
    material.key = std::move(*key);
    return material;
}

VaultResult<std::vector<std::uint8_t>> seal_container(
    ContainerKind kind,
    std::span<const std::uint8_t> plaintext,
    const VaultKeyMaterial &material
) {
    if (auto init = ensure_sodium(); !init) {
        return std::unexpected(init.error());
    }
    if (auto valid = validate_material(material); !valid) {
        return std::unexpected(valid.error());
    }
    if (plaintext.size() > kMaxContainerBytes - kHeaderSize -
                               crypto_aead_xchacha20poly1305_ietf_ABYTES) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Payload is too large for a container."
        ));
    }

    std::array<std::uint8_t, kVaultNonceBytes> nonce{};
    randombytes_buf(nonce.data(), nonce.size());

    const std::uint64_t ciphertext_length =
        static_cast<std::uint64_t>(plaintext.size()) +
        crypto_aead_xchacha20poly1305_ietf_ABYTES;

    std::vector<std::uint8_t> output(kHeaderSize + ciphertext_length);
    write_header(
        output.data(),
        kind,
        material.kdf,
        material.salt,
        nonce,
        ciphertext_length
    );

    const std::uint8_t empty_byte = 0;
    const std::uint8_t *message =
        plaintext.empty() ? &empty_byte : plaintext.data();
    unsigned long long written = 0;
    const int status           = crypto_aead_xchacha20poly1305_ietf_encrypt(
        output.data() + kHeaderSize,
        &written,
        message,
        static_cast<unsigned long long>(plaintext.size()),
        output.data(),
        static_cast<unsigned long long>(kHeaderSize),
        nullptr,
        nonce.data(),
        material.key.bytes().data()
    );
    if (status != 0 || written != ciphertext_length) {
        return std::unexpected(make_error(
            VaultErrorCode::CryptoFailure,
            "Container encryption failed."
        ));
    }
    return output;
}

VaultResult<OpenedContainer> open_container(
    ContainerKind kind,
    std::span<const std::uint8_t> container,
    std::string_view password
) {
    if (auto init = ensure_sodium(); !init) {
        return std::unexpected(init.error());
    }

    auto parsed = parse_header(kind, container);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }

    auto key = derive_key(password, parsed->salt, parsed->kdf);
    if (!key) {
        return std::unexpected(key.error());
    }

    const auto ciphertext_length =
        static_cast<std::size_t>(parsed->ciphertext_length);
    const std::size_t plaintext_length =
        ciphertext_length - crypto_aead_xchacha20poly1305_ietf_ABYTES;
    std::vector<std::uint8_t> plaintext_buffer(
        plaintext_length == 0 ? 1 : plaintext_length
    );
    unsigned long long written = 0;
    const int status           = crypto_aead_xchacha20poly1305_ietf_decrypt(
        plaintext_buffer.data(),
        &written,
        nullptr,
        container.data() + kHeaderSize,
        static_cast<unsigned long long>(ciphertext_length),
        container.data(),
        static_cast<unsigned long long>(kHeaderSize),
        parsed->nonce.data(),
        key->bytes().data()
    );
    if (status != 0 || written != plaintext_length) {
        sodium_memzero(plaintext_buffer.data(), plaintext_buffer.size());
        return std::unexpected(make_error(
            VaultErrorCode::AuthenticationFailed,
            "Incorrect password or corrupted " + kind_name(kind) + "."
        ));
    }

    OpenedContainer opened{};
    opened.plaintext = domain::SecureBytes(
        std::span<const std::uint8_t>(plaintext_buffer.data(), plaintext_length)
    );
    sodium_memzero(plaintext_buffer.data(), plaintext_buffer.size());
    opened.material.key  = std::move(*key);
    opened.material.salt = parsed->salt;
    opened.material.kdf  = parsed->kdf;
    return opened;
}

} // namespace aus::desktop::application
