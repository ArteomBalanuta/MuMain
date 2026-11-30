# HUD upscale

Builds the `hud_hd` texture pack (see `docs/texture-packs.md`): the interface art upscaled with an
AI model, written as marked 2x/4x OZJ/OZT files the client loads instead of the originals. The
originals in `Data/` are never touched; choose **Original** under Options → Interface → Texture
Pack to go back.

## What is in the pack

- **Theme art**: every texture the RmlUi theme (default `legacy`) references, found by scanning its
  RML/RCSS. Sprite sheets are upscaled per `@spritesheet` rect so neighbouring sprites don't bleed;
  tiled textures are wrap-padded so seams stay invisible.
- **The rest of `Data/Interface`** (`--sweep Interface`): art the engine draws itself (window
  panels, minimap frame, buttons, login backgrounds). Skipped: the bitmap font atlases (the model
  redraws glyphs) and `guild`/`flag`, which the game draws on at runtime and shrinks back on load.
- **Cursors** (`cursor_pass.py`): the game draws a cursor at ~48 px (24 units x the UI scale, capped
  at 2x), close to its 32 px original, through a trilinear sampler. The pass solves, by gradient
  descent, for the 2x image whose simulated draw at 48 px is closest to the ideal crisp cursor.
  `--shown <px>` tunes it for another on-screen size.

The bottom bar (`newui_menu*`, skill box, exp bar) and art of 64 px or less are written at 4x, the
rest at 2x. Plain decoration (frames, borders, ornaments, backs, empty buttons, gauges) gets the model's full
output (`--pure-weight`); art that may carry glyphs (the QWER and 1-0 bar strips, labeled buttons, tabs,
titles, login and map-name art, or anything unmatched) is blended 50/50 with a Lanczos upscale (`--ai-weight`), 30% for
textures with numbers or text in their name: the pure model output redraws small baked-in glyphs.

## Setup

- Python with CUDA PyTorch, Pillow, numpy and `spandrel` in `.venv` (ignored by git). Point `PY` at
  another interpreter if you have one.
- The model, `4x-UltraSharp.safetensors` from https://huggingface.co/Kim2091/UltraSharp, in
  `models/` (ignored by git). The `.safetensors` build loads without running code.
- The client's `Data` folder, by default the one the build stages beside `Main.exe`
  (`out/build/windows-x64/src/Release/Data`); set `MU_DATA` for another.

## Use

```
bash tools/hud_upscale/build_all.sh
```

Builds everything into `out/hud_hd` (about 100 s on an RTX 4090), installs it into
`$MU_DATA/TexturePacks/hud_hd` and prints the file count. Restart the client.

- `ozpack.py`: reads and writes OZJ/OZT (byte-identical round trip) and the `MUX` marker.
- `build_pack.py`: the theme scan and the upscaler; `--only`, `--scale4`, `--ai-weight`, `--sweep`,
  `--extra path[:CxR]` (engine-drawn textures, `CxR` frame grids), `--compare out.png`.
- `cursor_pass.py`: the cursors listed in `cursors.txt`.
