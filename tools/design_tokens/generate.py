"""Generate C++ and web design tokens from the YAML sources in design/tokens.

The generated files are deterministic build artifacts and must never be edited
by hand in the build directory.
"""

from __future__ import annotations

import argparse
import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Iterable

import yaml

TOKEN_FILES = ("colors", "spacing", "rounded", "typography", "motion")
IDENTIFIER_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def _words(raw: str) -> list[str]:
    return [part for part in re.split(r"[^A-Za-z0-9]+", raw) if part]


def pascal_case(raw: str) -> str:
    return "".join(part[0].upper() + part[1:] for part in _words(raw))


def cpp_enum_name(raw: str) -> str:
    return f"k{pascal_case(raw)}"


def parse_px(value: Any, *, field: str) -> float:
    if isinstance(value, (int, float)):
        return float(value)
    if not isinstance(value, str) or not value.endswith("px"):
        raise ValueError(f"{field}: expected a pixel value, got {value!r}")
    try:
        return float(value[:-2])
    except ValueError as exc:
        raise ValueError(f"{field}: invalid pixel value {value!r}") from exc


def parse_int_px(value: Any, *, field: str) -> int:
    number = parse_px(value, field=field)
    if not number.is_integer():
        raise ValueError(f"{field}: expected an integer pixel value, got {value!r}")
    return int(number)


def parse_ms(value: Any, *, field: str) -> int:
    if isinstance(value, int):
        return value
    if not isinstance(value, str) or not value.endswith("ms"):
        raise ValueError(f"{field}: expected a millisecond value, got {value!r}")
    try:
        return int(value[:-2])
    except ValueError as exc:
        raise ValueError(f"{field}: invalid millisecond value {value!r}") from exc


def _load_yaml(path: Path) -> Any:
    if not path.is_file():
        raise FileNotFoundError(f"missing token file: {path}")
    with path.open("r", encoding="utf-8") as handle:
        return yaml.safe_load(handle)


def _ensure_mapping(value: Any, *, source: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ValueError(f"{source}: expected a mapping")
    return value


def _check_identifiers(names: Iterable[str], *, source: str) -> None:
    seen: set[str] = set()
    for name in names:
        if name in seen:
            raise ValueError(f"{source}: duplicate generated identifier {name!r}")
        seen.add(name)


def _cpp_float(value: float) -> str:
    text = f"{value:.6f}".rstrip("0")
    if text in ("-0.", "-0"):
        text = "0."
    if text.endswith("."):
        text += "0"
    return f"{text}F"


def _cpp_string(value: str) -> str:
    return json.dumps(value)


def _lines(*chunks: str) -> str:
    return "\n".join(chunks).rstrip() + "\n"


@dataclass(frozen=True)
class Tokens:
    colors: dict[str, dict[str, str]]
    spacing: list[tuple[str, int]]
    rounded: list[tuple[str, int]]
    typography: dict[str, dict[str, Any]]
    motion: dict[str, dict[str, Any]]


def load_tokens(tokens_dir: Path) -> Tokens:
    raw = {
        name: _load_yaml(tokens_dir / f"{name}.yaml")
        for name in TOKEN_FILES
    }

    colors = _ensure_mapping(raw["colors"], source="colors.yaml")
    for mode, entries in colors.items():
        entries = _ensure_mapping(entries, source=f"colors.yaml:{mode}")
        for key, value in entries.items():
            if not isinstance(value, str) or not re.fullmatch(
                r"#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?", value
            ):
                raise ValueError(
                    f"colors.yaml:{mode}.{key}: expected #RRGGBB or #RRGGBBAA"
                )

    spacing_raw = _ensure_mapping(raw["spacing"], source="spacing.yaml")
    spacing = [
        (key, parse_int_px(value, field=f"spacing.yaml:{key}"))
        for key, value in spacing_raw.items()
    ]

    rounded_raw = _ensure_mapping(raw["rounded"], source="rounded.yaml")
    rounded = [
        (key, parse_int_px(value, field=f"rounded.yaml:{key}"))
        for key, value in rounded_raw.items()
    ]

    typography_raw = _ensure_mapping(raw["typography"], source="typography.yaml")
    typography: dict[str, dict[str, Any]] = {}
    for key, value in typography_raw.items():
        entry = _ensure_mapping(value, source=f"typography.yaml:{key}")
        font_family = entry.get("fontFamily")
        font_weight = entry.get("fontWeight")
        if not isinstance(font_family, str) or not font_family:
            raise ValueError(f"typography.yaml:{key}: fontFamily must be a string")
        if not isinstance(font_weight, int):
            raise ValueError(f"typography.yaml:{key}: fontWeight must be an integer")
        typography[key] = {
            "fontFamily": font_family,
            "fontSize": parse_px(entry.get("fontSize"), field=f"typography.yaml:{key}.fontSize"),
            "fontWeight": font_weight,
            "lineHeight": parse_px(
                entry.get("lineHeight"), field=f"typography.yaml:{key}.lineHeight"
            ),
            "letterSpacing": parse_px(
                entry.get("letterSpacing", "0px"),
                field=f"typography.yaml:{key}.letterSpacing",
            ),
        }

    motion_raw = _ensure_mapping(raw["motion"], source="motion.yaml")
    motion_group = _ensure_mapping(motion_raw.get("motion"), source="motion.yaml:motion")
    motion: dict[str, dict[str, Any]] = {}
    for key, value in motion_group.items():
        entry = _ensure_mapping(value, source=f"motion.yaml:{key}")
        timing = entry.get("timingFunction")
        if not isinstance(timing, str) or not timing:
            raise ValueError(f"motion.yaml:{key}: timingFunction must be a string")
        motion[key] = {
            "durationMs": parse_ms(entry.get("duration", 0), field=f"motion.yaml:{key}.duration"),
            "delayMs": parse_ms(entry.get("delay", 0), field=f"motion.yaml:{key}.delay"),
            "timingFunction": timing,
        }

    return Tokens(
        colors={mode: dict(entries) for mode, entries in colors.items()},
        spacing=spacing,
        rounded=rounded,
        typography=typography,
        motion=motion,
    )


def render_cpp_palette(tokens: Tokens) -> str:
    names = [
        cpp_enum_name(f"{mode}-{key}")
        for mode, entries in tokens.colors.items()
        for key in entries
    ]
    _check_identifiers(names, source="colors.yaml")
    enum_lines = "\n".join(f"    {name}," for name in names)
    values = [value for entries in tokens.colors.values() for value in entries.values()]
    value_lines = "\n".join(f"    {_cpp_string(value)}," for value in values)
    return _lines(
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "#pragma once",
        "",
        "namespace vars {",
        "",
        "enum class PaletteId : unsigned char {",
        enum_lines,
        "    Size,",
        "};",
        "",
        "inline constexpr const char* kPalette[] = {",
        value_lines,
        "};",
        "",
        "static_assert(",
        "    sizeof(kPalette) / sizeof(kPalette[0]) ==",
        "        static_cast<unsigned char>(PaletteId::Size),",
        '    "kPalette and PaletteId are out of sync"',
        ");",
        "",
        "} // namespace vars",
    )


def render_cpp_spacing(tokens: Tokens) -> str:
    names = [cpp_enum_name(key) for key, _ in tokens.spacing]
    _check_identifiers(names, source="spacing.yaml")
    enum_lines = "\n".join(f"    {name}," for name in names)
    value_lines = "\n".join(f"    {value}U," for _, value in tokens.spacing)
    return _lines(
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "#pragma once",
        "",
        "namespace vars {",
        "",
        "enum class Spacing : unsigned char {",
        enum_lines,
        "    Size,",
        "};",
        "",
        "inline constexpr unsigned kSpacingInPx[] = {",
        value_lines,
        "};",
        "",
        "static_assert(",
        "    sizeof(kSpacingInPx) / sizeof(kSpacingInPx[0]) ==",
        "        static_cast<unsigned char>(Spacing::Size),",
        '    "kSpacingInPx and Spacing are out of sync"',
        ");",
        "",
        "} // namespace vars",
    )


def render_cpp_rounded(tokens: Tokens) -> str:
    names = [cpp_enum_name(key) for key, _ in tokens.rounded]
    _check_identifiers(names, source="rounded.yaml")
    enum_lines = "\n".join(f"    {name}," for name in names)
    value_lines = "\n".join(f"    {value}U," for _, value in tokens.rounded)
    return _lines(
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "#pragma once",
        "",
        "namespace vars {",
        "",
        "enum class Rounded : unsigned char {",
        enum_lines,
        "    Size,",
        "};",
        "",
        "inline constexpr unsigned kRoundedInPx[] = {",
        value_lines,
        "};",
        "",
        "static_assert(",
        "    sizeof(kRoundedInPx) / sizeof(kRoundedInPx[0]) ==",
        "        static_cast<unsigned char>(Rounded::Size),",
        '    "kRoundedInPx and Rounded are out of sync"',
        ");",
        "",
        "} // namespace vars",
    )


def render_cpp_typography(tokens: Tokens) -> str:
    names = [cpp_enum_name(key) for key in tokens.typography]
    _check_identifiers(names, source="typography.yaml")
    enum_lines = "\n".join(f"    {name}," for name in names)
    value_lines = []
    for entry in tokens.typography.values():
        value_lines.append(
            "    {"
            f"{_cpp_string(entry['fontFamily'])}, {entry['fontWeight']}, "
            f"{_cpp_float(entry['fontSize'])}, {_cpp_float(entry['lineHeight'])}, "
            f"{_cpp_float(entry['letterSpacing'])}"
            "},"
        )
    return _lines(
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "#pragma once",
        "",
        "#include <string_view>",
        "",
        "namespace vars {",
        "",
        "enum class TextStyleId : unsigned char {",
        enum_lines,
        "    Size,",
        "};",
        "",
        "struct TextStyleToken {",
        "    std::string_view family;",
        "    int font_weight;",
        "    float font_size;",
        "    float line_height;",
        "    float letter_spacing;",
        "};",
        "",
        "inline constexpr TextStyleToken kTextStyles[] = {",
        "\n".join(value_lines),
        "};",
        "",
        "static_assert(",
        "    sizeof(kTextStyles) / sizeof(kTextStyles[0]) ==",
        "        static_cast<unsigned char>(TextStyleId::Size),",
        '    "kTextStyles and TextStyleId are out of sync"',
        ");",
        "",
        "} // namespace vars",
    )


def render_cpp_motion(tokens: Tokens) -> str:
    names = [cpp_enum_name(key) for key in tokens.motion]
    _check_identifiers(names, source="motion.yaml")
    enum_lines = "\n".join(f"    {name}," for name in names)
    value_lines = "\n".join(
        "    {"
        f"{entry['durationMs']}U, {entry['delayMs']}U, "
        f"{_cpp_string(entry['timingFunction'])}"
        "},"
        for entry in tokens.motion.values()
    )
    return _lines(
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "#pragma once",
        "",
        "#include <string_view>",
        "",
        "namespace vars {",
        "",
        "enum class MotionId : unsigned char {",
        enum_lines,
        "    Size,",
        "};",
        "",
        "struct MotionToken {",
        "    unsigned duration_ms;",
        "    unsigned delay_ms;",
        "    std::string_view timing_function;",
        "};",
        "",
        "inline constexpr MotionToken kMotionTokens[] = {",
        value_lines,
        "};",
        "",
        "static_assert(",
        "    sizeof(kMotionTokens) / sizeof(kMotionTokens[0]) ==",
        "        static_cast<unsigned char>(MotionId::Size),",
        '    "kMotionTokens and MotionId are out of sync"',
        ");",
        "",
        "} // namespace vars",
    )


def _px(value: float) -> str:
    text = f"{value:.6f}".rstrip("0").rstrip(".")
    return f"{text or '0'}px"


def render_web_css(tokens: Tokens) -> str:
    lines = ["/* Generated by tools/design_tokens/generate.py. Do not edit. */", ""]
    modes = list(tokens.colors.items())
    for index, (mode, entries) in enumerate(modes):
        if index == 0:
            lines.extend([":root,", f'[data-theme="{mode}"] {{'])
        else:
            lines.append(f'[data-theme="{mode}"] {{')
        for key, value in entries.items():
            lines.append(f"  --color-{key}: {value};")
        lines.extend(["}", ""])

    lines.append(":root {")
    for key, value in tokens.spacing:
        lines.append(f"  --spacing-{key}: {value}px;")
    lines.append("")
    for key, value in tokens.rounded:
        lines.append(f"  --radius-{key}: {value}px;")
    lines.append("")
    for key, entry in tokens.typography.items():
        lines.append(f'  --typography-{key}-family: "{entry["fontFamily"]}";')
        lines.append(f"  --typography-{key}-size: {_px(entry['fontSize'])};")
        lines.append(f"  --typography-{key}-weight: {entry['fontWeight']};")
        lines.append(f"  --typography-{key}-line-height: {_px(entry['lineHeight'])};")
        lines.append(
            f"  --typography-{key}-letter-spacing: {_px(entry['letterSpacing'])};"
        )
    lines.append("")
    for key, entry in tokens.motion.items():
        lines.append(f"  --motion-{key}-duration: {entry['durationMs']}ms;")
        lines.append(f"  --motion-{key}-delay: {entry['delayMs']}ms;")
        lines.append(f"  --motion-{key}-timing: {entry['timingFunction']};")
    lines.extend(["}", ""])
    return "\n".join(lines)


def _ts_value(value: Any) -> str:
    return json.dumps(value)


def render_web_ts(tokens: Tokens) -> str:
    lines = [
        "// Generated by tools/design_tokens/generate.py. Do not edit.",
        "",
        "export const colors = {",
    ]
    for mode, entries in tokens.colors.items():
        lines.append(f"  {json.dumps(mode)}: {{")
        for key, value in entries.items():
            lines.append(f"    {json.dumps(key)}: {_ts_value(value)},")
        lines.append("  },")
    lines.extend(["}", "as const;", "", "export const spacing = {"])
    for key, value in tokens.spacing:
        lines.append(f"  {json.dumps(key)}: {json.dumps(f'{value}px')},")
    lines.extend(["}", "as const;", "", "export const rounded = {"])
    for key, value in tokens.rounded:
        lines.append(f"  {json.dumps(key)}: {json.dumps(f'{value}px')},")
    lines.extend(["}", "as const;", "", "export const typography = {"])
    for key, entry in tokens.typography.items():
        lines.extend(
            [
                f"  {json.dumps(key)}: {{",
                f"    fontFamily: {_ts_value(entry['fontFamily'])},",
                f"    fontSize: {_ts_value(_px(entry['fontSize']))},",
                f"    fontWeight: {entry['fontWeight']},",
                f"    lineHeight: {_ts_value(_px(entry['lineHeight']))},",
                f"    letterSpacing: {_ts_value(_px(entry['letterSpacing']))},",
                "  },",
            ]
        )
    lines.extend(["}", "as const;", "", "export const motion = {"])
    for key, entry in tokens.motion.items():
        lines.extend(
            [
                f"  {json.dumps(key)}: {{",
                f"    duration: {_ts_value(f'{entry['durationMs']}ms')},",
                f"    delay: {_ts_value(f'{entry['delayMs']}ms')},",
                f"    timingFunction: {_ts_value(entry['timingFunction'])},",
                "  },",
            ]
        )
    lines.extend(["}", "as const;", ""])
    return "\n".join(lines)


def generate(tokens_dir: Path, cpp_out: Path, web_out: Path | None = None) -> list[Path]:
    tokens = load_tokens(tokens_dir)
    outputs: dict[Path, str] = {
        cpp_out / "palette.hpp": render_cpp_palette(tokens),
        cpp_out / "spacing.hpp": render_cpp_spacing(tokens),
        cpp_out / "rounded.hpp": render_cpp_rounded(tokens),
        cpp_out / "typography.hpp": render_cpp_typography(tokens),
        cpp_out / "motion.hpp": render_cpp_motion(tokens),
    }
    if web_out is not None:
        outputs[web_out / "tokens.css"] = render_web_css(tokens)
        outputs[web_out / "tokens.ts"] = render_web_ts(tokens)

    written: list[Path] = []
    for path, content in outputs.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8", newline="\n")
        written.append(path)
    return written


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tokens", required=True, type=Path)
    parser.add_argument("--cpp-out", required=True, type=Path)
    parser.add_argument("--web-out", type=Path, default=None)
    args = parser.parse_args(argv)

    for output in generate(args.tokens, args.cpp_out, args.web_out):
        print(f"generated {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
