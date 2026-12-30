from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools.desktop_assets import generate_fonts


class FontScanTests(unittest.TestCase):
    def test_scan_sorts_fonts_and_derives_identifiers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            fonts_dir = Path(tmp)
            (fonts_dir / "Inter-Regular.ttf").write_bytes(b"regular")
            (fonts_dir / "Inter-Bold.ttf").write_bytes(b"bold")
            (fonts_dir / "Mono-Medium.ttf").write_bytes(b"medium")

            fonts = generate_fonts.scan_fonts(fonts_dir)
            self.assertEqual(
                [(font.family_enum, font.style_enum) for font in fonts],
                [
                    ("kInter", "kBold"),
                    ("kInter", "kRegular"),
                    ("kMono", "kMedium"),
                ],
            )

    def test_invalid_filename_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            fonts_dir = Path(tmp)
            (fonts_dir / "Inter.ttf").write_bytes(b"x")
            with self.assertRaises(ValueError):
                generate_fonts.scan_fonts(fonts_dir)

    def test_missing_directory_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(FileNotFoundError):
                generate_fonts.scan_fonts(Path(tmp) / "missing")

    def test_no_font_files_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(ValueError):
                generate_fonts.scan_fonts(Path(tmp))

    def test_identifier_collision_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            fonts_dir = Path(tmp)
            (fonts_dir / "FooBar-Regular.ttf").write_bytes(b"a")
            (fonts_dir / "Foo_Bar-Regular.ttf").write_bytes(b"b")
            with self.assertRaises(ValueError):
                generate_fonts.scan_fonts(fonts_dir)


class FontGenerateTests(unittest.TestCase):
    def test_generate_writes_header_and_copies_fonts(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fonts_dir = root / "fonts"
            fonts_dir.mkdir()
            (fonts_dir / "Inter-Regular.ttf").write_bytes(b"regular")
            (fonts_dir / "Inter-Bold.ttf").write_bytes(b"bold")

            header = root / "include" / "font_assets.hpp"
            copy_dir = root / "assets" / "fonts"
            generate_fonts.generate(fonts_dir, header, copy_dir)

            text = header.read_text(encoding="utf-8")
            self.assertIn("enum class FontFamily", text)
            self.assertIn("enum class FontStyle", text)
            self.assertIn("    kInter,", text)
            self.assertIn("    kBold,", text)
            self.assertIn("    kRegular,", text)
            self.assertIn(
                '{FontFamily::kInter, FontStyle::kBold, "assets/fonts/Inter-Bold.ttf"},',
                text,
            )
            self.assertLess(
                text.index("FontStyle::kBold"),
                text.index("FontStyle::kRegular"),
            )
            self.assertEqual(
                sorted(path.name for path in copy_dir.iterdir()),
                ["Inter-Bold.ttf", "Inter-Regular.ttf"],
            )
            self.assertEqual((copy_dir / "Inter-Bold.ttf").read_bytes(), b"bold")

    def test_generate_without_copy_dir(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fonts_dir = root / "fonts"
            fonts_dir.mkdir()
            (fonts_dir / "Inter-Regular.ttf").write_bytes(b"regular")
            header = root / "font_assets.hpp"
            generate_fonts.generate(fonts_dir, header)
            self.assertTrue(header.is_file())

    def test_main_cli(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fonts_dir = root / "fonts"
            fonts_dir.mkdir()
            (fonts_dir / "Inter-Regular.ttf").write_bytes(b"regular")
            exit_code = generate_fonts.main(
                [
                    "--fonts-dir",
                    str(fonts_dir),
                    "--out-header",
                    str(root / "font_assets.hpp"),
                ]
            )
            self.assertEqual(exit_code, 0)
            self.assertTrue((root / "font_assets.hpp").is_file())


if __name__ == "__main__":
    unittest.main()
