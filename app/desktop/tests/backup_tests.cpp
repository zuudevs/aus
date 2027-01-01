#include <aus/desktop/application/backup_service.hpp>
#include <aus/desktop/application/file_vault_store.hpp>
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

void expect_contains(
    std::string_view text,
    std::string_view needle,
    std::string_view message
) {
    if (text.find(needle) == std::string_view::npos) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected '%.*s' in: '%.*s')\n",
            static_cast<int>(message.size()),
            message.data(),
            static_cast<int>(needle.size()),
            needle.data(),
            static_cast<int>(text.size()),
            text.data()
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

bool bytes_equal(
    std::span<const std::uint8_t> lhs,
    std::span<const std::uint8_t> rhs
) {
    return lhs.size() == rhs.size() &&
           std::equal(lhs.begin(), lhs.end(), rhs.begin());
}

bool contains_bytes(
    std::span<const std::uint8_t> haystack,
    std::span<const std::uint8_t> needle
) {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    return std::search(
               haystack.begin(),
               haystack.end(),
               needle.begin(),
               needle.end()
           ) != haystack.end();
}

bool contains_text(
    const std::vector<std::uint8_t> &haystack,
    std::string_view needle
) {
    return contains_bytes(haystack, byte_span(needle));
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

bool data_equals(const domain::VaultData &lhs, const domain::VaultData &rhs) {
    if (lhs.settings.auto_lock_seconds != rhs.settings.auto_lock_seconds ||
        lhs.accounts.size() != rhs.accounts.size()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.accounts.size(); ++index) {
        if (!account_equals(lhs.accounts[index], rhs.accounts[index])) {
            return false;
        }
    }
    return true;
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

domain::VaultData make_source_data() {
    std::vector<std::uint8_t> max_secret(64);
    std::iota(max_secret.begin(), max_secret.end(), std::uint8_t{0});

    domain::VaultData data{};
    data.settings.auto_lock_seconds = 120;
    data.accounts.push_back(make_account(
        "account-sha1",
        "Acme Corp",
        "alice@example.com",
        {domain::TotpAlgorithm::Sha1, 30, 6},
        byte_span("foobar"),
        domain::AccountCategory::Work
    ));
    data.accounts.push_back(make_account(
        "account-sha256",
        "Issuer \xE2\x98\x95",
        "Caf\xC3\xA9 \xE7\x94\xA8\xE6\x88\xB7",
        {domain::TotpAlgorithm::Sha256, 45, 7},
        byte_span("another-secret-256"),
        domain::AccountCategory::Finance
    ));
    data.accounts.push_back(make_account(
        "account-sha512",
        "Long period",
        "max-secret@example.com",
        {domain::TotpAlgorithm::Sha512, 60, 8},
        max_secret,
        domain::AccountCategory::Personal
    ));
    return data;
}

domain::VaultData make_target_data() {
    domain::VaultData data{};
    data.settings.auto_lock_seconds = 30;
    data.accounts.push_back(make_account(
        "target-account",
        "Target Issuer",
        "target@example.com",
        {domain::TotpAlgorithm::Sha1, 15, 6},
        byte_span("target-secret")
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
                ("aus-backup-tests-" + std::to_string(stamp) + "-" +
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
        if (!input ||
            input.gcount() != static_cast<std::streamsize>(bytes.size())) {
            return {};
        }
    }
    return bytes;
}

void write_raw(const fs::path &path, std::string_view text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
}

bool header_range_differs(
    const std::vector<std::uint8_t> &lhs,
    const std::vector<std::uint8_t> &rhs,
    std::size_t offset,
    std::size_t length
) {
    if (lhs.size() < offset + length || rhs.size() < offset + length) {
        return false;
    }
    return !std::equal(
        lhs.begin() + static_cast<std::ptrdiff_t>(offset),
        lhs.begin() + static_cast<std::ptrdiff_t>(offset + length),
        rhs.begin() + static_cast<std::ptrdiff_t>(offset)
    );
}

constexpr std::string_view kMasterPassword = "master-password-1";
constexpr std::string_view kTargetPassword = "target-master-2";
constexpr std::string_view kBackupPassword = "backup-password-3";
constexpr std::string_view kOtherPassword  = "other-password-4";

void test_export_requires_unlocked_and_confirmed_password() {
    TempDir dir;
    const fs::path vault_path = dir.path("vault.aus");
    app::FileVaultStore store(vault_path);
    app::VaultService vault(store);
    app::BackupService backup(vault);

    auto empty_export = backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(!empty_export.has_value(), "export fails while vault is empty");
    if (!empty_export) {
        expect_error(
            empty_export.error(),
            app::VaultErrorCode::Locked,
            "empty vault export error"
        );
    }

    expect(
        vault.create(kMasterPassword, make_source_data()).has_value(),
        "create source vault"
    );

    auto empty_password = backup.export_bytes("", "");
    expect(!empty_password.has_value(), "empty backup password rejected");
    if (!empty_password) {
        expect_error(
            empty_password.error(),
            app::VaultErrorCode::InvalidArgument,
            "empty backup password error"
        );
        expect_contains(
            empty_password.error().message,
            "password",
            "empty backup password message"
        );
    }

    auto mismatch = backup.export_bytes(kBackupPassword, kOtherPassword);
    expect(!mismatch.has_value(), "backup password mismatch rejected");
    if (!mismatch) {
        expect_error(
            mismatch.error(),
            app::VaultErrorCode::InvalidArgument,
            "mismatched backup password error"
        );
        expect_contains(
            mismatch.error().message,
            "confirmation",
            "mismatched backup password message"
        );
    }

    const fs::path destination = dir.path("existing-backup.aus");
    write_raw(destination, "original file contents");
    auto failed_export =
        backup.export_to_file(destination, kBackupPassword, kOtherPassword);
    expect(!failed_export.has_value(), "file export with mismatch fails");
    if (!failed_export) {
        expect_error(
            failed_export.error(),
            app::VaultErrorCode::InvalidArgument,
            "failed file export error"
        );
    }
    expect(
        read_raw(destination) == bytes_from_string("original file contents"),
        "failed export leaves destination unchanged"
    );
    expect(
        !fs::exists(fs::path(destination) += ".tmp"),
        "failed export leaves no temporary file"
    );

    vault.lock();
    auto locked_export = backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(!locked_export.has_value(), "locked vault export fails");
    if (!locked_export) {
        expect_error(
            locked_export.error(),
            app::VaultErrorCode::Locked,
            "locked vault export error"
        );
    }
    auto locked_file_export = backup.export_to_file(
        dir.path("locked-backup.aus"),
        kBackupPassword,
        kBackupPassword
    );
    expect(!locked_file_export.has_value(), "locked file export fails");
    expect(
        !fs::exists(dir.path("locked-backup.aus")),
        "locked export creates no file"
    );

    expect(
        vault.unlock(kMasterPassword).has_value(),
        "unlock before valid export"
    );
    expect(
        backup.export_bytes(kBackupPassword, kBackupPassword).has_value(),
        "valid export succeeds after unlock"
    );
}

void test_backup_roundtrip_and_privacy() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    app::BackupService backup(vault);

    const domain::VaultData source_data = make_source_data();
    expect(
        vault.create(kMasterPassword, domain::clone_vault_data(source_data))
            .has_value(),
        "create source vault for round-trip"
    );

    auto first_result = backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(first_result.has_value(), "first backup export");
    if (!first_result) {
        return;
    }
    auto second_result = backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(second_result.has_value(), "second backup export");
    if (!second_result) {
        return;
    }

    const std::vector<std::uint8_t> &first  = *first_result;
    const std::vector<std::uint8_t> &second = *second_result;

    expect(first.size() > 76 + 16, "backup has header and ciphertext");
    expect(
        std::equal(first.begin(), first.begin() + 4, "AUSB"),
        "backup uses AUSB magic"
    );
    expect(
        first[4] == 1 && first[5] == 0,
        "backup header stores format version 1"
    );

    expect(first != second, "two exports differ");
    expect(
        header_range_differs(first, second, 28, app::kVaultSaltBytes),
        "each export has a fresh salt"
    );
    expect(
        header_range_differs(first, second, 44, app::kVaultNonceBytes),
        "each export has a fresh nonce"
    );

    const std::array<std::string_view, 8> secrets_to_hide{{
        "Acme Corp",
        "alice@example.com",
        "foobar",
        "MZXW6YTBOI",
        "Zm9vYmFy",
        "i\xE2\x98\x95",
        "Caf\xC3\xA9 \xE7\x94\xA8\xE6\x88\xB7",
        "max-secret@example.com",
    }};
    for (const std::string_view marker : secrets_to_hide) {
        expect(
            !contains_text(first, marker),
            "backup bytes contain no plaintext metadata or secret"
        );
    }
    std::vector<std::uint8_t> max_secret(64);
    std::iota(max_secret.begin(), max_secret.end(), std::uint8_t{0});
    expect(
        !contains_bytes(first, max_secret),
        "backup bytes contain no raw binary secret"
    );

    auto read_back = backup.read_bytes(first, kBackupPassword);
    expect(read_back.has_value(), "read backup with backup password");
    if (read_back) {
        expect(
            data_equals(*read_back, source_data),
            "backup round-trip preserves settings and all account fields"
        );
    }

    auto wrong_password = backup.read_bytes(first, kMasterPassword);
    expect(!wrong_password.has_value(), "master password does not open backup");
    if (!wrong_password) {
        expect_error(
            wrong_password.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "wrong backup password error"
        );
    }

    auto opened =
        app::open_container(app::ContainerKind::Backup, first, kBackupPassword);
    expect(opened.has_value(), "backup container opens directly");
    if (opened) {
        expect(
            opened->material.salt ==
                [&] {
                    std::array<std::uint8_t, app::kVaultSaltBytes> salt{};
                    std::copy_n(first.begin() + 28, salt.size(), salt.begin());
                    return salt;
                }(),
            "backup header carries the derived salt"
        );
    }
}

void test_import_rejections_leave_vault_unchanged() {
    TempDir dir;
    app::FileVaultStore source_store(dir.path("source.aus"));
    app::VaultService source_vault(source_store);
    app::BackupService source_backup(source_vault);
    expect(
        source_vault.create(kMasterPassword, make_source_data()).has_value(),
        "create source vault for import rejection"
    );
    auto exported =
        source_backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(exported.has_value(), "export source backup for rejection");
    if (!exported) {
        return;
    }
    const std::vector<std::uint8_t> &valid_backup = *exported;

    const fs::path target_path = dir.path("target.aus");
    app::FileVaultStore target_store(target_path);
    app::VaultService target_vault(target_store);
    app::BackupService target_backup(target_vault);
    const domain::VaultData target_data = make_target_data();
    expect(
        target_vault
            .create(kTargetPassword, domain::clone_vault_data(target_data))
            .has_value(),
        "create target vault"
    );
    const auto disk_before = read_raw(target_path);
    expect(!disk_before.empty(), "target vault file exists");

    auto expect_rejected = [&](std::span<const std::uint8_t> candidate,
                               std::string_view password,
                               app::VaultErrorCode expected,
                               std::string_view label) {
        auto result = target_backup.import_bytes(candidate, password);
        expect(!result.has_value(), label);
        if (!result) {
            expect_error(result.error(), expected, label);
        }
        expect(read_raw(target_path) == disk_before, label);
        expect(
            target_vault.data() != nullptr &&
                data_equals(*target_vault.data(), target_data),
            label
        );
    };

    expect_rejected(
        valid_backup,
        kOtherPassword,
        app::VaultErrorCode::AuthenticationFailed,
        "wrong backup password rejected"
    );
    expect_rejected(
        valid_backup,
        {},
        app::VaultErrorCode::InvalidArgument,
        "empty backup password rejected on import"
    );
    expect_rejected(
        valid_backup,
        kMasterPassword,
        app::VaultErrorCode::AuthenticationFailed,
        "source master password rejected for backup"
    );

    auto truncated = valid_backup;
    truncated.pop_back();
    expect_rejected(
        truncated,
        kBackupPassword,
        app::VaultErrorCode::AuthenticationFailed,
        "truncated backup rejected"
    );

    auto tampered_ciphertext    = valid_backup;
    tampered_ciphertext.back() ^= 0x01U;
    expect_rejected(
        tampered_ciphertext,
        kBackupPassword,
        app::VaultErrorCode::AuthenticationFailed,
        "tampered backup ciphertext rejected"
    );

    auto tampered_salt  = valid_backup;
    tampered_salt[28]  ^= 0x80U;
    expect_rejected(
        tampered_salt,
        kBackupPassword,
        app::VaultErrorCode::AuthenticationFailed,
        "tampered backup salt rejected"
    );

    auto tampered_magic = valid_backup;
    tampered_magic[3]   = static_cast<std::uint8_t>('V');
    expect_rejected(
        tampered_magic,
        kBackupPassword,
        app::VaultErrorCode::InvalidFormat,
        "vault container rejected as backup"
    );

    auto future_version = valid_backup;
    future_version[4]   = 2;
    expect_rejected(
        future_version,
        kBackupPassword,
        app::VaultErrorCode::UnsupportedVersion,
        "future backup version rejected"
    );

    target_vault.lock();
    auto locked_import =
        target_backup.import_bytes(valid_backup, kBackupPassword);
    expect(!locked_import.has_value(), "import fails while vault is locked");
    if (!locked_import) {
        expect_error(
            locked_import.error(),
            app::VaultErrorCode::Locked,
            "locked import error"
        );
    }
    expect(read_raw(target_path) == disk_before, "locked import leaves disk");

    expect(
        target_vault.unlock(kTargetPassword).has_value(),
        "target vault unlocks after rejected imports"
    );
    expect(
        target_vault.data() != nullptr &&
            data_equals(*target_vault.data(), target_data),
        "rejected imports leave vault data unchanged"
    );
}

void test_import_replaces_vault_transactionally() {
    TempDir dir;
    app::FileVaultStore source_store(dir.path("source.aus"));
    app::VaultService source_vault(source_store);
    app::BackupService source_backup(source_vault);
    const domain::VaultData source_data = make_source_data();
    expect(
        source_vault
            .create(kMasterPassword, domain::clone_vault_data(source_data))
            .has_value(),
        "create source vault for replacement"
    );
    auto exported =
        source_backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(exported.has_value(), "export backup for replacement");
    if (!exported) {
        return;
    }

    const fs::path target_path = dir.path("target.aus");
    bool fail_writes           = false;
    app::FileVaultStore target_store(
        target_path,
        [&fail_writes](app::WriteFaultPoint point) {
            return fail_writes && point == app::WriteFaultPoint::AfterTempWrite;
        }
    );
    app::VaultService target_vault(target_store);
    app::BackupService target_backup(target_vault);
    const domain::VaultData target_data = make_target_data();
    expect(
        target_vault
            .create(kTargetPassword, domain::clone_vault_data(target_data))
            .has_value(),
        "create target vault for replacement"
    );
    const auto disk_before = read_raw(target_path);

    fail_writes        = true;
    auto failed_import = target_backup.import_bytes(*exported, kBackupPassword);
    expect(!failed_import.has_value(), "injected import write failure");
    if (!failed_import) {
        expect_error(
            failed_import.error(),
            app::VaultErrorCode::IoError,
            "failed import write error"
        );
    }
    expect(read_raw(target_path) == disk_before, "failed import leaves disk");
    expect(
        target_vault.data() != nullptr &&
            data_equals(*target_vault.data(), target_data),
        "failed import leaves memory unchanged"
    );
    expect(
        target_vault.unlocked(),
        "vault remains unlocked after failed import"
    );
    fs::path temp_path  = target_path;
    temp_path          += ".tmp";
    expect(!fs::exists(temp_path), "failed import removes temp file");

    fail_writes   = false;
    auto imported = target_backup.import_bytes(*exported, kBackupPassword);
    expect(imported.has_value(), "valid import succeeds");
    expect(
        target_vault.data() != nullptr &&
            data_equals(*target_vault.data(), source_data),
        "import replaces memory with all backup data"
    );
    const auto disk_after = read_raw(target_path);
    expect(disk_after != disk_before, "import rewrites vault file");
    expect(
        std::equal(disk_after.begin(), disk_after.begin() + 4, "AUSV"),
        "imported vault remains an AUSV container"
    );
    expect(!fs::exists(temp_path), "successful import removes temp file");

    target_vault.lock();
    expect(
        target_vault.unlock(kTargetPassword).has_value(),
        "imported vault opens with current master password"
    );
    expect(
        target_vault.data() != nullptr &&
            data_equals(*target_vault.data(), source_data),
        "imported data persists under current master key"
    );

    target_vault.lock();
    auto source_master_unlock = target_vault.unlock(kMasterPassword);
    expect(
        !source_master_unlock.has_value(),
        "source master password does not unlock target vault"
    );
    if (!source_master_unlock) {
        expect_error(
            source_master_unlock.error(),
            app::VaultErrorCode::AuthenticationFailed,
            "source master password rejected"
        );
    }
    auto backup_password_unlock = target_vault.unlock(kBackupPassword);
    expect(
        !backup_password_unlock.has_value(),
        "backup password is not the vault master password"
    );
    expect(
        target_vault.unlock(kTargetPassword).has_value(),
        "target master password still works after failed unlocks"
    );
}

void test_backup_files() {
    TempDir dir;
    app::FileVaultStore source_store(dir.path("source.aus"));
    app::VaultService source_vault(source_store);
    app::BackupService source_backup(source_vault);
    const domain::VaultData source_data = make_source_data();
    expect(
        source_vault
            .create(kMasterPassword, domain::clone_vault_data(source_data))
            .has_value(),
        "create source vault for file backup"
    );

    const fs::path backup_path = dir.path("exports/nested/backup.aus");
    auto exported              = source_backup.export_to_file(
        backup_path,
        kBackupPassword,
        kBackupPassword
    );
    expect(exported.has_value(), "export backup to nested file");
    if (!exported) {
        return;
    }
    const auto disk_backup = read_raw(backup_path);
    expect(disk_backup.size() > 76 + 16, "backup file has container bytes");
    expect(
        std::equal(disk_backup.begin(), disk_backup.begin() + 4, "AUSB"),
        "backup file starts with AUSB magic"
    );
    fs::path temp_path  = backup_path;
    temp_path          += ".tmp";
    expect(!fs::exists(temp_path), "successful file export removes temp file");

    auto read_back = source_backup.read_file(backup_path, kBackupPassword);
    expect(read_back.has_value(), "read backup file");
    if (read_back) {
        expect(
            data_equals(*read_back, source_data),
            "backup file round-trip matches source data"
        );
    }

    auto replaced = source_backup.export_to_file(
        backup_path,
        kOtherPassword,
        kOtherPassword
    );
    expect(replaced.has_value(), "overwrite backup file with new password");
    expect(read_raw(backup_path) != disk_backup, "overwritten backup differs");
    auto old_password_read =
        source_backup.read_file(backup_path, kBackupPassword);
    expect(
        !old_password_read.has_value(),
        "previous backup password no longer opens overwritten file"
    );

    const fs::path target_path = dir.path("target.aus");
    app::FileVaultStore target_store(target_path);
    app::VaultService target_vault(target_store);
    app::BackupService target_backup(target_vault);
    const domain::VaultData target_data = make_target_data();
    expect(
        target_vault
            .create(kTargetPassword, domain::clone_vault_data(target_data))
            .has_value(),
        "create target vault for file import"
    );
    const auto disk_before = read_raw(target_path);

    auto missing_import =
        target_backup.import_from_file(dir.path("missing.aus"), kOtherPassword);
    expect(!missing_import.has_value(), "missing backup file rejected");
    if (!missing_import) {
        expect_error(
            missing_import.error(),
            app::VaultErrorCode::VaultNotFound,
            "missing backup file error"
        );
    }
    expect(read_raw(target_path) == disk_before, "missing file leaves vault");

    auto wrong_import =
        target_backup.import_from_file(backup_path, kBackupPassword);
    expect(!wrong_import.has_value(), "wrong password file import fails");
    expect(
        read_raw(target_path) == disk_before,
        "wrong file import leaves vault"
    );

    auto imported = target_backup.import_from_file(backup_path, kOtherPassword);
    expect(imported.has_value(), "valid backup file import succeeds");
    expect(
        target_vault.data() != nullptr &&
            data_equals(*target_vault.data(), source_data),
        "file import replaces vault with backup data"
    );
}

void test_authenticated_invalid_payloads_rejected() {
    TempDir dir;
    const fs::path target_path = dir.path("target.aus");
    app::FileVaultStore target_store(target_path);
    app::VaultService target_vault(target_store);
    app::BackupService target_backup(target_vault);
    const domain::VaultData target_data = make_target_data();
    expect(
        target_vault
            .create(kTargetPassword, domain::clone_vault_data(target_data))
            .has_value(),
        "create target vault for payload validation"
    );
    const auto disk_before = read_raw(target_path);

    auto material = app::create_key_material(kBackupPassword);
    expect(material.has_value(), "create key material for crafted backups");
    if (!material) {
        return;
    }

    struct InvalidBackup {
        std::string_view payload;
        std::string_view expected_message;
        std::string_view label;
    };
    const std::array<InvalidBackup, 3> invalid_backups{{
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"same-id","issuer":"Issuer A","label":"a","secret":"Zm9v","algorithm":"SHA1","digits":6,"period":30},{"id":"same-id","issuer":"Issuer B","label":"b","secret":"Zm9v","algorithm":"SHA1","digits":6,"period":30}]})",
            "unique",
            "duplicate account ids rejected",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"id-1","issuer":"   ","label":"label","secret":"Zm9v","algorithm":"SHA1","digits":6,"period":30}]})",
            "blank",
            "blank issuer rejected",
        },
        {
            R"({"version":1,"settings":{"auto_lock_seconds":300},"accounts":[{"id":"id-1","issuer":"Issuer","label":"bad\u0001label","secret":"Zm9v","algorithm":"SHA1","digits":6,"period":30}]})",
            "control",
            "control character in label rejected",
        },
    }};

    for (const auto &entry : invalid_backups) {
        auto sealed = app::seal_container(
            app::ContainerKind::Backup,
            byte_span(entry.payload),
            *material
        );
        expect(sealed.has_value(), "seal crafted backup");
        if (!sealed) {
            continue;
        }

        auto read_result = target_backup.read_bytes(*sealed, kBackupPassword);
        expect(!read_result.has_value(), entry.label);
        if (!read_result) {
            expect_error(
                read_result.error(),
                app::VaultErrorCode::SerializationError,
                entry.label
            );
            expect_contains(
                read_result.error().message,
                entry.expected_message,
                entry.label
            );
        }

        auto import_result =
            target_backup.import_bytes(*sealed, kBackupPassword);
        expect(!import_result.has_value(), entry.label);
        if (!import_result) {
            expect_error(
                import_result.error(),
                app::VaultErrorCode::SerializationError,
                entry.label
            );
        }
        expect(read_raw(target_path) == disk_before, entry.label);
        expect(
            target_vault.data() != nullptr &&
                data_equals(*target_vault.data(), target_data),
            entry.label
        );
    }

    domain::VaultData duplicate_data = make_source_data();
    duplicate_data.accounts.push_back(
        domain::clone_account(duplicate_data.accounts.front())
    );
    const fs::path invalid_path = dir.path("invalid.aus");
    app::FileVaultStore invalid_store(invalid_path);
    app::VaultService invalid_vault(invalid_store);
    expect(
        invalid_vault
            .create(kTargetPassword, domain::clone_vault_data(duplicate_data))
            .has_value(),
        "create vault with duplicated ids for export check"
    );
    app::BackupService invalid_backup(invalid_vault);
    auto invalid_export =
        invalid_backup.export_bytes(kBackupPassword, kBackupPassword);
    expect(
        !invalid_export.has_value(),
        "export rejects in-memory vault with duplicate ids"
    );
    if (!invalid_export) {
        expect_error(
            invalid_export.error(),
            app::VaultErrorCode::SerializationError,
            "invalid in-memory export error"
        );
        expect_contains(
            invalid_export.error().message,
            "unique",
            "invalid in-memory export message"
        );
    }
}

} // namespace

int main() {
    try {
        test_export_requires_unlocked_and_confirmed_password();
        test_backup_roundtrip_and_privacy();
        test_import_rejections_leave_vault_unchanged();
        test_import_replaces_vault_transactionally();
        test_backup_files();
        test_authenticated_invalid_payloads_rejected();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
