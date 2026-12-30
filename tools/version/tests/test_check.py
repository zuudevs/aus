from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from tools.version import check


def make_repo(
    root: Path,
    *,
    totp: str = "0.1.0",
    abi: str = "1",
    package: str | None = "0.1.0",
    desktop: str = "0.1.0",
) -> None:
    totp_dir = root / "libs" / "totp"
    js_dir = totp_dir / "bindings" / "js"
    desktop_dir = root / "app" / "desktop"
    js_dir.mkdir(parents=True)
    desktop_dir.mkdir(parents=True)

    (totp_dir / "VERSION").write_text(totp + "\n", encoding="utf-8")
    (totp_dir / "ABI_VERSION").write_text(abi + "\n", encoding="utf-8")
    (desktop_dir / "VERSION").write_text(desktop + "\n", encoding="utf-8")
    if package is not None:
        (js_dir / "package.json").write_text(
            json.dumps({"name": "@zuudevs/totp", "version": package}),
            encoding="utf-8",
        )


class RepositoryCheckTests(unittest.TestCase):
    def test_valid_repository_passes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            result = check.check_repository(root)
            self.assertTrue(result.ok, result.errors)
            self.assertEqual(
                result.versions,
                {"totp": "0.1.0", "totp_abi": "1", "desktop": "0.1.0"},
            )

    def test_js_package_must_match_totp_version(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, package="0.2.0")
            result = check.check_repository(root)
            self.assertFalse(result.ok)
            self.assertTrue(
                any("lockstep" in error for error in result.errors),
                result.errors,
            )

    def test_rejects_invalid_semver(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, totp="v0.1.0")
            result = check.check_repository(root)
            self.assertFalse(result.ok)
            self.assertTrue(any("MAJOR.MINOR.PATCH" in error for error in result.errors))

    def test_rejects_invalid_abi(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, abi="0")
            result = check.check_repository(root)
            self.assertFalse(result.ok)
            self.assertTrue(any("positive integer" in error for error in result.errors))

    def test_missing_files_are_reported(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, package=None)
            result = check.check_repository(root)
            self.assertFalse(result.ok)
            self.assertTrue(any("package.json" in error for error in result.errors))


class TagCheckTests(unittest.TestCase):
    def test_totp_tag_matches(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            self.assertEqual(check.check_tag(root, "totp-v0.1.0"), [])

    def test_desktop_tag_matches(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            self.assertEqual(check.check_tag(root, "desktop-v0.1.0"), [])

    def test_mismatched_tag_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            errors = check.check_tag(root, "totp-v0.2.0")
            self.assertTrue(any("does not match" in error for error in errors))

    def test_unknown_tag_prefix_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            errors = check.check_tag(root, "js/0.1.0")
            self.assertTrue(any("unknown release tag" in error for error in errors))


if __name__ == "__main__":
    unittest.main()
