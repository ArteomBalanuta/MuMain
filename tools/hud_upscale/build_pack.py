"""Build a MuMain texture pack of AI-upscaled HUD textures.

For every texture the given RmlUi theme references:
  1. RGBA art: colour is bled into fully transparent pixels first, so no dark halo grows at edges.
  2. The whole image is upscaled 4x with the model (RGB; alpha through the model as grey).
  3. Every @spritesheet rect of a multi-sprite sheet is then upscaled again on its own (reflect
     padded) and pasted over, so neighbouring sprites never bleed into each other.
  4. Textures used by tiled decorators are padded by wrapping, so their seams stay invisible.
  5. Written as a marked OZJ/OZT (ozpack.py) at 4x, or 2x (Lanczos down from the 4x result).

Usage: build_pack.py <pack_dir> [--only substr,substr] [--scale4 substr,...] [--default-scale 2|4] [--ai-weight 0..1]
"""
import argparse, collections, os, pathlib, re, sys, time
import numpy as np, torch, spandrel
from PIL import Image, ImageFilter
import ozpack

HERE = pathlib.Path(__file__).parent
# The client's Data folder (the build stages it beside Main.exe); MU_DATA points elsewhere.
DATA = pathlib.Path(os.environ.get("MU_DATA", HERE.parents[1] / "out" / "build" / "windows-x64" / "src" / "Release" / "Data"))
RML = DATA / "Interface" / "RmlUi"
PAD = 8  # original pixels of context around a tile/sprite

# ---------- theme scan ----------
REF = re.compile(r'([A-Za-z0-9_./() -]+?\.(?:tga|jpg))', re.I)
SHEET = re.compile(r'@spritesheet\s+[\w-]+\s*\{([^}]*)\}', re.S)
SRC = re.compile(r'src:\s*"([^"]+)"')
RECT = re.compile(r'([\w-]+)\s*:\s*(\d+)px\s+(\d+)px\s+(\d+)px\s+(\d+)px')
TILED = re.compile(r'tiled-(?:horizontal|vertical|box)\([^;]*', re.S)


def resolve(base, rel, index):
    p = (base / rel.strip()).resolve()
    p = p.with_suffix({".jpg": ".OZJ", ".tga": ".OZT"}.get(p.suffix.lower(), p.suffix))
    return index.get(str(p).lower())


def scan(theme):
    index = {str(p.resolve()).lower(): p for p in DATA.rglob("*") if p.suffix.lower() in (".ozj", ".ozt")}
    files = list(RML.glob("*.rml")) + list(RML.glob("*.rcss")) + list((RML / "themes" / theme).glob("*.r*"))
    textures, rects, tiled = set(), collections.defaultdict(set), set()
    sprite_file = {}
    for f in files:
        text = f.read_text(encoding="utf-8", errors="ignore")
        text_nc = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        for m in REF.finditer(text_nc):
            p = resolve(f.parent, m.group(1).lstrip('"( '), index)
            if p: textures.add(p)
        for body in SHEET.findall(text_nc):
            s = SRC.search(body)
            p = s and resolve(f.parent, s.group(1), index)
            if not p: continue
            for name, x, y, w, h in RECT.findall(body):
                rects[p].add((int(x), int(y), int(w), int(h)))
                sprite_file[name] = p
        for t in TILED.findall(text_nc):
            for name in re.findall(r'[\w-]+', t):
                if name in sprite_file: tiled.add(sprite_file[name])
            for m in REF.finditer(t):
                p = resolve(f.parent, m.group(1), index)
                if p: tiled.add(p)
    return sorted(textures), rects, tiled


# ---------- image ops ----------
class Upscaler:
    def __init__(self, model_path):
        self.m = spandrel.ModelLoader().load_from_file(str(model_path)).cuda().eval()
        self.m.model.half()

    @torch.inference_mode()
    def rgb(self, im):  # PIL RGB -> PIL RGB x4
        a = torch.from_numpy(np.asarray(im, np.float32) / 255).permute(2, 0, 1)[None].cuda().half()
        out = self.m.model(a).float().clamp(0, 1)[0].permute(1, 2, 0).cpu().numpy()
        return Image.fromarray((out * 255 + 0.5).astype(np.uint8))


def bleed(im):
    """Spread colour into alpha==0 pixels (repeated dilation) so upscaling sees no black fringe."""
    a = np.asarray(im)
    rgb, alpha = a[..., :3].astype(np.float32), a[..., 3]
    known = alpha > 0
    if known.all() or not known.any():
        return im
    acc, k = rgb * known[..., None], known.astype(np.float32)
    for _ in range(64):
        if known.all(): break
        s = sum(np.roll(np.roll(acc, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1))
        c = sum(np.roll(np.roll(k, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1))
        new = (~known) & (c > 0)
        acc[new] = s[new] / c[new][:, None]
        k = np.where(new, 1.0, k); known = known | new
    out = a.copy(); out[..., :3] = np.clip(acc, 0, 255).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def pad(im, n, wrap):
    a = np.asarray(im)
    mode = "wrap" if wrap else "reflect"
    n_y, n_x = min(n, a.shape[0] - 1) if not wrap else n, min(n, a.shape[1] - 1) if not wrap else n
    return Image.fromarray(np.pad(a, ((n_y, n_y), (n_x, n_x), (0, 0)), mode=mode)), n_y, n_x


def up4(ups, im, wrap=False):
    """Upscale an RGB or RGBA PIL image x4 with padding context."""
    p, ny, nx = pad(im, PAD, wrap)
    rgb = ups.rgb(p.convert("RGB"))
    if im.mode == "RGBA":
        al = ups.rgb(Image.merge("RGB", [p.getchannel("A")] * 3))
        rgb = rgb.convert("RGBA"); rgb.putalpha(al.convert("L"))
    W, H = im.width * 4, im.height * 4
    return rgb.crop((nx * 4, ny * 4, nx * 4 + W, ny * 4 + H))


def process(ups, path, rects, wrap, ai_weight=1.0):
    im, fmt = ozpack.read(path)
    src = bleed(im) if im.mode == "RGBA" else im
    big = up4(ups, src, wrap)
    if len(rects) > 1:  # isolate each sprite of a shared sheet
        for (x, y, w, h) in sorted(rects):
            if w < 2 or h < 2 or x + w > im.width or y + h > im.height: continue
            big.paste(up4(ups, src.crop((x, y, x + w, y + h)), wrap), (x * 4, y * 4))
    if ai_weight < 1.0:  # the model redraws small baked-in glyphs; a Lanczos share keeps them readable
        big = Image.blend(src.resize(big.size, Image.LANCZOS).convert(big.mode), big, ai_weight)
    if im.mode == "RGBA":  # fully transparent stays fully transparent, opaque stays opaque
        a = np.asarray(big).copy(); A0 = np.asarray(im.getchannel("A"))
        big_a = np.asarray(Image.fromarray(A0).resize(big.size, Image.NEAREST))
        a[..., 3] = np.where(big_a == 255, np.maximum(a[..., 3], 250), a[..., 3])
        big = Image.fromarray(a, "RGBA")
    return im, big, fmt


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pack")
    ap.add_argument("--theme", default="legacy")
    ap.add_argument("--only", default="")
    ap.add_argument("--scale4", default="")
    ap.add_argument("--default-scale", type=int, default=2)
    ap.add_argument("--model", default=str(HERE / "models" / "4x-UltraSharp.safetensors"))
    ap.add_argument("--compare", default="")
    ap.add_argument("--ai-weight", type=float, default=0.5, help="model share for art that may carry glyphs")
    ap.add_argument("--pure-weight", type=float, default=1.0, help="model share for plain decoration (frames, borders)")
    ap.add_argument("--extra", default="",
                    help="engine-drawn textures the theme scan can't see, Data-relative, comma separated; "
                         "'path:CxR' splits it into a C x R grid of frames (e.g. Interface/CursorTalk.ozt:2x2)")
    ap.add_argument("--extra-only", action="store_true", help="process only the --extra files")
    ap.add_argument("--sweep", default="",
                    help="also every texture under these Data folders (comma separated, e.g. Interface) that the "
                         "theme scan missed, minus font atlases, RmlUi and runtime canvases")
    a = ap.parse_args()
    textures, rects, tiled = scan(a.theme)
    only = [s.lower() for s in a.only.split(",") if s]
    s4 = [s.lower() for s in a.scale4.split(",") if s]
    if only: textures = [t for t in textures if any(s in t.name.lower() for s in only)]
    if a.extra_only: textures = []
    index = {str(p.relative_to(DATA)).lower().replace("\\", "/"): p for p in DATA.rglob("*") if p.suffix.lower() in (".ozj", ".ozt")}
    for spec in filter(None, (s.strip() for s in a.extra.split(","))):
        rel, _, grid = spec.partition(":")
        p = index.get(rel.lower().replace("\\", "/"))
        if not p:
            print("no such texture:", rel); continue
        if grid:
            c, r = (int(v) for v in grid.lower().split("x"))
            im, _ = ozpack.read(p); fw, fh = im.width // c, im.height // r
            rects[p] = {(x * fw, y * fh, fw, fh) for x in range(c) for y in range(r)}
        textures.append(p)
        s4.append(p.name.lower())  # engine-drawn extras are small; always 4x
    # Font atlases: the model redraws glyphs. guild/flag: drawn on at runtime, shrunk back on load (texture-packs.md).
    SKIP = re.compile(r"^(font|fonttest|fontinput)\.|^guild\.|^flag\.", re.I)
    TEXTY = re.compile(r"number|num|digit|font|text|letter|score", re.I)
    # Art with baked-in letters or digits: the bar strips (QWER, 1-0), labeled buttons, tabs, titles,
    # the login art. Keeps the blend (--ai-weight).
    GLYPH = re.compile(r"menu0[1-3]|_ok|_yes|_no\d|ok\d|cancel|accept|title|name|logo|lv|level|page|buy|cash|"
                       r"return|tab|txt|msg_|rank|gens|_b_|^lo_|_lo_|login|lsbg|master|op1_|op2_|team|barrack|mark|icon|quest|"
                       r"skill|help|chat", re.I)
    # Plain decoration: frames, borders, ornaments, backs, empty buttons, gauges. Nothing for the model to
    # redraw wrongly, so its full output (--pure-weight).
    DECOR = re.compile(r"msgbox|frame|back|line|box|deco|ornament|corner|border|edge|bar(?!rack)|gauge|panel|bg|window|"
                       r"scroll|empty|exit|menu_(red|green|blue|ag|sd)|lock|slot", re.I)

    def weight_of(p):
        if TEXTY.search(p.stem): return 0.3
        if GLYPH.search(p.stem): return a.ai_weight
        if DECOR.search(p.stem): return a.pure_weight
        return a.ai_weight

    weights = {}
    seen = set(textures)
    for folder in filter(None, (s.strip() for s in a.sweep.split(","))):
        for p in sorted((DATA / folder).rglob("*")):
            if p.suffix.lower() not in (".ozj", ".ozt") or p in seen or "rmlui" in str(p).lower() or SKIP.search(p.name):
                continue
            try:
                w, h = ozpack.read(p)[0].size
            except Exception as e:
                print("skip unreadable", p.name, e); continue
            textures.append(p); seen.add(p)
            if max(w, h) <= 64:
                s4.append(p.name.lower())
    weights = {t: weight_of(t) for t in textures}
    print(dict(collections.Counter(weights.values())), "textures per AI weight", flush=True)
    print(f"{len(textures)} textures, {sum(1 for t in textures if len(rects.get(t, ())) > 1)} multi-sprite, "
          f"{sum(1 for t in textures if t in tiled)} tiled", flush=True)
    ups = Upscaler(a.model)
    out_root = pathlib.Path(a.pack)
    t0 = time.time(); done = 0; cmp = []
    for t in textures:
        try:
            im, big, fmt = process(ups, t, rects.get(t, ()), t in tiled, weights.get(t, a.ai_weight))
        except Exception as e:
            print("FAIL", t, e); continue
        scale = 4 if any(s in t.name.lower() for s in s4) else a.default_scale
        out = big if scale == 4 else big.resize((im.width * 2, im.height * 2), Image.LANCZOS)
        dst = out_root / t.relative_to(DATA)
        dst.parent.mkdir(parents=True, exist_ok=True)
        (ozpack.write_ozj if fmt == "ozj" else ozpack.write_ozt)(dst, out, scale)
        back, _ = ozpack.read(dst)
        assert back.size == (im.width * scale, im.height * scale), dst
        done += 1
        if a.compare: cmp.append((t.name, im, out, scale))
    print(f"wrote {done} files in {time.time() - t0:.1f}s -> {out_root}")
    if a.compare and cmp:
        rows = []
        for name, im, out, scale in cmp:
            z = 4  # show both at 4x original size
            l = im.convert("RGBA").resize((im.width * z, im.height * z), Image.BILINEAR)
            r = out.convert("RGBA").resize((im.width * z, im.height * z), Image.LANCZOS)
            rows.append((l, r))
        W = max(l.width for l, _ in rows) * 2 + 12; H = sum(l.height + 8 for l, _ in rows)
        sheet = Image.new("RGBA", (W, H), (70, 70, 70, 255)); y = 0
        for l, r in rows:
            sheet.alpha_composite(l, (0, y)); sheet.alpha_composite(r, (W // 2 + 6, y)); y += l.height + 8
        sheet.save(a.compare)


if __name__ == "__main__":
    main()
