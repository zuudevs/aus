from __future__ import annotations

import tempfile
import unittest
from pathlib import Path
from xml.etree import ElementTree as ET

from tools.desktop_assets import generate_atlas

ROUNDED_YAML = """\
small: 4px
default: 8px
medium: 12px
large: 16px
extra-large: 24px
full: 9999px
"""

ICON_SVG = """\
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 -960 960 960">
  <path d="M480-80 120-440l56-56 264 264v-688h80v688l264-264 56 56Z"/>
</svg>
"""


def make_inputs(root: Path) -> tuple[Path, Path]:
    icons_dir = root / "icons"
    icons_dir.mkdir(parents=True)
    (icons_dir / "add.svg").write_text(ICON_SVG, encoding="utf-8")
    (icons_dir / "close.svg").write_text(ICON_SVG, encoding="utf-8")
    rounded_yaml = root / "rounded.yaml"
    rounded_yaml.write_text(ROUNDED_YAML, encoding="utf-8")
    return icons_dir, rounded_yaml


class RoundedTokenTests(unittest.TestCase):
    def test_loads_required_rounds(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rounded_yaml = Path(tmp) / "rounded.yaml"
            rounded_yaml.write_text(ROUNDED_YAML, encoding="utf-8")
            self.assertEqual(
                generate_atlas.load_rounds(rounded_yaml),
                [
                    ("small", 4),
                    ("default", 8),
                    ("medium", 12),
                    ("large", 16),
                    ("extra_large", 24),
                ],
            )

    def test_missing_round_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rounded_yaml = Path(tmp) / "rounded.yaml"
            rounded_yaml.write_text("small: 4px\ndefault: 8px\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                generate_atlas.load_rounds(rounded_yaml)

    def test_non_pixel_round_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rounded_yaml = Path(tmp) / "rounded.yaml"
            rounded_yaml.write_text(
                ROUNDED_YAML.replace("small: 4px", "small: 4rem"),
                encoding="utf-8",
            )
            with self.assertRaises(ValueError):
                generate_atlas.load_rounds(rounded_yaml)


class AtlasGenerateTests(unittest.TestCase):
    def test_generate_writes_svg_and_header(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            icons_dir, rounded_yaml = make_inputs(root)
            header = root / "include" / "atlas.hpp"
            svg_path = root / "assets" / "atlas.svg"

            generate_atlas.generate(icons_dir, rounded_yaml, header, svg_path)

            header_text = header.read_text(encoding="utf-8")
            self.assertIn("enum class MaterialId", header_text)
            self.assertIn("    kRectSolidSmall0,", header_text)
            self.assertIn("    kRectOutlineExtraLarge4,", header_text)
            self.assertIn("    kTimerFrame60,", header_text)
            self.assertIn("    kIconAdd,", header_text)
            self.assertIn("    kIconClose,", header_text)
            self.assertIn("    Size,", header_text)
            self.assertIn("static_cast<unsigned char>(MaterialId::Size)", header_text)
            self.assertRegex(header_text, r"-?\d+\.\dF")

            # The header must stay free of renderer/windowing dependencies so
            # the SDL-independent UI layer can include it.
            self.assertIn("struct SrcRect", header_text)
            self.assertIn("inline constexpr SrcRect kMaterialSrcRect[]", header_text)
            self.assertNotIn("SDL", header_text)

            svg_root = ET.fromstring(svg_path.read_text(encoding="utf-8"))
            self.assertEqual(svg_root.tag.split("}", 1)[-1], "svg")
            self.assertGreater(int(svg_root.get("width", "0")), 0)
            self.assertGreater(int(svg_root.get("height", "0")), 0)
            self.assertEqual(len(list(svg_root)), 72)

            namespace = "{http://www.w3.org/2000/svg}"
            for path_elem in svg_root.iter(f"{namespace}path"):
                self.assertEqual(path_elem.get("fill"), "#ffffff")

            # Icons are flattened into transformed groups: SDL_image's SVG
            # rasterizer ignores nested <svg> placement and viewBox.
            self.assertEqual(
                [child for child in svg_root if child.tag == f"{namespace}svg"],
                [],
            )
            icon_groups = [
                child for child in svg_root if child.tag == f"{namespace}g"
            ]
            self.assertEqual(len(icon_groups), 2)
            for group in icon_groups:
                transform = group.get("transform", "")
                self.assertRegex(
                    transform,
                    r"^translate\(-?[0-9.]+ -?[0-9.]+\) scale\(0\.1\)$",
                )
                self.assertEqual(len(list(group)), 1)
                self.assertEqual(group[0].tag, f"{namespace}path")

            xs = [
                float(child.get("x", "0"))
                for child in svg_root
                if child.get("x") is not None
            ]
            self.assertTrue(xs)
            self.assertTrue(all(x >= 0 for x in xs))

    def test_icon_group_translates_with_its_cell(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            icon = root / "add.svg"
            icon.write_text(ICON_SVG, encoding="utf-8")
            group = generate_atlas.load_local_icon(icon, 96, "#ffffff")
            self.assertEqual(
                group.get("transform"),
                "translate(0 96) scale(0.1)",
            )
            # Component.translate moves the group by shifting the leading
            # translate, leaving the scale untouched.
            component = generate_atlas.Component(
                name="icon_add",
                element=group,
                w=96,
                h=96,
            )
            component.translate(200, 310)
            self.assertEqual(
                group.get("transform"),
                "translate(200 406) scale(0.1)",
            )

    def test_icon_order_and_count_match_header(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            icons_dir, rounded_yaml = make_inputs(root)
            header = root / "atlas.hpp"
            svg_path = root / "atlas.svg"
            generate_atlas.generate(icons_dir, rounded_yaml, header, svg_path)

            header_text = header.read_text(encoding="utf-8")
            enum_block = header_text.split("enum class MaterialId", 1)[1]
            enum_block = enum_block.split("};", 1)[0]
            enum_names = [
                line.strip().rstrip(",")
                for line in enum_block.splitlines()
                if line.strip().endswith(",")
            ]
            self.assertEqual(enum_names[-1], "Size")
            self.assertEqual(len(enum_names) - 1, 72)
            self.assertIn(
                "static_cast<unsigned char>(MaterialId::Size)",
                header_text,
            )

    def test_missing_icons_directory_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(FileNotFoundError):
                generate_atlas.make_local_icons(Path(tmp) / "missing", 96)

    def test_empty_icons_directory_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(ValueError):
                generate_atlas.make_local_icons(Path(tmp), 96)

    def test_main_cli(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            icons_dir, rounded_yaml = make_inputs(root)
            exit_code = generate_atlas.main(
                [
                    "--icons-dir",
                    str(icons_dir),
                    "--rounded-yaml",
                    str(rounded_yaml),
                    "--out-header",
                    str(root / "atlas.hpp"),
                    "--out-svg",
                    str(root / "atlas.svg"),
                ]
            )
            self.assertEqual(exit_code, 0)
            self.assertTrue((root / "atlas.hpp").is_file())
            self.assertTrue((root / "atlas.svg").is_file())


if __name__ == "__main__":
    unittest.main()
