#!/usr/bin/env python3
"""LAIKA Launch - builds the Chinese glyph atlases (platform/xbox360/xb_ui_cjk.h).

The interface draws text from one signed distance field atlas (xb_ui_atlas.h, or one of xb_ui_fonts.h's): a few
hundred Latin, Cyrillic and Arabic glyphs. Chinese needs about a thousand more, so it has atlases of its own, drawn
from a second texture next to the first whatever font the Latin text uses: one simplified (Noto Sans SC), one
traditional (Noto Sans TC), each holding the characters its translation uses (lang/zh-cn.txt, lang/zh-tw.txt), the
two language names and the full-width punctuation. Only one is loaded at a time (the traditional one in zh-tw, the
simplified one otherwise, so the language list can show both names). One weight: bold is drawn by widening the edge.

The field is the same as the main atlas's (0.5 + distance / (2 * spread), RLE-coded the same way) at a smaller em,
the spread scaled with it so the shader's edge works unchanged; the glyphs' left, top and advance are given in the
main atlas's units (UI_ATLAS_BASE), their rectangles in this atlas's pixels (UI_CJK_BASE per em).

Fonts (third_party/fonts/noto-cjk, SIL Open Font License 1.1): Noto Sans CJK SC / TC Regular, the subset OTFs of
https://github.com/notofonts/noto-cjk. Needs Pillow (with FreeType) and NumPy. Run after changing a translation:
    python platform/xbox360/tools/gen_cjk_atlas.py [--png prefix]
"""
import argparse
import io
import os
import re

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
LANG_DIR = os.path.join(ROOT, "platform", "xbox360", "lang")
FONT_DIR = os.path.join(ROOT, "third_party", "fonts", "noto-cjk")
OUT = os.path.join(ROOT, "platform", "xbox360", "xb_ui_cjk.h")

MAIN_BASE, MAIN_SPREAD = 40.0, 5.0   # xb_ui_atlas.h's UI_ATLAS_BASE / UI_ATLAS_SPREAD
BASE = 36                            # em size of these glyphs (atlas pixels)
SPREAD = MAIN_SPREAD * BASE / MAIN_BASE
SS = 4
ATLAS_W, ATLAS_MAX_H = 1024, 2048
NAMES = "简体中文繁體中文"   # 简体中文 繁體中文 (the language list)
# Full-width and CJK punctuation, whether the translations use it yet or not.
PUNCT = "、。《》「」『』【】！％（）＋，－／：；？～"
SETS = [("Sc", "zh-cn", "NotoSansCJKSC-Regular.otf"), ("Tc", "zh-tw", "NotoSansCJKTC-Regular.otf")]


def is_cjk(c):
    return c >= 0x2E80


def edt_sq(feature):
    """Squared Euclidean distance to the nearest True pixel (exact, two passes)."""
    h, w = feature.shape
    inf = float(h * h + w * w)
    f = np.where(feature, 0.0, inf)
    ys = np.arange(h, dtype=np.float64)
    d1 = np.empty((h, w))
    for y in range(h):
        d1[y] = np.min(f + ((ys - y) ** 2)[:, None], axis=0)
    xs = np.arange(w, dtype=np.float64)
    d2 = np.empty((h, w))
    for x in range(w):
        d2[:, x] = np.min(d1 + ((xs - x) ** 2)[None, :], axis=1)
    return d2


def sdf_from_mask(mask):
    d_out = np.sqrt(edt_sq(mask))
    d_in = np.sqrt(edt_sq(~mask))
    sd = np.where(mask, -(d_in - 0.5), d_out - 0.5) / SS
    h, w = sd.shape
    sd = sd.reshape(h // SS, SS, w // SS, SS).mean(axis=(1, 3))
    v = 0.5 - sd / (2.0 * SPREAD)
    return np.clip(np.round(v * 255.0), 0, 255).astype(np.uint8)


def glyph_sdf(font_hi, ch):
    """(bitmap or None, left, top, advance): left/top of the bitmap from the pen on the baseline, in BASE pixels."""
    adv = font_hi.getlength(ch) / SS
    box = font_hi.getbbox(ch, anchor="ls")
    if box[2] <= box[0] or box[3] <= box[1]:
        return None, 0.0, 0.0, adv
    pad = int(np.ceil(SPREAD + 1)) * SS
    x0 = (box[0] // SS) * SS - pad
    y0 = (box[1] // SS) * SS - pad
    x1 = -(-box[2] // SS) * SS + pad
    y1 = -(-box[3] // SS) * SS + pad
    img = Image.new("L", (x1 - x0, y1 - y0), 0)
    ImageDraw.Draw(img).text((-x0, -y0), ch, font=font_hi, fill=255, anchor="ls")
    return sdf_from_mask(np.array(img) >= 128), x0 / SS, y0 / SS, adv


def rle(data):
    """Bytes: c < 128: c + 1 literal bytes follow; c >= 128: the next byte, c - 126 times."""
    out = bytearray()
    i, n = 0, len(data)
    lit = bytearray()

    def flush():
        j = 0
        while j < len(lit):
            chunk = lit[j:j + 128]
            out.append(len(chunk) - 1)
            out.extend(chunk)
            j += 128
        lit.clear()

    while i < n:
        j = i
        while j < n and j - i < 129 and data[j] == data[i]:
            j += 1
        if j - i >= 3:
            flush()
            out.append(j - i + 126)
            out.append(data[i])
            i = j
        else:
            lit.append(data[i])
            i += 1
    flush()
    return bytes(out)


class Packer:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.x = self.y = self.row = 0

    def place(self, bw, bh):
        if self.x + bw > self.w:
            self.x = 0
            self.y += self.row + 1
            self.row = 0
        if self.y + bh > self.h:
            raise SystemExit("atlas full")
        p = (self.x, self.y)
        self.x += bw + 1
        self.row = max(self.row, bh)
        return p


def chars(code):
    text = NAMES + PUNCT
    for line in io.open(os.path.join(LANG_DIR, code + ".txt"), encoding="utf-8-sig"):
        if re.match(r"^[0-9a-f]{8} = ", line):
            text += line[11:]
    return sorted(set(ord(c) for c in text if is_cjk(ord(c)) and c != "　"))


def build(code, font_file, png):
    hi = ImageFont.truetype(os.path.join(FONT_DIR, font_file), BASE * SS)
    codes = chars(code)
    glyphs = []
    items = []
    for c in codes:
        sd, left, top, adv = glyph_sdf(hi, chr(c))
        items.append((c, sd, left, top, adv))
    # Tallest first: fuller rows.
    order = sorted(range(len(items)), key=lambda i: -(items[i][1].shape[0] if items[i][1] is not None else 0))
    atlas = np.zeros((ATLAS_MAX_H, ATLAS_W), dtype=np.uint8)
    pk = Packer(ATLAS_W, ATLAS_MAX_H)
    place = {}
    for i in order:
        sd = items[i][1]
        if sd is None:
            continue
        x, y = pk.place(sd.shape[1], sd.shape[0])
        atlas[y:y + sd.shape[0], x:x + sd.shape[1]] = sd
        place[i] = (x, y, sd.shape[1], sd.shape[0])
    k = MAIN_BASE / BASE
    for i, (c, sd, left, top, adv) in enumerate(items):
        x, y, w, h = place.get(i, (0, 0, 0, 0))
        glyphs.append((c, x, y, w, h, left * k, top * k, adv * k))
    used = pk.y + pk.row + 1
    height = (used + 63) // 64 * 64
    atlas = atlas[:height]
    if png:
        Image.fromarray(atlas).save("%s_%s.png" % (png, code))
    packed = rle(atlas.tobytes())
    print("%s: %d glyphs, atlas %dx%d, RLE %d -> %d bytes" % (code, len(glyphs), ATLAS_W, height, ATLAS_W * height, len(packed)))
    return glyphs, height, packed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--png", help="also write each atlas as <prefix>_<lang>.png (preview)")
    args = ap.parse_args()
    out = ["// LAIKA Launch - the Chinese glyph atlases. GENERATED by platform/xbox360/tools/gen_cjk_atlas.py: do not edit.",
           "// Signed distance fields like xb_ui_atlas.h's (same field per em, same RLE), drawn from texture unit 4.",
           "// Glyphs: Noto Sans CJK SC and TC Regular (c) 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font",
           "// Name 'Source'; SIL Open Font License 1.1 (third_party/fonts/noto-cjk/OFL.txt).",
           "#ifndef XB_UI_CJK_H", "#define XB_UI_CJK_H", "", '#include "xb_ui_atlas.h"', "",
           "#define UI_CJK_W %d" % ATLAS_W,
           "#define UI_CJK_BASE %.1ff      // em size of these glyphs, atlas pixels (left, top, advance: UI_ATLAS_BASE units)" % BASE,
           "",
           "struct UiCjkAtlas",
           "{",
           "    int count;",
           "    const unsigned short *code;   // [count], increasing",
           "    const UiAtlasGlyph *glyph;    // [count]",
           "    int height;",
           "    const unsigned char *rle;",
           "    unsigned rleSize;",
           "};",
           ""]
    table = []
    for name, code, font_file in SETS:
        glyphs, height, packed = build(code, font_file, args.png)
        n = len(glyphs)
        out.append("// ---- %s (%s) ----" % (code, font_file))
        out.append("static const unsigned short s_cjk%sCode[%d] = {" % (name, n))
        for i in range(0, n, 16):
            out.append("    " + ", ".join("0x%04X" % g[0] for g in glyphs[i:i + 16]) + ",")
        out.append("};")
        out.append("static const UiAtlasGlyph s_cjk%sGlyph[%d] = {" % (name, n))
        for g in glyphs:
            out.append("    { %d, %d, %d, %d, %.3ff, %.3ff, %.3ff }," % g[1:])
        out.append("};")
        out.append("static const unsigned char s_cjk%sRle[%d] = {" % (name, len(packed)))
        for i in range(0, len(packed), 32):
            out.append("    " + ",".join("%d" % b for b in packed[i:i + 32]) + ",")
        out.append("};")
        out.append("")
        table.append("    { %d, s_cjk%sCode, s_cjk%sGlyph, %d, s_cjk%sRle, sizeof(s_cjk%sRle) },   // %s" % (n, name, name, height, name, name, code))
    out.append("// [0] simplified, [1] traditional.")
    out.append("static const UiCjkAtlas s_cjkAtlas[2] = {")
    out += table
    out.append("};")
    out.append("")
    out.append("#endif")
    with io.open(OUT, "w", encoding="utf-8", newline="\r\n") as f:
        f.write("\n".join(out) + "\n")
    print("-> %s" % os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()
