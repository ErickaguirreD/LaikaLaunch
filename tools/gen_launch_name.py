# LAIKA Launch - "LAIKA LAUNCH" in the logo's chrome letters, for the boot screen (platform/xbox360/xb_launch_name.h).
# LAIKA and LA are cut from assets/laika_logo.png; U N C H are drawn to their measures (the I's stem, the letters'
# rows) and filled with the I's chrome row by row, the logo's dark edge round them. Run from the repository's root:
#   python tools/gen_launch_name.py
from PIL import Image, ImageDraw, ImageFilter
import io, os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
logo = Image.open(os.path.join(ROOT, 'assets', 'laika_logo.png')).convert('RGBA')
n = logo.crop((212, 0, 690, 192)); n = n.crop(n.getbbox())
W0, H0 = n.size
TOP, BOT = 63, 116            # the bright letters' rows in that crop
STEM = 18                     # the I's width
px = n.load()

# the chrome: each row's colour, the I's bright pixels averaged
grad = []
for y in range(H0):
    acc = [0, 0, 0]; k = 0
    for x in range(160, 178):
        r, g, b, a = px[x, y]
        if a > 200 and r + g + b > 150: acc[0] += r; acc[1] += g; acc[2] += b; k += 1
    grad.append(tuple(v // k for v in acc) if k else None)
first = next(i for i, c in enumerate(grad) if c); last = max(i for i, c in enumerate(grad) if c)
for y in range(H0):
    if grad[y] is None: grad[y] = grad[first] if y < first else grad[last]

S = 4   # drawn 4x, then made small (smooth edges)
def glyph(kind, w):
    hgt = BOT - TOP + 1
    m = Image.new('L', (w * S, hgt * S), 0); d = ImageDraw.Draw(m)
    s = STEM * S; W = w * S; Hh = hgt * S; c = 5 * S   # c: the corners' small bevel
    bar = int(STEM * 0.82) * S
    if kind == 'U':
        d.polygon([(0, 0), (s, 0), (s, Hh - bar), (W - s, Hh - bar), (W - s, 0), (W, 0), (W, Hh - c), (W - c, Hh), (c, Hh), (0, Hh - c)], fill=255)
    elif kind == 'N':
        d.polygon([(0, 0), (s, 0), (W - s, Hh * 0.62), (W - s, 0), (W, 0), (W, Hh), (W - s, Hh), (s, Hh * 0.38), (s, Hh), (0, Hh)], fill=255)
    elif kind == 'C':
        d.polygon([(c, 0), (W, 0), (W, bar), (s, bar), (s, Hh - bar), (W, Hh - bar), (W, Hh), (c, Hh), (0, Hh - c), (0, c)], fill=255)
    elif kind == 'H':
        mb = int(STEM * 0.7) * S
        d.polygon([(0, 0), (s, 0), (s, (Hh - mb) // 2), (W - s, (Hh - mb) // 2), (W - s, 0), (W, 0), (W, Hh), (W - s, Hh), (W - s, (Hh + mb) // 2),
                   (s, (Hh + mb) // 2), (s, Hh), (0, Hh)], fill=255)
    m = m.resize((w, hgt), Image.LANCZOS)
    img = Image.new('RGBA', (w + 8, H0), (0, 0, 0, 0))
    mask = Image.new('L', (w + 8, H0), 0); mask.paste(m, (4, TOP))
    edge = mask.filter(ImageFilter.MaxFilter(7))
    img.paste(Image.new('RGBA', img.size, (8, 8, 12, 255)), (0, 0), edge)
    fill = Image.new('RGBA', img.size); fd = ImageDraw.Draw(fill)
    for y in range(H0): fd.line([(0, y), (img.width, y)], fill=grad[y] + (255,))
    img.paste(fill, (0, 0), mask)
    return img

def chrome_word():
    parts = [n.crop((0, 0, 336, H0)), None, n.crop((0, 0, 157, H0)), glyph('U', 64), glyph('N', 66), glyph('C', 60), glyph('H', 66)]
    gap = -1
    w = sum(p.width if p else 34 for p in parts) + gap * len(parts)
    out = Image.new('RGBA', (w, H0), (0, 0, 0, 0)); x = 0
    for p in parts:
        if p is None: x += 34; continue
        out.alpha_composite(p, (x, 0)); x += p.width + gap
    bb = out.getbbox()
    return out.crop((bb[0], TOP - 6, bb[2], BOT + 7))

if __name__ == '__main__':
    word = chrome_word()
    buf = io.BytesIO(); word.save(buf, 'PNG', optimize=True); data = buf.getvalue()
    lines = ['// LAIKA Launch - "LAIKA LAUNCH" in the logo\'s chrome letters (tools/gen_launch_name.py): the boot screen\'s.',
             '#ifndef XB_LAUNCH_NAME_H', '#define XB_LAUNCH_NAME_H', '',
             '#define LAUNCH_NAME_W %d' % word.width, '#define LAUNCH_NAME_H %d' % word.height,
             'static const unsigned char s_launchNamePng[%d] = {' % len(data)]
    for i in range(0, len(data), 24): lines.append('    ' + ', '.join('0x%02X' % b for b in data[i:i + 24]) + ',')
    lines += ['};', '', '#endif', '']
    open(os.path.join(ROOT, 'platform', 'xbox360', 'xb_launch_name.h'), 'w', newline='\r\n').write('\n'.join(lines))
    print('ok', word.size, len(data), 'bytes')
