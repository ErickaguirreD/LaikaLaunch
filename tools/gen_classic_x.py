# LAIKA Launch - Xbox Clásico's icon (platform/xbox360/xb_classic_x.h): the classic green X on a black sphere with a
# green edge, in 16 frames (4 x 4, 128 px each) - a light crossing the X in the first 10, still in the rest - and a
# 17th in greys (the section not chosen: the home's symbols take their colour only when chosen). The X is
# drawn from shapes (two wide upper blades with sharp points and a crease down the middle, two thin curved spikes
# below), not cut from a picture. Run from the repository's root:
#   python tools/gen_classic_x.py
from PIL import Image, ImageDraw, ImageFilter
import io, os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FRAME, COLS, FRAMES, SHINE = 128, 4, 16, 10   # (+1: the grey one, after them)
S = 4   # drawn 4x, then made small (smooth edges)

def qbez(p0, q, p1, n=18):
    return [((1 - f) ** 2 * p0[0] + 2 * (1 - f) * f * q[0] + f * f * p1[0], (1 - f) ** 2 * p0[1] + 2 * (1 - f) * f * q[1] + f * f * p1[1])
            for f in (i / float(n) for i in range(n + 1))]

# the left half's parts in a 860-px drawing, centre x 430 (the right half mirrored)
CX = 430.0
TOP_FACE = qbez((228, 128), (350, 214), (430, 244)) + [(430, 256), (370, 286)] + qbez((370, 286), (312, 196), (228, 128))
BAND = [(370, 280), (430, 250), (430, 372), (370, 342)]
SPIKE = [(370, 300)] + qbez((370, 300), (292, 408), (192, 506)) + qbez((192, 506), (338, 440), (418, 368)) + [(370, 342)]
EDGE = qbez((228, 128), (350, 214), (430, 244)) + [(430, 374), (418, 370)] + qbez((418, 370), (338, 440), (192, 506))[1:] + \
    qbez((192, 506), (292, 408), (368, 298))[1:] + qbez((368, 298), (312, 196), (228, 128))[1:]

def mirror(pts): return [(2 * CX - x, y) for (x, y) in pts]

def the_x(size, shine):
    """the X `size` px square; `shine` 0..1 where the light crosses it (-1 none)"""
    k = size / 600.0
    ox, oy = size / 2 - CX * k, size / 2 - 318 * k
    T = lambda pts: [(ox + x * k, oy + y * k) for (x, y) in pts]
    im = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    glow = Image.new('RGBA', (size, size), (0, 0, 0, 0)); gd = ImageDraw.Draw(glow)
    for side in (lambda p: p, mirror): gd.polygon(T(side(EDGE)), fill=(110, 255, 40, 150))
    im.alpha_composite(glow.filter(ImageFilter.GaussianBlur(size / 40)))
    x = Image.new('RGBA', (size, size), (0, 0, 0, 0)); d = ImageDraw.Draw(x)
    for side, shade in ((lambda p: p, 1.0), (mirror, 0.86)):
        sc = lambda c: tuple(int(v * shade) for v in c)
        d.polygon(T(side(EDGE)), fill=sc((40, 110, 18)))
        d.polygon(T(side(SPIKE)), fill=sc((95, 170, 25)))
        d.polygon(T(side(TOP_FACE)), fill=sc((150, 215, 35)))
        d.polygon(T(side(BAND)), fill=sc((170, 232, 38)))
    if shine >= 0:
        sh = Image.new('L', (size, size), 0); sd = ImageDraw.Draw(sh)
        p = -0.35 * size + shine * 1.7 * size
        sd.polygon([(p, 0), (p + size * 0.12, 0), (p - size * 0.3, size), (p - size * 0.42, size)], fill=170)
        wl = Image.new('RGBA', (size, size), (255, 255, 255, 0))
        wl.putalpha(Image.composite(sh, Image.new('L', (size, size), 0), x.getchannel('A')))
        x.alpha_composite(wl)
    im.alpha_composite(x)
    return im

def sphere(size):
    """the black sphere: lit from its top left, a green light round its edge"""
    im = Image.new('RGBA', (size, size), (0, 0, 0, 0)); c = size / 2
    g = Image.new('RGBA', (size, size), (0, 0, 0, 0)); gd = ImageDraw.Draw(g)
    for k in range(48, 0, -1):
        r = c * k / 48; f = 1 - k / 48; v = int(6 + 50 * f ** 1.6)
        gd.ellipse((c - r - c * 0.12 * f, c - r - c * 0.2 * f, c + r - c * 0.12 * f, c + r - c * 0.2 * f), fill=(v, v + 3, v, 255))
    m = Image.new('L', (size, size), 0); ImageDraw.Draw(m).ellipse((0, 0, size - 1, size - 1), fill=255)
    im.paste(g, (0, 0), m)
    ImageDraw.Draw(im).ellipse((S, S, size - 1 - S, size - 1 - S), outline=(90, 220, 50, 230), width=int(size / 34))
    return im

def grey(im):
    # the still frame in greys, lighter (as the other symbols' white), its alpha kept
    l = im.convert('L').point(lambda v: min(255, 60 + v * 1.6))
    out = Image.merge('RGBA', (l, l, l, im.getchannel('A')))
    return out

def frame(i):
    big = FRAME * S
    im = sphere(big)
    x = the_x(int(big * 0.86), i / float(SHINE - 1) if i < SHINE else -1)
    im.alpha_composite(x, ((big - x.width) // 2, (big - x.height) // 2 + int(big * 0.02)))
    return im.resize((FRAME, FRAME), Image.LANCZOS)

if __name__ == '__main__':
    rows = (FRAMES + 1 + COLS - 1) // COLS
    atlas = Image.new('RGBA', (FRAME * COLS, FRAME * rows), (0, 0, 0, 0))
    for i in range(FRAMES):
        atlas.alpha_composite(frame(i), ((i % COLS) * FRAME, (i // COLS) * FRAME))
    atlas.alpha_composite(grey(frame(FRAMES - 1)), ((FRAMES % COLS) * FRAME, (FRAMES // COLS) * FRAME))
    buf = io.BytesIO(); atlas.save(buf, 'PNG', optimize=True); data = buf.getvalue()
    lines = ['// LAIKA Launch - Xbox Clasico\'s icon, the classic X on its sphere in %d frames (tools/gen_classic_x.py).' % FRAMES,
             '#ifndef XB_CLASSIC_X_H', '#define XB_CLASSIC_X_H', '',
             '#define CLASSIC_X_FRAME %d   // a frame\'s side (px)' % FRAME, '#define CLASSIC_X_COLS %d' % COLS,
             '#define CLASSIC_X_FRAMES %d   // (then CLASSIC_X_GREY, the still one in greys)' % FRAMES,
             '#define CLASSIC_X_GREY %d' % FRAMES, '#define CLASSIC_X_SHINE %d   // the frames the light crosses it in' % SHINE,
             '#define CLASSIC_X_W %d' % atlas.width, '#define CLASSIC_X_H %d' % atlas.height,
             'static const unsigned char s_classicXPng[%d] = {' % len(data)]
    for i in range(0, len(data), 24): lines.append('    ' + ', '.join('0x%02X' % b for b in data[i:i + 24]) + ',')
    lines += ['};', '', '#endif', '']
    open(os.path.join(ROOT, 'platform', 'xbox360', 'xb_classic_x.h'), 'w', newline='\r\n').write('\n'.join(lines))
    atlas.save(os.path.join(os.environ.get('TEMP', '.'), 'classic_x_atlas.png'))
    print('ok', atlas.size, len(data), 'bytes')
