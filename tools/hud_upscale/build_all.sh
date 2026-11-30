#!/usr/bin/env bash
# Full hud_hd pack: legacy theme art + every Interface texture, then the cursors on their own pass
# (cursor_pass.py: pure AI + sharpening at 2x, since the game draws them at ~48 px). Installs into the client.
set -euo pipefail
cd "$(dirname "$0")"
PY=${PY:-.venv/Scripts/python.exe}
OUT=out/hud_hd
MU_DATA=${MU_DATA:-../../out/build/windows-x64/src/Release/Data}
export MU_DATA
CLIENT_PACK="$MU_DATA/TexturePacks/hud_hd"

rm -rf "$OUT"
$PY build_pack.py "$OUT" --scale4 newui_menu,newui_skillbox,newui_exbar --sweep Interface
$PY cursor_pass.py "$OUT"

mkdir -p "$CLIENT_PACK"
cp -rf "$OUT"/. "$CLIENT_PACK"/
echo "installed $(find "$CLIENT_PACK" -type f | wc -l) files -> $CLIENT_PACK (restart the client)"
