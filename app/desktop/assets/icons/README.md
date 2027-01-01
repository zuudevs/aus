# Icon atlas sources

The SVGs in this folder are vendored Material Symbols icons. The desktop icon
atlas (`tools/desktop_assets/generate_atlas.py`) rasterizes every `*.svg` here
into `vars/atlas.hpp` + `assets/images/atlas.svg`; it never downloads icons at
build time.

## Provenance

- **Set:** Material Symbols Outlined, weight 400 (the family the desktop
  prototype loads), version v391 as served by `fonts.gstatic.com`.
- **Extraction:** glyph outlines were pulled from the font with `fontTools`
  (`SVGPathPen` behind a y-flip `TransformPen`, matrix `(1, 0, 0, -1, 0, 0)`)
  and wrapped as single-path SVGs in the standard
  `viewBox="0 -960 960 960"` form. This matches the official per-icon SVG
  exports apart from font-version differences in corner rounding.
- **License:** Material Symbols is licensed under the Apache License 2.0
  (https://fonts.google.com/icons); vendoring the outlines is permitted.

## Adding an icon

1. Extract the glyph the same way (same font version, same y-flip) or drop in
   the official SVG export.
2. Keep the `viewBox="0 -960 960 960"` form and a single `<path>`.
3. Rebuild: CMake re-runs the atlas generator when this folder changes, and a
   new `kIcon*` enumerator appears in `vars/atlas.hpp` (sorted by file name).

The icon names map 1:1 to Material Symbols names (e.g. `shield_lock.svg` ->
`vars::MaterialId::kIconShieldLock`). The prototype's icon set is covered by:
`account_balance`, `add`, `close`, `cloud`, `code`, `credit_card`, `dark_mode`,
`delete`, `fingerprint`, `key`, `light_mode`, `lock`, `mail`, `minimize`,
`search`, `shield_lock`, `verified_user` (plus `cloud_done`, kept from the
earlier set even though the product ships a local-only status chip).