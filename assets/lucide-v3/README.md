# MagicVision Lucide v3 native source set

The 111 reviewed SVGs and mappings are copied byte-for-byte from the supplied
`MagicVision_Lucide_v3_ALL` library. Missing card and toolbar icons are imported together as
one pinned, integrity-verified supplement from the complete official
`lucide-static@1.72.0` package. `manifest.json` records every SHA-256 and alias.
See `LICENSE_LUCIDE.txt` for ISC/MIT attribution. Actual application logos and
media artwork retain their original application/provider source.

The Magic Community program ships this set as embedded artwork in
`MagicDesktopComposition.exe`. It contains 222 SVGs, with 111 from the supplied
library and 111 from the pinned official package. The folder controls share a
single mapping in `mapping/folder-menu-aliases.json`, covering the standard
grid, dense grid, app drawer, and open-folder button. The same mappings and
source vectors feed all size and DPI variants. The Start menu view selector uses
one matched set from this archive, recorded in `mapping/start-view-aliases.json`.
The toolbar and Dock module picker share `mapping/module-menu-aliases.json`.
The original Lucide and Feather license notices apply to the bundled artwork.

Runtime uses the complete embedded source SVG set through Direct2D SVG, 24×24
viewBox, `currentColor`, stroke 1.75 at actual monitor DPI. No enlarged low-DPI
PNG, per-icon network fetch, or extra card backdrop is needed.

To regenerate the **whole** companion pack in the supplied folder format:

1. Run `tools/dev/materialize-lucide-pack.py <artifact-output>`.
2. Run the source-built `MagicDesktopComposition.exe --export-lucide-pack <artifact-output>`.

This creates all icons (reviewed plus supplement), with SVG and transparent PNG
at strokes 1.50/1.75/2.00, sizes 16/20/24/32/48/64/96/128 px, and PNG DPI folders
for 16/20/24 DIP at 100/125/150/175/200/225/250/300 percent. `raster-export.json`
records the batch count. Build/review outputs stay under `artifacts`, while Git
tracks the canonical vectors, mappings, pinned hashes, and reproducible exporters.

Cards, functional toolbar glyphs and the redesigned menus/system panels use this shared native icon path. Panel
outlines are normalized to 16 DIP; legacy device/audio/view-control names are
mapped to the embedded set. This is not a runtime link to the supplied library.
Custom third-party extension images and unrelated app surfaces are outside this
inventory; this is not a claim that every external application's icon has changed.
