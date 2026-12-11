# LAIKA Launch - Laika's head (the LAIKA 64 logo's, without the N64 cubes: assets/laika_head.png) for the boot screen
# and the header (platform/xbox360/xb_laika_head.h): a big one for the boot, a small one for the top of the screens.
# Run from the repository's root:
#   python tools/gen_laika_head.py
from PIL import Image
import io, os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
head = Image.open(os.path.join(ROOT, 'assets', 'laika_head.png')).convert('RGBA')

def png(h):
    im = head.resize((max(1, round(head.width * h / head.height)), h), Image.LANCZOS)
    buf = io.BytesIO(); im.save(buf, 'PNG', optimize=True); return im, buf.getvalue()

def table(name, data):
    out = ['static const unsigned char %s[%d] = {' % (name, len(data))]
    for i in range(0, len(data), 24): out.append('    ' + ', '.join('0x%02X' % b for b in data[i:i + 24]) + ',')
    return out + ['};', '']

if __name__ == '__main__':
    big, bd = png(368)
    small, sd = png(68)
    lines = ['// LAIKA Launch - Laika\'s head (tools/gen_laika_head.py): the boot screen\'s (big) and the header\'s (small).',
             '#ifndef XB_LAIKA_HEAD_H', '#define XB_LAIKA_HEAD_H', '',
             '#define LAIKA_HEAD_W %d' % big.width, '#define LAIKA_HEAD_H %d' % big.height,
             '#define LAIKA_HEAD_SMALL_W %d' % small.width, '#define LAIKA_HEAD_SMALL_H %d' % small.height]
    lines += table('s_laikaHeadPng', bd) + table('s_laikaHeadSmallPng', sd) + ['#endif', '']
    open(os.path.join(ROOT, 'platform', 'xbox360', 'xb_laika_head.h'), 'w', newline='\r\n').write('\n'.join(lines))
    print('ok', big.size, len(bd), small.size, len(sd))
