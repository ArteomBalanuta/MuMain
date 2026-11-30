"""Read/write MU OZJ/OZT textures and write MuMain texture-pack files with the MUX upscale marker.

OZJ: 24 header bytes + JPEG (the header repeats the JPEG's first 24 bytes; the loader skips it).
OZT: 4 header bytes + TGA, uncompressed 32-bit BGRA, bottom row first, no image ID (OztFile.cpp).
Marker: first 4 bytes 'M','U','X',scale (2 or 4); image must be exactly scale x original (UpscaleMarker.h).
"""
import io, struct
from PIL import Image

def read(path):
    b = open(path, "rb").read()
    if str(path).lower().endswith(".ozj"):
        return Image.open(io.BytesIO(b[24:])).convert("RGB"), "ozj"
    w, h, bpp = struct.unpack_from("<HHB", b, 4 + 12)
    if bpp != 32:
        raise ValueError(f"{path}: {bpp} bpp")
    px = b[22:22 + w * h * 4]
    im = Image.frombytes("RGBA", (w, h), px, "raw", "BGRA", 0, -1)  # bottom-up
    return im, "ozt"

def marker(scale):
    return b"MUX" + bytes([scale]) if scale in (2, 4) else None

def write_ozj(path, im, scale=1, quality=95):
    buf = io.BytesIO()
    im.convert("RGB").save(buf, "JPEG", quality=quality, subsampling=0, optimize=True)
    jpg = buf.getvalue()
    head = bytearray(jpg[:24])
    if scale > 1:
        head[:4] = marker(scale)
    open(path, "wb").write(bytes(head) + jpg)

def write_ozt(path, im, scale=1):
    im = im.convert("RGBA")
    w, h = im.size
    tga = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 8)  # type 2, 32bpp, 8 alpha bits, bottom-left
    px = im.tobytes("raw", "BGRA", 0, -1)
    head = marker(scale) if scale > 1 else tga[:4]
    open(path, "wb").write(head + tga + px)
