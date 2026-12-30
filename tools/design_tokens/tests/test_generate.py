from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools.design_tokens import generate

TOKENS = {
    "colors.yaml": """\
light:
  primary: "#005C55"
  on-primary: "#FFFFFF"
dark:
  primary: "#A3FAEF"
  on-primary: "#003733"
""",
    "spacing.yaml": """\
gutter-small: 8px
gutter-medium: 16px
""",
    "rounded.yaml": """\
small: 4px
default: 8px
""",
    "typography.yaml": """\
title-md:
  fontFamily: "Instrument Sans"
  fontSize: 16px
  fontWeight: 600
  lineHeight: 22px
  letterSpacing: -0.1px
mono-sm:
  fontFamily: "Spline Sans Mono"
  fontSize: 13px
  fontWeight: 500
  lineHeight: 18px
  letterSpacing: 0px
""",
    "motion.yaml": """\
motion:
  state-change:
    duration: 120ms
    delay: 0ms
    timingFunction: ease-out
""",
}


def write_tokens(root: Path, overrides: dict[str, str] | None = None) -> Path:
    root.mkdir(parents=True, exist_ok=True)
    data = dict(TOKENS)
    if overrides:
        data.update(overrides)
    for name, content in data.items():
        (root / name).write_text(content, encoding="utf-8", newline="\n")
    return root


class ParserTests(unittest.TestCase):
    def test_parse_px_accepts_numbers_and_px_strings(self) -> None:
        self.assertEqual(generate.parse_px("12px", field="x"), 12.0)
        self.assertEqual(generate.parse_px("-0.5px", field="x"), -0.5)
        self.assertEqual(generate.parse_px(4, field="x"), 4.0)

    def test_parse_px_rejects_other_units(self) -> None:
        with self.assertRaises(ValueError):
            generate.parse_px("12rem", field="x")

    def test_parse_int_px_rejects_fractional_pixels(self) -> None:
        with self.assertRaises(ValueError):
            generate.parse_int_px("12.5px", field="x")

    def test_parse_ms_accepts_integers_and_ms_strings(self) -> None:
        self.assertEqual(generate.parse_ms(0, field="x"), 0)
        self.assertEqual(generate.parse_ms("120ms", field="x"), 120)
        with self.assertRaises(ValueError):
            generate.parse_ms("fast", field="x")

    def test_cpp_enum_names_are_pascal_case(self) -> None:
        self.assertEqual(generate.cpp_enum_name("on-primary"), "kOnPrimary")
        self.assertEqual(generate.cpp_enum_name("extra-large"), "kExtraLarge")


class LoadTests(unittest.TestCase):
    def test_loads_all_token_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tokens = generate.load_tokens(write_tokens(Path(tmp) / "tokens"))
            self.assertEqual(tokens.colors["light"]["primary"], "#005C55")
            self.assertEqual(tokens.spacing, [("gutter-small", 8), ("gutter-medium", 16)])
            self.assertEqual(tokens.rounded, [("small", 4), ("default", 8)])
            self.assertEqual(tokens.typography["title-md"]["fontWeight"], 600)
            self.assertEqual(tokens.motion["state-change"]["durationMs"], 120)

    def test_missing_token_file_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tokens_dir = write_tokens(Path(tmp) / "tokens")
            (tokens_dir / "motion.yaml").unlink()
            with self.assertRaises(FileNotFoundError):
                generate.load_tokens(tokens_dir)

    def test_invalid_color_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tokens_dir = write_tokens(
                Path(tmp) / "tokens",
                {"colors.yaml": "light:\n  primary: teal\n"},
            )
            with self.assertRaises(ValueError):
                generate.load_tokens(tokens_dir)

    def test_duplicate_cpp_identifier_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tokens_dir = write_tokens(
                Path(tmp) / "tokens",
                {
                    "colors.yaml": (
                        "light:\n"
                        '  on-primary: "#FFFFFF"\n'
                        '  on_primary: "#000000"\n'
                    )
                },
            )
            tokens = generate.load_tokens(tokens_dir)
            with self.assertRaises(ValueError):
                generate.render_cpp_palette(tokens)


class GenerateTests(unittest.TestCase):
    def test_generate_writes_deterministic_outputs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tokens_dir = write_tokens(root / "tokens")
            cpp_out = root / "cpp"
            web_out = root / "web"

            written = generate.generate(tokens_dir, cpp_out, web_out)
            names = sorted(path.name for path in written)
            self.assertEqual(
                names,
                [
                    "motion.hpp",
                    "palette.hpp",
                    "rounded.hpp",
                    "spacing.hpp",
                    "tokens.css",
                    "tokens.ts",
                    "typography.hpp",
                ],
            )

            first = {path: path.read_text(encoding="utf-8") for path in written}
            generate.generate(tokens_dir, cpp_out, web_out)
            for path, content in first.items():
                self.assertEqual(path.read_text(encoding="utf-8"), content)

    def test_cpp_outputs_contain_expected_tokens(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cpp_out = root / "cpp"
            generate.generate(write_tokens(root / "tokens"), cpp_out)

            palette = (cpp_out / "palette.hpp").read_text(encoding="utf-8")
            self.assertIn("kLightPrimary,", palette)
            self.assertIn("kDarkOnPrimary,", palette)
            self.assertIn('"#005C55",', palette)

            spacing = (cpp_out / "spacing.hpp").read_text(encoding="utf-8")
            self.assertIn("kGutterSmall,", spacing)
            self.assertIn("    8U,", spacing)

            rounded = (cpp_out / "rounded.hpp").read_text(encoding="utf-8")
            self.assertIn("kDefault,", rounded)

            typography = (cpp_out / "typography.hpp").read_text(encoding="utf-8")
            self.assertIn('"Instrument Sans", 600, 16.0F, 22.0F, -0.1F', typography)

            motion = (cpp_out / "motion.hpp").read_text(encoding="utf-8")
            self.assertIn('120U, 0U, "ease-out"', motion)

    def test_web_outputs_contain_expected_tokens(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            web_out = root / "web"
            generate.generate(write_tokens(root / "tokens"), root / "cpp", web_out)

            css = (web_out / "tokens.css").read_text(encoding="utf-8")
            self.assertIn('[data-theme="dark"] {', css)
            self.assertIn("--color-primary: #005C55;", css)
            self.assertIn("--spacing-gutter-medium: 16px;", css)
            self.assertIn("--motion-state-change-duration: 120ms;", css)

            ts = (web_out / "tokens.ts").read_text(encoding="utf-8")
            self.assertIn('"Instrument Sans"', ts)
            self.assertIn('duration: "120ms"', ts)
            self.assertIn("as const;", ts)

    def test_web_output_is_optional(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cpp_out = root / "cpp"
            written = generate.generate(write_tokens(root / "tokens"), cpp_out)
            self.assertEqual(len(written), 5)
            self.assertFalse((root / "web").exists())

    def test_main_cli_generates_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tokens_dir = write_tokens(root / "tokens")
            exit_code = generate.main(
                [
                    "--tokens",
                    str(tokens_dir),
                    "--cpp-out",
                    str(root / "cpp"),
                    "--web-out",
                    str(root / "web"),
                ]
            )
            self.assertEqual(exit_code, 0)
            self.assertTrue((root / "cpp" / "palette.hpp").is_file())
            self.assertTrue((root / "web" / "tokens.css").is_file())


if __name__ == "__main__":
    unittest.main()
