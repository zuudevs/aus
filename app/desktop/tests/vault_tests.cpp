#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_codec.hpp>
#include <aus/desktop/application/vault_crypto.hpp>
#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/secure_bytes.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace app    = aus::desktop::application;
namespace domain = aus::desktop::domain;
namespace fs     = std::filesystem;

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

void expect_error(
    const app::VaultError &error,
    app::VaultErrorCode expected,
    std::string_view message
) {
    if (error.code != expected) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected %s, got %s: %s)\n",
            static_cast<int>(message.size()),
            message.data(),
            app::vault_error_code_name(expected),
            app::vault_error_code_name(error.code),
            error.message.c_str()
        );
    }
}

std::vector<std::uint8_t> bytes_from_string(std::string_view text) {
    std::vector<std::uint8_t> bytes(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        bytes[index] =
            static_cast<std::uint8_t>(static_cast<unsigned char>(text[index]));
    }
    return bytes;
}

std::span<const std::uint8_t> byte_span(std::string_view text) {
    return {
        reinterpret_cast<const std::uint8_t *>(text.data()),
        text.size(),
    };
}

bool contains_text(
    const std::vector<std::uint8_t> &haystack,
    std::string_view needle
) {
    const auto found = std::search(
        haystack.begin(),
        haystack.end(),
        needle.begin(),
        needle.end(),
        [](std::uint8_t byte, char expected) {
            return byte == static_cast<std::uint8_t>(
                               static_cast<unsigned char>(expected)
                           );
        }
    );
    return found != haystack.end();
}

bool bytes_equal(
    std::span<const std::uint8_t> lhs,
    std::span<const std::uint8_t> rhs
) {
    return lhs.size() == rhs.size() &&
           std::equal(lhs.begin(), lhs.end(), rhs.begin());
}

bool account_equals(
    const domain::TotpAccount &lhs,
    const domain::TotpAccount &rhs
) {
    return lhs.id == rhs.id && lhs.issuer == rhs.issuer &&
           lhs.label == rhs.label && lhs.category == rhs.category &&
           lhs.settings.algorithm == rhs.settings.algorithm &&
           lhs.settings.period_seconds == rhs.settings.period_seconds &&
           lhs.settings.digits == rhs.settings.digits &&
           bytes_equal(lhs.secret.bytes(), rhs.secret.bytes());
}

domain::TotpAccount make_account(
    std::string id,
    std::string issuer,
    std::string label,
    domain::TotpSettings settings,
    std::span<const std::uint8_t> secret,
    domain::AccountCategory category = domain::kDefaultAccountCategory
) {
    domain::TotpAccount account{};
    account.id       = std::move(id);
    account.issuer   = std::move(issuer);
    account.label    = std::move(label);
    account.category = category;
    account.settings = settings;
    account.secret   = domain::SecureBytes(secret);
    return account;
}

domain::VaultData make_service_data(std::uint32_t auto_lock_seconds) {
    domain::VaultData data{};
    data.settings.auto_lock_seconds = auto_lock_seconds;
    data.accounts.push_back(make_account(
        "acc-1",
        "DistinctIssuerMarker",
        "distinct-label-marker@example.com",
        {domain::TotpAlgorithm::Sha256, 45, 7},
        byte_span("super-secret-bytes-123")
    ));
    return data;
}

class TempDir {
public:
    TempDir() {
        static std::atomic<unsigned> counter{0};
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root_ = fs::temp_directory_path() /
                ("aus-vault-tests-" + std::to_string(stamp) + "-" +
                 std::to_string(counter.fetch_add(1)));
        std::error_code error;
        fs::create_directories(root_, error);
    }

    TempDir(const TempDir &)            = delete;
    TempDir &operator=(const TempDir &) = delete;

    ~TempDir() noexcept {
        try {
            std::error_code ignored;
            fs::remove_all(root_, ignored);
        } catch (...) {
            std::fprintf(stderr, "FAILED: temp directory cleanup threw\n");
            ++g_failures;
        }
    }

    [[nodiscard]] fs::path path(std::string_view name) const {
        return root_ / std::string(name);
    }

private:
    fs::path root_;
};

std::vector<std::uint8_t> read_raw(const fs::path &path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input.is_open()) {
        return {};
    }
    const std::streampos end_position = input.tellg();
    if (end_position < 0) {
        return {};
    }
    input.seekg(0, std::ios::beg);
    if (!input) {
        return {};
    }
    const auto size = static_cast<std::size_t>(end_position);
    std::vector<std::uint8_t> bytes(size);
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
    }
    if (!input) {
        return {};
    }
    return bytes;
}

bool write_raw(const fs::path &path, std::span<const std::uint8_t> bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return false;
    }
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
    }
    output.flush();
    return static_cast<bool>(output);
}

void write_u16_le(
    std::vector<std::uint8_t> &bytes,
    std::size_t offset,
    std::uint16_t value
) {
    bytes[offset]     = static_cast<std::uint8_t>(value & 0xFFU);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8U) & 0xFFU);
}

void write_u64_le(
    std::vector<std::uint8_t> &bytes,
    std::size_t offset,
    std::uint64_t value
) {
    for (std::size_t index = 0; index < 8; ++index) {
        bytes[offset + index] =
            static_cast<std::uint8_t>((value >> (index * 8U)) & 0xFFU);
    }
}

void test_secure_bytes() {
    const auto raw = bytes_from_string("abc");
    domain::SecureBytes original(raw);
    expect(original.size() == 3, "secure bytes size");
    expect(bytes_equal(original.bytes(), raw), "secure bytes content");

    domain::SecureBytes moved(std::move(original));
    expect(bytes_equal(moved.bytes(), raw), "moved secure bytes keep content");

    domain::SecureBytes assigned;
    assigned = std::move(moved);
    expect(bytes_equal(assigned.bytes(), raw), "move-assigned content");

    assigned.clear();
    expect(assigned.empty(), "cleared secure bytes is empty");
}

void test_vault_codec() {
    domain::VaultData original{};
    original.settings.auto_lock_seconds = 45;

    const std::vector<std::uint8_t> max_secret = [] {
        std::vector<std::uint8_t> bytes(64);
        std::iota(bytes.begin(), bytes.end(), std::uint8_t{0});
        return bytes;
    }();

    original.accounts.push_back(make_account(
        "sha1-account",
        "Acme",
        "alice@example.com",
        {domain::TotpAlgorithm::Sha1, 30, 6},
        byte_span("12345678901234567890"),
        domain::AccountCategory::Work
    ));
    original.accounts.push_back(make_account(
        "sha256-account",
        "Issuer \xE2\x98\x95",
        "Caf\xC3\xA9 label",
        {domain::TotpAlgorithm::Sha256, 45, 7},
        byte_span("secret-two"),
        domain::AccountCategory::Finance
    ));
    original.accounts.push_back(make_account(
        "sha512-account",
        "Long issuer",
        "max-secret",
        {domain::TotpAlgorithm::Sha512, 60, 8},
        max_secret,
        domain::AccountCategory::Personal
    ));

    auto serialized = app::serialize_vault_data(original);
    expect(serialized.has_value(), "serialize vault data");
    if (!serialized) {
        return;
    }

    auto parsed = app::deserialize_vault_data(serialized->bytes());
    expect(parsed.has_value(), "deserialize vault data");
    if (!parsed) {
        return;
    }
    expect(
        parsed->settings.auto_lock_seconds == 45,
        "round-trip preserves auto-lock setting"
    );
    expect(
        parsed->accounts.size() == original.accounts.size(),
        "account count"
    );
    if (parsed->accounts.size() == original.accounts.size()) {
        for (std::size_t index = 0; index < original.accounts.size(); ++index) {
            expect(
                account_equals(
                    original.accounts[index],
                    parsed->accounts[index]
                ),
                "round-trip preserves account fields and secret"
            );
        }
    }

    domain::VaultData empty{};
    auto empty_payload = app::serialize_vault_data(empty);
    expect(empty_payload.has_value(), "serialize empty vault");
    if (empty_payload) {
        auto empty_roundtrip =
            app::deserialize_vault_data(empty_payload->bytes());
        expect(empty_roundtrip.has_value(), "deserialize empty vault");
        if (empty_roundtrip) {
            expect(empty_roundtrip->accounts.empty(), "empty account list");
            expect(
                empty_roundtrip->settings.auto_lock_seconds ==
                    domain::kDefaultAutoLockSeconds,
                "default auto-lock setting"
            );
        }
    }

    struct InvalidPayload {
        std::string_view json;
        app::VaultErrorCode expected;
        std::string_view label;
    };

    const std::array<InvalidPayload, 16> invalid_payloads{{
        {"", app::VaultErrorCode::SerializationError, "empty payload"},
        {"not json", app::VaultErrorCode::SerializationError, "invalid JSON"},
        {
            R"({"version":2,"settings":{"auto_lock_seconds":300},"accounts":[]})",
            app::VaultErrorCode::UnsupportedVersion,
            "future payload version",
        },
        {
            R"({"version":1,"accounts":[]})",
            app::VaultErrorCode::SerializationError,
            "missing settings",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":-1},"accounts":[]})",
            app::VaultErrorCode::SerializationError,
            "negative auto-lock",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":604801},"accounts":[]})",
            app::VaultErrorCode::SerializationError,
            "auto-lock out of range",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":{}})",
            app::VaultErrorCode::SerializationError,
            "accounts not an array",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"MD5","digits":6,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "unsupported algorithm",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":5,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "digits below minimum",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":9,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "digits above maximum",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":6,"period":0}]})",
            app::VaultErrorCode::SerializationError,
            "zero period",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"not-base64","algorithm":"SHA1","digits":6,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "invalid secret encoding",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"","algorithm":"SHA1","digits":6,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "empty secret encoding",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":6,"period":30}]})",
            app::VaultErrorCode::SerializationError,
            "missing account id",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":6,"period":30}]} trailing)",
            app::VaultErrorCode::SerializationError,
            "trailing payload data",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":6,"period":30,"category":"BOGUS"}]})",
            app::VaultErrorCode::SerializationError,
            "unsupported category",
        },
    }};

    for (const auto &entry : invalid_payloads) {
        auto result = app::deserialize_vault_data(byte_span(entry.json));
        expect(!result.has_value(), entry.label);
        if (!result) {
            expect_error(result.error(), entry.expected, entry.label);
        }
    }

    // A payload written before categories existed omits the field; it loads
    // with the default category rather than failing.
    const std::string_view legacy_payload =
        R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"a","issuer":"i","label":"l","secret":"AQID","algorithm":"SHA1","digits":6,"period":30}]})";
    auto legacy = app::deserialize_vault_data(byte_span(legacy_payload));
    expect(legacy.has_value(), "legacy payload without category loads");
    if (legacy) {
        expect(
            legacy->accounts.size() == 1 &&
                legacy->accounts[0].category == domain::kDefaultAccountCategory,
            "legacy account defaults its category"
        );
    }

    domain::VaultData too_long_setting{};
    too_long_setting.settings.auto_lock_seconds = 7U * 24U * 60U * 60U + 1U;
    auto too_long_setting_result = app::serialize_vault_data(too_long_setting);
    expect(
        !too_long_setting_result.has_value(),
        "serialize rejects out-of-range auto-lock"
    );
    if (!too_long_setting_result) {
        expect_error(
            too_long_setting_result.error(),
            app::VaultErrorCode::SerializationError,
            "out-of-range auto-lock error"
        );
    }

    domain::VaultData too_long_secret{};
    std::vector<std::uint8_t> secret_65(65, 0x5AU);
    too_long_secret.accounts.push_back(make_account(
        "bad",
        "Issuer",
        "Label",
        {domain::TotpAlgorithm::Sha1, 30, 6},
        secret_65
    ));
    auto too_long_secret_result = app::serialize_vault_data(too_long_secret);
    expect(
        !too_long_secret_result.has_value(),
        "serialize rejects secrets longer than 64 bytes"
    );
}

void test_vault_crypto() {
    const app::KdfParameters defaults = app::default_kdf_parameters();
    expect(app::kdf_parameters_in_range(defaults), "default KDF in range");
    expect(
        !app::kdf_parameters_in_range({0, defaults.memlimit}),
        "zero opslimit rejected"
    );
    expect(
        !app::kdf_parameters_in_range({defaults.opslimit, 0}),
        "zero memlimit rejected"
    );
    expect(
        !app::kdf_parameters_in_range(
            {defaults.opslimit, 1024ULL * 1024ULL * 1024ULL + 1ULL}
        ),
        "oversized memlimit rejected"
    );
    expect(
        !app::kdf_parameters_in_range({11, defaults.memlimit}),
        "oversized opslimit rejected"
    );

    const std::array<std::uint8_t, app::kVaultSaltBytes> short_salt{};
    auto short_salt_result = app::derive_key(
        "password",
        std::span<const std::uint8_t>(short_salt).first(15),
        defaults
    );
    expect(!short_salt_result.has_value(), "short salt rejected");
    if (!short_salt_result) {
        expect_error(
            short_salt_result.error(),
            app::VaultErrorCode::InvalidArgument,
            "short salt error"
        );
    }

    auto empty_password_key = app::derive_key("", short_salt, defaults);
    expect(!empty_password_key.has_value(), "empty password rejected");
    if (!empty_password_key) {
        expect_error(
            empty_password_key.error(),
            app::VaultErrorCode::InvalidArgument,
            "empty password error"
        );
    }

    auto invalid_params_material =
        app::create_key_material("password", {0, defaults.memlimit});
    expect(!invalid_params_material.has_value(), "invalid KDF parameters");
    if (!invalid_params_material) {
        expect_error(
            invalid_params_material.error(),
            app::VaultErrorCode::InvalidKdfParameters,
            "invalid KDF parameters error"
        );
    }

    constexpr std::string_view kPassword = "correct horse battery staple";
    auto material_a                      = app::create_key_material(kPassword);
    auto material_b                      = app::create_key_material(kPassword);
    expect(material_a.has_value(), "create key material A");
    expect(material_b.has_value(), "create key material B");
    if (!material_a || !material_b) {
        return;
    }

    expect(
        material_a->key.size() == app::kVaultKeyBytes,
        "derived key is 32 bytes"
    );
    expect(
        material_a->salt != material_b->salt,
        "each vault key material uses a distinct random salt"
    );
    expect(
        !bytes_equal(material_a->key.bytes(), material_b->key.bytes()),
        "distinct salts derive distinct keys"
    );

    auto rederived =
        app::derive_key(kPassword, material_a->salt, material_a->kdf);
    expect(rederived.has_value(), "derive key from stored parameters");
    if (rederived) {
        expect(
            bytes_equal(rederived->bytes(), material_a->key.bytes()),
            "same password, salt, and parameters derive the same key"
        );
    }

    constexpr std::size_t kHeaderSize     = 76;
    constexpr std::size_t kSaltOffset     = 28;
    constexpr std::size_t kNonceOffset    = 44;
    constexpr std::size_t kOpsOffset      = 12;
    constexpr std::size_t kMemOffset      = 20;
    constexpr std::size_t kReservedOffset = 10;
    constexpr std::size_t kVersionOffset  = 4;
    constexpr std::size_t kKdfOffset      = 6;
    constexpr std::size_t kCipherOffset   = 8;
    constexpr std::size_t kLengthOffset   = 68;

    const auto payload = bytes_from_string("authenticated payload");
    auto sealed_vault =
        app::seal_container(app::ContainerKind::Vault, payload, *material_a);
    expect(sealed_vault.has_value(), "seal vault container");
    if (!sealed_vault) {
        return;
    }
    expect(
        sealed_vault->size() == kHeaderSize + payload.size() + 16,
        "vault container size"
    );
    expect(
        std::equal(sealed_vault->begin(), sealed_vault->begin() + 4, "AUSV"),
        "vault container magic"
    );

    auto opened_vault = app::open_container(
        app::ContainerKind::Vault,
        *sealed_vault,
        kPassword
    );
    expect(opened_vault.has_value(), "open vault container");
    if (opened_vault) {
        expect(
            bytes_equal(opened_vault->plaintext.bytes(), payload),
            "vault plaintext round-trip"
        );
        expect(
            opened_vault->material.salt == material_a->salt,
            "opened material keeps salt"
        );
        expect(
            opened_vault->material.kdf == material_a->kdf,
            "opened material keeps KDF parameters"
        );
        expect(
            bytes_equal(
                opened_vault->material.key.bytes(),
                material_a->key.bytes()
            ),
            "opened material keeps derived key"
        );
    }

    auto sealed_vault_again =
        app::seal_container(app::ContainerKind::Vault, payload, *material_a);
    expect(sealed_vault_again.has_value(), "seal vault container again");
    if (sealed_vault_again) {
        expect(
            *sealed_vault_again != *sealed_vault,
            "fresh nonce produces different ciphertext"
        );
        expect(
            !std::equal(
                sealed_vault->begin() + kNonceOffset,
                sealed_vault->begin() + kNonceOffset + app::kVaultNonceBytes,
                sealed_vault_again->begin() + kNonceOffset
            ),
            "nonce is fresh for every seal"
        );
    }

    const std::span<const std::uint8_t> empty_plaintext;
    auto sealed_backup = app::seal_container(
        app::ContainerKind::Backup,
        empty_plaintext,
        *material_a
    );
    expect(sealed_backup.has_value(), "seal empty backup container");
    if (sealed_backup) {
        expect(
            sealed_backup->size() == kHeaderSize + 16,
            "backup container size"
        );
        expect(
            std::equal(
                sealed_backup->begin(),
                sealed_backup->begin() + 4,
                "AUSB"
            ),
            "backup container magic"
        );

        auto opened_backup = app::open_container(
            app::ContainerKind::Backup,
            *sealed_backup,
            kPassword
        );
        expect(opened_backup.has_value(), "open empty backup container");
        if (opened_backup) {
            expect(opened_backup->plaintext.empty(), "empty plaintext");
        }
    }

    auto wrong_password = app::open_container(
        app::ContainerKind::Vault,
        *sealed_vault,
        "wrong password"
    );
    expect(!wrong_password.has_value(), "wrong password rejected");
    if (!wrong_password) {
        expect_error(
            wrong_password.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "wrong password error"
        );
    }

    auto wrong_kind = app::open_container(
        app::ContainerKind::Backup,
        *sealed_vault,
        kPassword
    );
    expect(!wrong_kind.has_value(), "container kind is enforced");
    if (!wrong_kind) {
        expect_error(
            wrong_kind.error(),
            app::VaultErrorCode::InvalidFormat,
            "wrong kind error"
        );
    }

    auto expect_open_error = [&](std::vector<std::uint8_t> container,
                                 app::VaultErrorCode expected,
                                 std::string_view label) {
        auto result = app::open_container(
            app::ContainerKind::Vault,
            container,
            kPassword
        );
        expect(!result.has_value(), label);
        if (!result) {
            expect_error(result.error(), expected, label);
        }
    };

    {
        auto tampered    = *sealed_vault;
        tampered.back() ^= 0x01U;
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "tampered ciphertext"
        );
    }
    {
        auto tampered          = *sealed_vault;
        tampered[kSaltOffset] ^= 0x01U;
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "tampered salt"
        );
    }
    {
        auto tampered           = *sealed_vault;
        tampered[kNonceOffset] ^= 0x01U;
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "tampered nonce"
        );
    }
    {
        auto tampered                 = *sealed_vault;
        const std::uint64_t other_ops = defaults.opslimit == 1 ? 2 : 1;
        write_u64_le(tampered, kOpsOffset, other_ops);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "tampered KDF opslimit fails authentication"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u64_le(tampered, kMemOffset, 1ULL << 40U);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidKdfParameters,
            "out-of-range header KDF parameters rejected before derivation"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u16_le(tampered, kReservedOffset, 1);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidFormat,
            "non-zero reserved header field"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u16_le(tampered, kVersionOffset, 2);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::UnsupportedVersion,
            "future container version"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u16_le(tampered, kKdfOffset, 2);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidFormat,
            "unsupported KDF id"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u16_le(tampered, kCipherOffset, 2);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidFormat,
            "unsupported cipher id"
        );
    }
    {
        auto tampered = *sealed_vault;
        tampered[0]   = static_cast<std::uint8_t>('X');
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidFormat,
            "unknown container magic"
        );
    }
    {
        auto tampered = *sealed_vault;
        write_u64_le(tampered, kLengthOffset, 0);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "invalid ciphertext length in header"
        );
    }
    {
        auto tampered = *sealed_vault;
        tampered.pop_back();
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "truncated container"
        );
    }
    {
        auto tampered = *sealed_vault;
        tampered.resize(10);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::InvalidFormat,
            "container shorter than header"
        );
    }
    {
        auto tampered = *sealed_vault;
        tampered.push_back(0);
        expect_open_error(
            std::move(tampered),
            app::VaultErrorCode::AuthenticationFailed,
            "container with appended byte"
        );
    }
}

void test_file_vault_store() {
    TempDir dir;
    const fs::path path = dir.path("nested/vault.aus");
    bool should_fail    = false;
    app::FileVaultStore store(path, [&should_fail](app::WriteFaultPoint point) {
        return should_fail && point == app::WriteFaultPoint::AfterTempWrite;
    });

    expect(!store.exists(), "new store has no vault");
    auto missing = store.read();
    expect(!missing.has_value(), "reading a missing vault fails");
    if (!missing) {
        expect_error(
            missing.error(),
            app::VaultErrorCode::VaultNotFound,
            "missing vault error"
        );
    }

    const auto first = bytes_from_string("first vault bytes");
    auto first_write = store.write_atomic(first);
    expect(first_write.has_value(), "first atomic write");
    expect(store.exists(), "vault exists after write");
    auto first_read = store.read();
    expect(
        first_read.has_value() && *first_read == first,
        "first atomic write round-trip"
    );

    fs::path temp_path  = path;
    temp_path          += ".tmp";
    expect(!fs::exists(temp_path), "atomic write removes temp file");

    const auto second = bytes_from_string("second vault bytes");
    auto second_write = store.write_atomic(second);
    expect(second_write.has_value(), "overwrite atomic write");
    auto second_read = store.read();
    expect(
        second_read.has_value() && *second_read == second,
        "overwrite atomic write round-trip"
    );

    should_fail       = true;
    const auto third  = bytes_from_string("third vault bytes");
    auto failed_write = store.write_atomic(third);
    expect(!failed_write.has_value(), "injected atomic write failure");
    if (!failed_write) {
        expect_error(
            failed_write.error(),
            app::VaultErrorCode::IoError,
            "injected atomic write error"
        );
    }
    expect(!fs::exists(temp_path), "failed atomic write removes temp file");
    auto after_failure = store.read();
    expect(
        after_failure.has_value() && *after_failure == second,
        "failed atomic write preserves existing vault"
    );

    should_fail       = false;
    const auto fourth = bytes_from_string("fourth vault bytes");
    expect(
        store.write_atomic(fourth).has_value(),
        "atomic write succeeds after clearing fault"
    );

    app::FileVaultStore empty_path_store(fs::path{});
    auto empty_path_write = empty_path_store.write_atomic(first);
    expect(!empty_path_write.has_value(), "empty vault path rejected");
    if (!empty_path_write) {
        expect_error(
            empty_path_write.error(),
            app::VaultErrorCode::InvalidArgument,
            "empty vault path error"
        );
    }
}

void test_vault_service_lifecycle() {
    TempDir dir;
    const fs::path path = dir.path("vault.aus");
    app::FileVaultStore store(path);
    app::VaultService service(store);

    expect(
        service.state() == app::VaultState::Empty,
        "service starts empty without a vault file"
    );
    expect(service.data() == nullptr, "no data while empty");
    expect(service.mutable_data() == nullptr, "no mutable data while empty");

    auto missing_unlock = service.unlock("master-password");
    expect(!missing_unlock.has_value(), "unlock on empty vault fails");
    if (!missing_unlock) {
        expect_error(
            missing_unlock.error(),
            app::VaultErrorCode::VaultNotFound,
            "unlock missing vault error"
        );
    }
    expect(
        service.state() == app::VaultState::Empty,
        "failed unlock leaves service empty"
    );

    constexpr std::string_view kMasterPassword = "master-pass-123";
    auto created = service.create(kMasterPassword, make_service_data(60));
    expect(created.has_value(), "create vault");
    expect(
        service.state() == app::VaultState::Unlocked,
        "created vault is unlocked"
    );
    expect(service.data() != nullptr, "created vault exposes data");
    expect(service.mutable_data() != nullptr, "unlocked vault is mutable");
    if (service.data() != nullptr) {
        expect(service.data()->accounts.size() == 1, "initial account count");
        if (!service.data()->accounts.empty()) {
            expect(
                service.data()->accounts[0].issuer == "DistinctIssuerMarker",
                "initial account issuer"
            );
            expect(
                service.data()->accounts[0].label ==
                    "distinct-label-marker@example.com",
                "initial account label"
            );
            expect(
                bytes_equal(
                    service.data()->accounts[0].secret.bytes(),
                    byte_span("super-secret-bytes-123")
                ),
                "initial account secret"
            );
        }
    }

    const auto first_disk = read_raw(path);
    expect(first_disk.size() > 100, "vault file has container bytes");
    expect(
        std::equal(first_disk.begin(), first_disk.begin() + 4, "AUSV"),
        "vault file starts with AUSV magic"
    );
    expect(
        first_disk[4] == 1 && first_disk[5] == 0,
        "vault file stores format version 1"
    );
    expect(
        !contains_text(first_disk, "DistinctIssuerMarker"),
        "vault file does not contain plaintext issuer"
    );
    expect(
        !contains_text(first_disk, "distinct-label-marker@example.com"),
        "vault file does not contain plaintext label"
    );
    expect(
        !contains_text(first_disk, "super-secret-bytes-123"),
        "vault file does not contain plaintext secret"
    );

    auto duplicate_create = service.create("other", {});
    expect(!duplicate_create.has_value(), "create rejects existing vault");
    if (!duplicate_create) {
        expect_error(
            duplicate_create.error(),
            app::VaultErrorCode::VaultAlreadyExists,
            "existing vault error"
        );
    }
    expect(
        service.state() == app::VaultState::Unlocked,
        "duplicate create keeps vault unlocked"
    );

    auto saved = service.save();
    expect(saved.has_value(), "save unchanged unlocked vault");
    const auto second_disk = read_raw(path);
    expect(second_disk != first_disk, "save writes a fresh container");
    expect(
        !std::equal(
            first_disk.begin() + 44,
            first_disk.begin() + 68,
            second_disk.begin() + 44
        ),
        "save uses a fresh nonce"
    );
    expect(
        std::equal(
            first_disk.begin() + 28,
            first_disk.begin() + 44,
            second_disk.begin() + 28
        ),
        "save keeps the vault salt"
    );

    service.lock();
    expect(
        service.state() == app::VaultState::Locked,
        "lock moves service to locked"
    );
    expect(service.data() == nullptr, "locked service hides data");
    expect(service.mutable_data() == nullptr, "locked service is immutable");
    service.lock();
    expect(
        service.state() == app::VaultState::Locked,
        "locking twice stays locked"
    );
    auto locked_save = service.save();
    expect(!locked_save.has_value(), "save while locked fails");
    if (!locked_save) {
        expect_error(
            locked_save.error(),
            app::VaultErrorCode::Locked,
            "save while locked error"
        );
    }

    const auto before_wrong_unlock = read_raw(path);
    auto wrong_unlock              = service.unlock("not-the-master-password");
    expect(!wrong_unlock.has_value(), "wrong master password fails");
    if (!wrong_unlock) {
        expect_error(
            wrong_unlock.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "wrong master password error"
        );
    }
    expect(
        service.state() == app::VaultState::Locked,
        "wrong password leaves vault locked"
    );
    expect(service.data() == nullptr, "wrong password exposes no data");
    expect(
        read_raw(path) == before_wrong_unlock,
        "wrong password leaves vault file unchanged"
    );

    auto unlocked = service.unlock(kMasterPassword);
    expect(unlocked.has_value(), "unlock with correct master password");
    expect(
        service.state() == app::VaultState::Unlocked,
        "correct unlock enters unlocked state"
    );
    expect(service.data() != nullptr, "unlocked service exposes data");
    if (service.data() != nullptr) {
        expect(
            service.data()->settings.auto_lock_seconds == 60,
            "unlock restores auto-lock setting"
        );
        expect(
            service.data()->accounts.size() == 1,
            "unlock restores account count"
        );
    }

    auto *mutable_data = service.mutable_data();
    expect(mutable_data != nullptr, "mutable data available after unlock");
    if (mutable_data != nullptr) {
        mutable_data->settings.auto_lock_seconds = 15;
        if (!mutable_data->accounts.empty()) {
            mutable_data->accounts[0].label = "Updated Label";
        }
    }
    auto edited_save = service.save();
    expect(edited_save.has_value(), "save edited vault data");
    service.lock();
    auto unlocked_edit = service.unlock(kMasterPassword);
    expect(unlocked_edit.has_value(), "unlock after edit save");
    if (service.data() != nullptr) {
        expect(
            service.data()->settings.auto_lock_seconds == 15,
            "edited auto-lock setting persisted"
        );
        expect(
            !service.data()->accounts.empty() &&
                service.data()->accounts[0].label == "Updated Label",
            "edited account persisted"
        );
    }

    const auto good_disk = read_raw(path);

    auto future_version = good_disk;
    write_u16_le(future_version, 4, 2);
    const fs::path future_path = dir.path("future.aus");
    expect(write_raw(future_path, future_version), "write future vault copy");
    app::FileVaultStore future_store(future_path);
    app::VaultService future_service(future_store);
    expect(
        future_service.state() == app::VaultState::Locked,
        "existing future vault starts locked"
    );
    auto future_unlock = future_service.unlock(kMasterPassword);
    expect(!future_unlock.has_value(), "future vault version rejected");
    if (!future_unlock) {
        expect_error(
            future_unlock.error(),
            app::VaultErrorCode::UnsupportedVersion,
            "future vault version error"
        );
    }
    expect(
        future_service.state() == app::VaultState::Locked,
        "future vault stays locked"
    );
    expect(
        read_raw(future_path) == future_version,
        "future vault file is not modified"
    );

    auto tampered_disk            = good_disk;
    tampered_disk.back()         ^= 0x01U;
    const fs::path tampered_path  = dir.path("tampered.aus");
    expect(
        write_raw(tampered_path, tampered_disk),
        "write tampered vault copy"
    );
    app::FileVaultStore tampered_store(tampered_path);
    app::VaultService tampered_service(tampered_store);
    auto tampered_unlock = tampered_service.unlock(kMasterPassword);
    expect(!tampered_unlock.has_value(), "tampered vault rejected");
    if (!tampered_unlock) {
        expect_error(
            tampered_unlock.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "tampered vault error"
        );
    }
    expect(
        read_raw(tampered_path) == tampered_disk,
        "tampered vault file is not modified"
    );

    auto truncated_disk = good_disk;
    truncated_disk.resize(truncated_disk.size() - 7);
    const fs::path truncated_path = dir.path("truncated.aus");
    expect(
        write_raw(truncated_path, truncated_disk),
        "write truncated vault copy"
    );
    app::FileVaultStore truncated_store(truncated_path);
    app::VaultService truncated_service(truncated_store);
    auto truncated_unlock = truncated_service.unlock(kMasterPassword);
    expect(!truncated_unlock.has_value(), "truncated vault rejected");
    if (!truncated_unlock) {
        expect_error(
            truncated_unlock.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "truncated vault error"
        );
    }
    expect(
        read_raw(truncated_path) == truncated_disk,
        "truncated vault file is not modified"
    );

    const fs::path other_path = dir.path("other.aus");
    app::FileVaultStore other_store(other_path);
    app::VaultService other_service(other_store);
    expect(
        other_service.create(kMasterPassword, make_service_data(60))
            .has_value(),
        "create second vault with same password"
    );
    const auto other_disk = read_raw(other_path);
    expect(
        !std::equal(
            good_disk.begin() + 28,
            good_disk.begin() + 44,
            other_disk.begin() + 28
        ),
        "two vaults created with the same password use distinct salts"
    );
}

void test_auto_lock() {
    using Clock = std::chrono::steady_clock;
    TempDir dir;
    Clock::time_point now = Clock::time_point{} + std::chrono::seconds(1000);

    constexpr std::string_view kPassword = "auto-lock-password";
    app::FileVaultStore store(dir.path("auto-lock.aus"));
    app::VaultService service(store, [&now] { return now; });

    expect(
        service.create(kPassword, make_service_data(30)).has_value(),
        "create vault for auto-lock test"
    );
    expect(!service.auto_lock_if_idle(), "auto-lock does not fire immediately");
    now += std::chrono::seconds(29);
    expect(!service.auto_lock_if_idle(), "auto-lock does not fire early");
    now += std::chrono::seconds(1);
    expect(service.auto_lock_if_idle(), "auto-lock fires at the exact timeout");
    expect(
        service.state() == app::VaultState::Locked,
        "auto-lock locks the vault"
    );
    expect(service.data() == nullptr, "auto-lock wipes in-memory data");
    expect(
        !service.auto_lock_if_idle(),
        "auto-lock is a no-op when already locked"
    );
    auto auto_locked_save = service.save();
    expect(!auto_locked_save.has_value(), "save fails after auto-lock");
    if (!auto_locked_save) {
        expect_error(
            auto_locked_save.error(),
            app::VaultErrorCode::Locked,
            "save after auto-lock error"
        );
    }

    expect(service.unlock(kPassword).has_value(), "unlock after auto-lock");
    now += std::chrono::seconds(29);
    expect(!service.auto_lock_if_idle(), "activity restarts on unlock");
    now += std::chrono::seconds(1);
    expect(service.auto_lock_if_idle(), "auto-lock after unlock timeout");

    expect(
        service.unlock(kPassword).has_value(),
        "unlock before activity test"
    );
    now += std::chrono::seconds(10);
    service.record_activity();
    now += std::chrono::seconds(29);
    expect(!service.auto_lock_if_idle(), "recorded activity resets idle timer");
    now += std::chrono::seconds(1);
    expect(service.auto_lock_if_idle(), "activity timeout locks");

    expect(
        service.unlock(kPassword).has_value(),
        "unlock before clock rollback"
    );
    now -= std::chrono::seconds(5);
    expect(
        !service.auto_lock_if_idle(),
        "clock moving backwards does not auto-lock"
    );
    now += std::chrono::seconds(29);
    expect(
        !service.auto_lock_if_idle(),
        "backwards clock resets idle baseline"
    );
    now += std::chrono::seconds(1);
    expect(
        service.auto_lock_if_idle(),
        "auto-lock after rollback baseline timeout"
    );

    app::FileVaultStore disabled_store(dir.path("auto-lock-disabled.aus"));
    app::VaultService disabled_service(disabled_store, [&now] { return now; });
    expect(
        disabled_service.create(kPassword, make_service_data(0)).has_value(),
        "create vault with auto-lock disabled"
    );
    now += std::chrono::hours(24);
    expect(
        !disabled_service.auto_lock_if_idle(),
        "zero auto-lock timeout disables auto-lock"
    );
    expect(
        disabled_service.state() == app::VaultState::Unlocked,
        "disabled auto-lock stays unlocked"
    );
}

void test_atomic_save_failure() {
    TempDir dir;
    const fs::path path = dir.path("atomic-save.aus");
    bool should_fail    = false;
    app::FileVaultStore store(path, [&should_fail](app::WriteFaultPoint point) {
        return should_fail && point == app::WriteFaultPoint::AfterTempWrite;
    });
    app::VaultService service(store);
    constexpr std::string_view kPassword = "atomic-save-password";

    expect(
        service.create(kPassword, make_service_data(60)).has_value(),
        "create vault for atomic save test"
    );
    const auto initial_disk  = read_raw(path);
    fs::path temp_path       = path;
    temp_path               += ".tmp";

    should_fail = true;
    expect(
        service.mutable_data() != nullptr,
        "mutable data available for failed save"
    );
    if (service.mutable_data() != nullptr &&
        !service.mutable_data()->accounts.empty()) {
        service.mutable_data()->accounts[0].label = "Unsaved Label";
    }
    auto failed_save = service.save();
    expect(!failed_save.has_value(), "injected save failure");
    if (!failed_save) {
        expect_error(
            failed_save.error(),
            app::VaultErrorCode::IoError,
            "injected save failure error"
        );
    }
    expect(
        read_raw(path) == initial_disk,
        "failed save leaves existing vault file unchanged"
    );
    expect(!fs::exists(temp_path), "failed save removes temporary vault file");
    expect(
        service.state() == app::VaultState::Unlocked,
        "failed save keeps vault unlocked"
    );

    service.lock();
    auto old_unlock = service.unlock(kPassword);
    expect(old_unlock.has_value(), "unlock after failed save");
    if (service.data() != nullptr && !service.data()->accounts.empty()) {
        expect(
            service.data()->accounts[0].label ==
                "distinct-label-marker@example.com",
            "failed save did not change persisted data"
        );
    }

    should_fail = false;
    if (service.mutable_data() != nullptr &&
        !service.mutable_data()->accounts.empty()) {
        service.mutable_data()->accounts[0].label = "Persisted Label";
    }
    expect(service.save().has_value(), "save succeeds with fault cleared");
    service.lock();
    expect(service.unlock(kPassword).has_value(), "unlock persisted edit");
    if (service.data() != nullptr && !service.data()->accounts.empty()) {
        expect(
            service.data()->accounts[0].label == "Persisted Label",
            "successful save persists changed data"
        );
    }

    TempDir create_dir;
    const fs::path create_path = create_dir.path("failed-create.aus");
    bool fail_create           = true;
    app::FileVaultStore create_store(
        create_path,
        [&fail_create](app::WriteFaultPoint point) {
            return fail_create && point == app::WriteFaultPoint::AfterTempWrite;
        }
    );
    app::VaultService create_service(create_store);
    auto failed_create = create_service.create(kPassword, {});
    expect(!failed_create.has_value(), "injected vault creation failure");
    if (!failed_create) {
        expect_error(
            failed_create.error(),
            app::VaultErrorCode::IoError,
            "injected vault creation error"
        );
    }
    expect(
        create_service.state() == app::VaultState::Empty,
        "failed creation leaves service empty"
    );
    expect(!create_store.exists(), "failed creation leaves no vault file");
}

} // namespace

int main() {
    try {
        test_secure_bytes();
        test_vault_codec();
        test_vault_crypto();
        test_file_vault_store();
        test_vault_service_lifecycle();
        test_auto_lock();
        test_atomic_save_failure();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
