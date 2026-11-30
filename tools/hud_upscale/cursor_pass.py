"""Cursor pass, tuned for how the game actually samples cursors.

The game draws a cursor at 24 units x PointerScale (capped at 2.0 -> 48 px on a 1600x1200 window)
with a trilinear sampler (MuRendererSDLGpu.cpp default sampler, mipmap LINEAR). A 2x file (64 px per
32 px frame) shown at 48 px samples mip 0 (64) and mip 1 (32) blended at LOD log2(64/48) = 0.415, so
~42% of what you see is the blurry 32 px level.

So instead of guessing a sharpening amount, solve for it: the target is the ideal 48 px cursor
(4x model output, Lanczos down to 48, mild unsharp). Gradient descent finds the 64 px image whose
simulated trilinear draw at 48 px matches that target; that image is written as the 2x pack file.

Usage: cursor_pass.py <pack_dir> [--shown 48]
"""
import argparse, math, pathlib
import numpy as np, torch, torch.nn.functional as F
from PIL import Image, ImageFilter
import ozpack, build_pack as bp

ap = argparse.ArgumentParser()
ap.add_argument("pack")
ap.add_argument("--shown", type=int, default=48, help="on-screen size of one 32 px cursor frame")
a = ap.parse_args()

out_root = pathlib.Path(a.pack) / "Interface"
out_root.mkdir(parents=True, exist_ok=True)
ups = bp.Upscaler(bp.HERE / "models" / "4x-UltraSharp.safetensors")


def t(im):  # PIL -> 1xCxHxW float cuda
    return torch.from_numpy(np.asarray(im, np.float32) / 255).permute(2, 0, 1)[None].cuda()


def frames(img, n):  # split a sheet tensor into n x n frames (batch)
    _, c, h, w = img.shape
    fh, fw = h // n, w // n
    return img.view(1, c, n, fh, n, fw).permute(0, 2, 4, 1, 3, 5).reshape(n * n, c, fh, fw)


def unframes(fr, n):
    b, c, fh, fw = fr.shape
    return fr.view(1, n, n, c, fh, fw).permute(0, 3, 1, 4, 2, 5).reshape(1, c, n * fh, n * fw)


def draw(x, shown):
    """GPU trilinear draw of each 64 px frame at `shown` px: blend mip0 and mip1 bilinear samples."""
    lod = math.log2(x.shape[-1] / shown)
    m0 = F.interpolate(x, size=(shown, shown), mode="bilinear", align_corners=False)
    m1 = F.interpolate(F.avg_pool2d(x, 2), size=(shown, shown), mode="bilinear", align_corners=False)
    return (1 - lod) * m0 + lod * m1


for spec in (bp.HERE / "cursors.txt").read_text().strip().split(","):
    rel, _, grid = spec.partition(":")
    n = int(grid.split("x")[0]) if grid else 1
    p = bp.DATA / rel
    im, _ = ozpack.read(p)
    src = bp.bleed(im)
    big = bp.up4(ups, src)  # 4x, per frame for sheets
    fw = im.width // n
    for fx in range(n):
        for fy in range(n):
            if n > 1:
                big.paste(bp.up4(ups, src.crop((fx * fw, fy * fw, fx * fw + fw, fy * fw + fw))), (fx * fw * 4, fy * fw * 4))
    alpha2 = big.getchannel("A").resize((im.width * 2, im.height * 2), Image.LANCZOS)

    # Ideal on-screen frame: 4x art -> shown px, mildly sharpened.
    rgb4 = big.convert("RGB")
    tgt = [rgb4.crop((fx * fw * 4, fy * fw * 4, (fx + 1) * fw * 4, (fy + 1) * fw * 4))
           .resize((a.shown, a.shown), Image.LANCZOS).filter(ImageFilter.UnsharpMask(1.0, 40, 1))
           for fy in range(n) for fx in range(n)]
    target = torch.cat([t(x) for x in tgt])
    # Weight by on-screen alpha: transparent pixels don't matter (alpha test drops them).
    a_tgt = torch.cat([t(big.getchannel("A").crop((fx * fw * 4, fy * fw * 4, (fx + 1) * fw * 4, (fy + 1) * fw * 4))
                         .resize((a.shown, a.shown), Image.LANCZOS).convert("RGB"))[:, :1]
                       for fy in range(n) for fx in range(n)])
    weight = 0.05 + a_tgt

    init = t(rgb4.resize((im.width * 2, im.height * 2), Image.LANCZOS))
    x = frames(init, n).clone().requires_grad_(True)
    opt = torch.optim.Adam([x], lr=0.01)
    for step in range(400):
        opt.zero_grad()
        err = ((draw(x, a.shown) - target) ** 2 * weight).mean()
        tv = (x[..., 1:, :] - x[..., :-1, :]).abs().mean() + (x[..., :, 1:] - x[..., :, :-1]).abs().mean()
        (err + 2e-4 * tv).backward()
        opt.step()
        with torch.no_grad():
            x.clamp_(0, 1)
    with torch.no_grad():
        base = ((draw(frames(init, n), a.shown) - target) ** 2 * weight).mean().item()
        final = ((draw(x, a.shown) - target) ** 2 * weight).mean().item()
    sol = (unframes(x.detach(), n)[0].permute(1, 2, 0).cpu().numpy() * 255 + 0.5).astype(np.uint8)
    out = Image.fromarray(sol, "RGB").convert("RGBA")
    out.putalpha(alpha2)
    ozpack.write_ozt(out_root / p.name, out, 2)
    print(f"{p.name:22s} on-screen error {base:.5f} -> {final:.5f}")
