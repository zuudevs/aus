"""Validate repository version files and release tags.

Release artifacts are versioned independently:

* TOTP core: ``libs/totp/VERSION`` (SemVer) + ``libs/totp/ABI_VERSION`` (integer).
  The ``@zuudevs/totp`` JavaScript package is released in lockstep with it.
* Desktop app: ``app/desktop/VERSION`` (SemVer).

The repository root and ``vcpkg.json`` are not release artifacts.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

SEMVER_RE = re.compile(r"^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$")
ABI_RE = re.compile(r"^[1-9]\d*$")


@dataclass
class CheckResult:
    versions: dict[str, str] = field(default_factory=dict)
    errors: list[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.errors


def _read_text(path: Path) -> str:
    if not path.is_file():
        raise FileNotFoundError(f"missing version file: {path}")
    return path.read_text(encoding="utf-8").strip()


def read_semver(path: Path) -> str:
    value = _read_text(path)
    if not SEMVER_RE.fullmatch(value):
        raise ValueError(
            f"{path}: expected MAJOR.MINOR.PATCH without a leading 'v', got {value!r}"
        )
    return value


def read_abi(path: Path) -> str:
    value = _read_text(path)
    if not ABI_RE.fullmatch(value):
        raise ValueError(f"{path}: expected a positive integer, got {value!r}")
    return value


def read_package_version(path: Path) -> str:
    if not path.is_file():
        raise FileNotFoundError(f"missing package.json: {path}")
    data = json.loads(path.read_text(encoding="utf-8"))
    version = data.get("version")
    if not isinstance(version, str):
        raise ValueError(f"{path}: missing string 'version' field")
    return version


def check_repository(root: Path) -> CheckResult:
    result = CheckResult()
    totp_dir = root / "libs" / "totp"
    package_json = totp_dir / "bindings" / "js" / "package.json"
    desktop_dir = root / "app" / "desktop"

    try:
        totp_version = read_semver(totp_dir / "VERSION")
        result.versions["totp"] = totp_version
    except (OSError, ValueError) as error:
        result.errors.append(str(error))
        totp_version = None

    try:
        result.versions["totp_abi"] = read_abi(totp_dir / "ABI_VERSION")
    except (OSError, ValueError) as error:
        result.errors.append(str(error))

    try:
        package_version = read_package_version(package_json)
        if totp_version is not None and package_version != totp_version:
            result.errors.append(
                "libs/totp/bindings/js/package.json version "
                f"{package_version!r} does not match libs/totp/VERSION "
                f"{totp_version!r}; the JavaScript package must stay in lockstep"
            )
        elif not SEMVER_RE.fullmatch(package_version):
            result.errors.append(
                f"{package_json}: invalid SemVer version {package_version!r}"
            )
    except (OSError, ValueError, json.JSONDecodeError) as error:
        result.errors.append(str(error))

    try:
        result.versions["desktop"] = read_semver(desktop_dir / "VERSION")
    except (OSError, ValueError) as error:
        result.errors.append(str(error))

    return result


def check_tag(root: Path, tag: str) -> list[str]:
    result = check_repository(root)
    errors = list(result.errors)

    if tag.startswith("totp-v"):
        expected = result.versions.get("totp")
        if expected is not None and tag != f"totp-v{expected}":
            errors.append(
                f"tag {tag!r} does not match libs/totp/VERSION ({expected}); "
                f"expected 'totp-v{expected}'"
            )
    elif tag.startswith("desktop-v"):
        expected = result.versions.get("desktop")
        if expected is not None and tag != f"desktop-v{expected}":
            errors.append(
                f"tag {tag!r} does not match app/desktop/VERSION ({expected}); "
                f"expected 'desktop-v{expected}'"
            )
    else:
        errors.append(
            f"unknown release tag {tag!r}; expected 'totp-vX.Y.Z' or "
            "'desktop-vX.Y.Z'"
        )

    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="repository root (default: inferred from this script)",
    )
    parser.add_argument(
        "--tag",
        default=None,
        help="release tag to validate against the matching artifact version",
    )
    args = parser.parse_args(argv)

    if args.tag is not None:
        errors = check_tag(args.root, args.tag)
        if errors:
            for error in errors:
                print(f"error: {error}", file=sys.stderr)
            return 1
        print(f"tag {args.tag} matches the repository version")
        return 0

    result = check_repository(args.root)
    if not result.ok:
        for error in result.errors:
            print(f"error: {error}", file=sys.stderr)
        return 1

    print(
        "versions ok: "
        f"totp={result.versions['totp']} "
        f"(ABI {result.versions['totp_abi']}), "
        f"desktop={result.versions['desktop']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
