"""Build the desktop icon and primitive atlas from local assets.

Unlike the previous build script, this generator never downloads icons. It
reads the vendored SVG files from ``--icons-dir`` and the corner-radius tokens
from ``--rounded-yaml`` and emits a deterministic SVG sheet plus a C++ header
with the source rectangles the renderer needs. The header stays free of any
renderer or windowing dependency so the SDL-independent UI layer can use the
material ids and source rectangles directly.
"""

from __future__ import annotations

import argparse
import math
import re
from dataclasses import dataclass, field
from enum import StrEnum
from pathlib import Path
from xml.etree import ElementTree as ET

import yaml

COMPONENT_SIZE = 96
GAP = 4


class Axis(StrEnum):
    HORIZONTAL = "horizontal"
    VERTICAL = "vertical"


class Start(StrEnum):
    LEFT = "left"
    RIGHT = "right"
    TOP = "top"
    BOTTOM = "bottom"


def to_pascal_case(raw: str) -> str:
    parts = [p for p in re.split(r"[^a-zA-Z0-9]+", raw) if p]
    if not parts:
        raise ValueError(f"cannot derive identifier from {raw!r}")
    return "".join(p[0].upper() + p[1:] for p in parts)


def format_component_name(raw: str) -> str:
    if raw.startswith("k") and len(raw) > 1 and raw[1].isupper():
        return raw
    return f"k{to_pascal_case(raw)}"


def format_number(value: float) -> str:
    text = f"{value:.6f}".rstrip("0").rstrip(".")
    return text if text and text != "-0" else "0"


def format_float(value: float) -> str:
    text = format_number(value)
    if "." not in text:
        text += ".0"
    return f"{text}F"


def _set_element_pos(elem: ET.Element, dx: float, dy: float) -> None:
    tag = elem.tag
    if tag in ("rect", "svg", "image"):
        elem.set("x", format_number(float(elem.get("x", "0")) + dx))
        elem.set("y", format_number(float(elem.get("y", "0")) + dy))
    elif tag == "circle":
        elem.set("cx", format_number(float(elem.get("cx", "0")) + dx))
        elem.set("cy", format_number(float(elem.get("cy", "0")) + dy))
    elif tag == "g":
        transform = elem.get("transform", "")
        match = re.match(
            r"translate\(\s*([-+0-9.eE]+)[,\s]+([-+0-9.eE]+)\s*\)(.*)",
            transform,
        )
        if match is None:
            raise ValueError(f"group is missing a leading translate(): {transform!r}")
        tx = float(match.group(1)) + dx
        ty = float(match.group(2)) + dy
        elem.set(
            "transform",
            f"translate({format_number(tx)} {format_number(ty)}){match.group(3)}",
        )


@dataclass
class Component:
    name: str
    element: ET.Element
    w: float
    h: float
    x: float = 0.0
    y: float = 0.0

    def __post_init__(self) -> None:
        self.name = format_component_name(self.name)

    def translate(self, dx: float, dy: float) -> None:
        self.x += dx
        self.y += dy
        _set_element_pos(self.element, dx, dy)


@dataclass
class Container:
    components: list[Component] = field(default_factory=list)
    axis: Axis = Axis.HORIZONTAL
    start: Start = Start.LEFT
    wrap: int = 3
    gap_x: float = 4.0
    gap_y: float = 4.0
    x: float = 0.0
    y: float = 0.0
    w: float = 0.0
    h: float = 0.0

    def layout(self) -> tuple[float, float]:
        if not self.components:
            self.w = 0.0
            self.h = 0.0
            return (0.0, 0.0)

        max_w = 0.0
        max_h = 0.0
        curr_x = 0.0
        curr_y = 0.0
        line_cross = 0.0
        limit = max(1, self.wrap)

        rel_positions: list[tuple[float, float]] = []
        for index, component in enumerate(self.components, start=1):
            rel_positions.append((curr_x, curr_y))

            if self.axis == Axis.HORIZONTAL:
                line_cross = max(line_cross, component.h)
                max_w = max(max_w, curr_x + component.w)
                max_h = max(max_h, curr_y + line_cross)
                if index % limit == 0 and index != len(self.components):
                    curr_x = 0.0
                    curr_y += line_cross + self.gap_y
                    line_cross = 0.0
                else:
                    curr_x += component.w + self.gap_x
            else:
                line_cross = max(line_cross, component.w)
                max_w = max(max_w, curr_x + line_cross)
                max_h = max(max_h, curr_y + component.h)
                if index % limit == 0 and index != len(self.components):
                    curr_y = 0.0
                    curr_x += line_cross + self.gap_x
                    line_cross = 0.0
                else:
                    curr_y += component.h + self.gap_y

        self.w = max_w
        self.h = max_h

        for component, (rel_x, rel_y) in zip(self.components, rel_positions):
            final_x = rel_x
            final_y = rel_y
            if self.axis == Axis.HORIZONTAL and self.start == Start.RIGHT:
                final_x = self.w - rel_x - component.w
            elif self.axis == Axis.VERTICAL and self.start == Start.BOTTOM:
                final_y = self.h - rel_y - component.h
            component.translate(
                self.x + final_x - component.x,
                self.y + final_y - component.y,
            )

        return (self.w, self.h)

    def translate(self, dx: float, dy: float) -> None:
        self.x += dx
        self.y += dy
        for component in self.components:
            component.translate(dx, dy)


@dataclass
class Atlas:
    containers: list[Container] = field(default_factory=list)
    axis: Axis = Axis.VERTICAL
    start: Start = Start.TOP
    gap: float = 4.0
    w: float = 0.0
    h: float = 0.0

    def build_svg(self) -> ET.Element:
        curr_x = 0.0
        curr_y = 0.0
        max_w = 0.0
        max_h = 0.0
        rel_positions: list[tuple[float, float]] = []

        for index, container in enumerate(self.containers):
            width, height = container.layout()
            rel_positions.append((curr_x, curr_y))
            if self.axis == Axis.HORIZONTAL:
                max_w = max(max_w, curr_x + width)
                max_h = max(max_h, height)
                if index < len(self.containers) - 1:
                    curr_x += width + self.gap
            else:
                max_w = max(max_w, width)
                max_h = max(max_h, curr_y + height)
                if index < len(self.containers) - 1:
                    curr_y += height + self.gap

        self.w = max_w
        self.h = max_h
        root = ET.Element(
            "svg",
            attrib={
                "xmlns": "http://www.w3.org/2000/svg",
                "width": str(int(math.ceil(self.w))),
                "height": str(int(math.ceil(self.h))),
            },
        )

        for container, (rel_x, rel_y) in zip(self.containers, rel_positions):
            final_x = rel_x
            final_y = rel_y
            if self.axis == Axis.HORIZONTAL and self.start == Start.RIGHT:
                final_x = self.w - rel_x - container.w
            elif self.axis == Axis.VERTICAL and self.start == Start.BOTTOM:
                final_y = self.h - rel_y - container.h
            container.translate(
                final_x - container.x,
                final_y - container.y,
            )
            for component in container.components:
                root.append(component.element)

        return root

    def iter_components(self) -> list[Component]:
        result: list[Component] = []
        for container in self.containers:
            result.extend(container.components)
        return result


def _strip_namespaces(elem: ET.Element) -> None:
    if elem.tag.startswith("{"):
        elem.tag = elem.tag.split("}", 1)[1]
    for child in elem:
        _strip_namespaces(child)


def load_local_icon(path: Path, size: int, fill: str) -> ET.Element:
    """Flattens a vendored icon into an atlas-positioned group.

    SDL_image's SVG rasterizer ignores ``x``/``y`` and ``viewBox`` on nested
    ``<svg>`` elements (and takes its output size from the first nested one),
    so each icon is emitted as a ``<g>`` with an explicit translate/scale that
    maps its viewBox onto a ``size`` x ``size`` cell. The leading
    ``translate()`` is what ``Component.translate`` adjusts later.
    """
    svg = ET.fromstring(path.read_bytes())
    _strip_namespaces(svg)
    view_box = svg.get("viewBox")
    if view_box is None:
        raise ValueError(f"{path}: missing viewBox")
    parts = [float(value) for value in view_box.replace(",", " ").split()]
    if len(parts) != 4 or parts[2] <= 0 or parts[3] <= 0:
        raise ValueError(f"{path}: invalid viewBox {view_box!r}")
    min_x, min_y, box_width, box_height = parts
    scale = size / box_width
    if abs(box_height * scale - size) > 1e-6:
        raise ValueError(f"{path}: non-square viewBox is not supported")

    group = ET.Element(
        "g",
        attrib={
            "transform": (
                f"translate({format_number(-min_x * scale)} "
                f"{format_number(-min_y * scale)}) "
                f"scale({format_number(scale)})"
            )
        },
    )
    for child in list(svg):
        group.append(child)
    for path_elem in group.iter("path"):
        path_elem.set("fill", fill)
    return group


def make_rounded_rects(
    name_prefix: str,
    rounds: list[tuple[str, int]],
    size: int,
    fill: str,
    stroke: str | None = None,
    stroke_width: float = 0,
) -> list[Component]:
    half_stroke = stroke_width / 2
    rect_size = size - stroke_width
    style = f"fill:{fill}"
    if stroke is not None:
        style += f";stroke:{stroke};stroke-width:{format_number(stroke_width)}px"

    components: list[Component] = []
    for index, (name, radius) in enumerate(rounds):
        elem = ET.Element(
            "rect",
            attrib={
                "width": format_number(rect_size),
                "height": format_number(rect_size),
                "x": format_number(half_stroke),
                "y": format_number(half_stroke),
                "rx": str(radius),
                "ry": str(radius),
                "style": style,
            },
        )
        components.append(
            Component(
                name=f"{name_prefix}_{name}_{index}",
                element=elem,
                w=size,
                h=size,
            )
        )
    return components


def make_timer_indicator_frame(
    name_prefix: str,
    size: int,
    fill: str,
    stroke: str,
    stroke_width: float = 2.5,
    steps: int = 60,
) -> list[Component]:
    half_stroke = stroke_width / 2
    radius = (size / 2) - half_stroke
    circumference = 2 * math.pi * radius
    ratio = 1.0 / steps

    components: list[Component] = []
    for index in range(1, steps + 1):
        elem = ET.Element(
            "circle",
            attrib={
                "r": format_number(radius),
                "cx": format_number(size / 2),
                "cy": format_number(size / 2),
                "stroke-dasharray": (
                    f"{format_number(circumference * ratio * index)} "
                    f"{format_number(circumference)}"
                ),
                "style": (
                    f"fill:{fill};stroke:{stroke};"
                    f"stroke-width:{format_number(stroke_width)}px"
                ),
            },
        )
        components.append(
            Component(
                name=f"{name_prefix}_{index:02d}",
                element=elem,
                w=size,
                h=size,
            )
        )
    return components


def make_local_icons(
    icons_dir: Path,
    size: int,
    fill: str = "#ffffff",
) -> list[Component]:
    if not icons_dir.is_dir():
        raise FileNotFoundError(f"missing icons directory: {icons_dir}")
    icon_paths = sorted(icons_dir.glob("*.svg"))
    if not icon_paths:
        raise ValueError(f"no SVG icons found in {icons_dir}")

    components: list[Component] = []
    for path in icon_paths:
        components.append(
            Component(
                name=f"icon_{path.stem}",
                element=load_local_icon(path, size, fill),
                w=size,
                h=size,
            )
        )
    return components


def load_rounds(rounded_yaml: Path) -> list[tuple[str, int]]:
    data = yaml.safe_load(rounded_yaml.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError(f"{rounded_yaml}: expected a mapping")
    names = ["small", "default", "medium", "large", "extra-large"]
    rounds: list[tuple[str, int]] = []
    for name in names:
        raw = data.get(name)
        if not isinstance(raw, str) or not raw.endswith("px"):
            raise ValueError(f"{rounded_yaml}: missing pixel token {name!r}")
        rounds.append((name.replace("-", "_"), int(raw[:-2])))
    return rounds


def render_header(atlas: Atlas) -> str:
    lines = [
        "// Generated by tools/desktop_assets/generate_atlas.py. Do not edit.",
        "#pragma once",
        "",
        "namespace vars {",
        "",
        "enum class MaterialId : unsigned char {",
    ]
    for component in atlas.iter_components():
        lines.append(f"    {component.name},")
    lines.extend(
        [
            "    Size,",
            "};",
            "",
            "// Source rectangle of one material in the atlas sheet. Kept free of",
            "// any windowing or renderer type so UI code can stay renderer-agnostic.",
            "struct SrcRect {",
            "    float x;",
            "    float y;",
            "    float w;",
            "    float h;",
            "};",
            "",
            "inline constexpr SrcRect kMaterialSrcRect[] = {",
        ]
    )
    for component in atlas.iter_components():
        lines.append(
            "    {"
            f"{format_float(component.x)}, "
            f"{format_float(component.y)}, "
            f"{format_float(component.w)}, "
            f"{format_float(component.h)}"
            "},"
        )
    lines.extend(
        [
            "};",
            "",
            "static_assert(",
            "    sizeof(kMaterialSrcRect) / sizeof(kMaterialSrcRect[0]) ==",
            "        static_cast<unsigned char>(MaterialId::Size),",
            '    "kMaterialSrcRect and MaterialId are out of sync"',
            ");",
            "",
            "} // namespace vars",
            "",
        ]
    )
    return "\n".join(lines)


def generate(
    icons_dir: Path,
    rounded_yaml: Path,
    out_header: Path,
    out_svg: Path,
) -> None:
    rounds = load_rounds(rounded_yaml)

    atlas = Atlas(
        axis=Axis.VERTICAL,
        start=Start.TOP,
        gap=GAP,
        containers=[
            Container(
                components=make_rounded_rects(
                    "rect_solid",
                    rounds,
                    COMPONENT_SIZE,
                    fill="#ffffffff",
                ),
                axis=Axis.HORIZONTAL,
                start=Start.LEFT,
                wrap=3,
                gap_x=GAP,
                gap_y=GAP,
            ),
            Container(
                components=make_rounded_rects(
                    "rect_outline",
                    rounds,
                    COMPONENT_SIZE,
                    fill="#00000000",
                    stroke="#ffffff",
                    stroke_width=1,
                ),
                axis=Axis.HORIZONTAL,
                start=Start.LEFT,
                wrap=3,
                gap_x=GAP,
                gap_y=GAP,
            ),
            Container(
                components=make_timer_indicator_frame(
                    "timer_frame",
                    COMPONENT_SIZE,
                    fill="#00000000",
                    stroke="#ffffff",
                    stroke_width=2.5,
                ),
                axis=Axis.HORIZONTAL,
                start=Start.LEFT,
                wrap=3,
                gap_x=GAP,
                gap_y=GAP,
            ),
            Container(
                components=make_local_icons(icons_dir, COMPONENT_SIZE, fill="#ffffff"),
                axis=Axis.HORIZONTAL,
                start=Start.LEFT,
                wrap=3,
                gap_x=GAP,
                gap_y=GAP,
            ),
        ],
    )

    root = atlas.build_svg()
    out_header.parent.mkdir(parents=True, exist_ok=True)
    out_svg.parent.mkdir(parents=True, exist_ok=True)
    out_header.write_text(render_header(atlas), encoding="utf-8", newline="\n")
    out_svg.write_text(
        ET.tostring(root, encoding="unicode", method="xml"),
        encoding="utf-8",
        newline="\n",
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--icons-dir", required=True, type=Path)
    parser.add_argument("--rounded-yaml", required=True, type=Path)
    parser.add_argument("--out-header", required=True, type=Path)
    parser.add_argument("--out-svg", required=True, type=Path)
    args = parser.parse_args(argv)

    generate(args.icons_dir, args.rounded_yaml, args.out_header, args.out_svg)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
