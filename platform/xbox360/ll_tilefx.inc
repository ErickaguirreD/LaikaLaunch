// GENERATED from LAIKA 64's xb_menu.cpp (kodi_clip .. kodi_tile_fx: its settings tiles' moving backgrounds) - do not edit.

// A segment kept inside a box (Liang-Barsky): 0 when nothing of it is.
static int kodi_clip(float *x0, float *y0, float *x1, float *y1, float bx0, float by0, float bx1, float by1)
{
    float t0 = 0, t1 = 1, dx = *x1 - *x0, dy = *y1 - *y0, p[4], q[4];
    int k;
    p[0] = -dx; q[0] = *x0 - bx0; p[1] = dx; q[1] = bx1 - *x0; p[2] = -dy; q[2] = *y0 - by0; p[3] = dy; q[3] = by1 - *y0;
    for (k = 0; k < 4; k++)
    {
        if (p[k] == 0) { if (q[k] < 0) return 0; continue; }
        {
            const float r = q[k] / p[k];
            if (p[k] < 0) { if (r > t1) return 0; if (r > t0) t0 = r; }
            else { if (r < t0) return 0; if (r < t1) t1 = r; }
        }
    }
    *x1 = *x0 + t1 * dx; *y1 = *y0 + t1 * dy; *x0 = *x0 + t0 * dx; *y0 = *y0 + t0 * dy;
    return 1;
}
static void kodi_cline(float x0, float y0, float x1, float y1, float thick, D3DCOLOR c, float bx0, float by0, float bx1, float by1)
{
    if (kodi_clip(&x0, &y0, &x1, &y1, bx0, by0, bx1, by1)) UiLine(x0, y0, x1, y1, thick, c);
}

// The selected tile's background (x, y, w, h its box; c its colour; t seconds): kept inside the box, away from
// its round corners. Online play: a tunnel of data; graphics: a wireframe; screen: scanlines and a light passing;
// controls: the buttons floating; sound: an equalizer; system: a circuit with pulses; interface: little windows;
// HD textures: pixels sharpening; report: a chart growing; about: stars.
// An ellipse filled (vertical strips) and its outline `thick` wide (a closed line).
static void fill_ellipse(float cx, float cy, float rx, float ry, D3DCOLOR c)
{
    const int n = 28;
    float x0 = cx - rx, h0 = 0;
    int k;
    for (k = 1; k <= n; k++)
    {
        const float u = -1.0f + 2.0f * k / n, x1 = cx + u * rx, h1 = ry * sqrtf(1.0f - u * u > 0 ? 1.0f - u * u : 0.0f);
        UiStrip(x0, cy - h0, cy + h0, x1, cy - h1, cy + h1, c, c);
        x0 = x1;
        h0 = h1;
    }
}

static void ring_ellipse(float cx, float cy, float rx, float ry, float thick, D3DCOLOR c)
{
    float pts[33 * 2];
    int k;
    for (k = 0; k <= 32; k++)
    {
        pts[k * 2] = cx + cosf(k * 0.19635f) * rx;
        pts[k * 2 + 1] = cy + sinf(k * 0.19635f) * ry;
    }
    UiPolyline(pts, 33, thick, 1.0f, c);
}

// The N64 stick's greys at 70 % opacity over the selected card: each mixed with the selection's colour behind it
// (its shapes overlap: drawn see-through one by one, the middle would come out nearly opaque).
static D3DCOLOR s_stickTint;
static D3DCOLOR stick_grey(int v, int a)
{
    const int r = (int)(v * 0.7f + ((s_stickTint >> 16) & 255) * 0.3f), g = (int)(v * 0.7f + ((s_stickTint >> 8) & 255) * 0.3f);
    const int b = (int)(v * 0.7f + (s_stickTint & 255) * 0.3f);
    return D3DCOLOR_ARGB(a, r, g, b);
}

#define KODI_FX_STICK 250   // not a symbol: the main menu's Games card - a 64-bit era analog stick going round

static void kodi_tile_fx(unsigned char icon, float x, float y, float w, float h, D3DCOLOR c, float t)
{
    const float bx0 = x + 10, by0 = y + 10, bx1 = x + w - 10, by1 = y + h - 10, cx = x + w * 0.5f, cy = y + h * 0.5f;
    const D3DCOLOR hi = kodi_light(c, 0.55f, 255);
    int k;
    switch (icon)
    {
    case KODI_FX_STICK:
    {
        // The N64 control stick (after "palanca n64.png"): its dark grey dome with a rounded shoulder, the octagonal
        // hole cut in it (dark walls, a lower floor), the light ball at its bottom, the medium grey shaft thin there
        // and widening up to the light grey cap - its thick bevelled rim, a plain band, three raised rings round the
        // little hole - tilting round and round. Seen at three-quarters (circles as ellipses SQ tall).
        const float SQ = 0.7f, R = h * 0.42f, cx0 = x + w * 0.74f, cy0 = y + h * 0.55f, Hd = R * 0.22f;
        const float G = R * 0.62f, ox = cx0, oy = cy0 - R * 0.035f, depth = R * 0.06f;
        const float rr = 0.75f + 0.25f * sinf(t * 0.9f), sx = cosf(t * 1.6f) * rr, sy = sinf(t * 1.6f) * rr;
        const float px = ox, py = oy + depth * 0.7f, tipx = px + sx * G * 0.55f, tipy = py - R * 0.7f + sy * G * 0.55f * SQ;
        const float C = R * 0.48f, thick = C * 0.32f;
        float oct[16], rim[18];
        s_stickTint = SEL_HI(255);   // what shows through it (70 %: stick_grey)
        for (k = 0; k < 14; k++)
        {
            // the dome's rounded shoulder, from its foot up to its top, darker below
            const float f = k / 13.0f, rad = R * (0.985f + 0.015f * sinf(f * 1.5708f)) * (1.0f - 0.04f * f * f * f);
            const int g = (int)(58 + 34 * powf(f, 1.5f));
            fill_ellipse(cx0, cy0 + Hd * (1 - f), rad, rad * SQ, stick_grey(g, 255));
        }
        fill_ellipse(cx0, cy0, R * 0.96f, R * 0.96f * SQ, stick_grey(92, 255));
        fill_ellipse(cx0 + R * 0.25f, cy0 + R * 0.08f * SQ, R * 0.5f, R * 0.36f * SQ, stick_grey(160, 60));   // its light
        fill_ellipse(cx0 - R * 0.1f, cy0 + R * 0.35f * SQ, R * 0.7f, R * 0.3f * SQ, stick_grey(120, 40));
        for (k = 0; k < 8; k++)
        {
            // the octagonal hole: its walls, its floor lower, its edge
            const float an = k * 0.7854f + 0.3927f;
            oct[k * 2] = ox + cosf(an) * G;
            oct[k * 2 + 1] = oy + sinf(an) * G * SQ;
            rim[k * 2] = oct[k * 2];
            rim[k * 2 + 1] = oct[k * 2 + 1];
        }
        rim[16] = rim[0];
        rim[17] = rim[1];
        fill_convex(oct, 8, stick_grey(52, 255));
        for (k = 0; k < 8; k++)
        {
            oct[k * 2] = ox + (oct[k * 2] - ox) * 0.86f;
            oct[k * 2 + 1] = oy + (oct[k * 2 + 1] - oy) * 0.86f + depth;
        }
        fill_convex(oct, 8, stick_grey(40, 255));
        UiPolyline(rim, 9, 2.0f, 1.0f, stick_grey(118, 255));
        // the ball at the bottom of the hole
        fill_ellipse(px, py, G * 0.24f, G * 0.2f, stick_grey(200, 255));
        fill_ellipse(px - G * 0.07f, py - G * 0.06f, G * 0.08f, G * 0.05f, stick_grey(235, 255));
        {
            // the shaft: thin at the ball, widening up to the cap; its lit side
            const float ang = atan2f(tipy - py, tipx - px), nx = -sinf(ang), ny = cosf(ang), w0 = R * 0.10f, w1 = R * 0.29f;
            float q[8];
            q[0] = px + nx * w0 * 0.5f; q[1] = py + ny * w0 * 0.5f; q[2] = tipx + nx * w1 * 0.5f; q[3] = tipy + ny * w1 * 0.5f;
            q[4] = tipx - nx * w1 * 0.5f; q[5] = tipy - ny * w1 * 0.5f; q[6] = px - nx * w0 * 0.5f; q[7] = py - ny * w0 * 0.5f;
            fill_convex(q, 4, stick_grey(92, 255));
            q[0] = px + nx * w0 * 0.1f; q[1] = py + ny * w0 * 0.1f; q[2] = tipx + nx * w1 * 0.1f; q[3] = tipy + ny * w1 * 0.1f;
            q[4] = tipx - nx * w1 * 0.4f; q[5] = tipy - ny * w1 * 0.4f; q[6] = px - nx * w0 * 0.4f; q[7] = py - ny * w0 * 0.4f;
            fill_convex(q, 4, stick_grey(118, 255));
        }
        // the cap: its rim's underside, its rounded side, the bevel's lit edge, the flat top, the rings, the hole
        fill_ellipse(tipx, tipy + thick, C * 0.96f, C * 0.96f * SQ, stick_grey(150, 255));
        for (k = 0; k < 8; k++)
        {
            const float f = k / 7.0f, rad = C * (0.96f + 0.04f * sinf(f * 3.1416f));
            const int g = (int)(168 + 26 * f);
            fill_ellipse(tipx, tipy + thick * (1 - f) * 0.85f, rad, rad * SQ, stick_grey(g, 255));
        }
        fill_ellipse(tipx, tipy, C * 0.97f, C * 0.97f * SQ, stick_grey(212, 255));
        fill_ellipse(tipx, tipy - C * 0.02f, C * 0.88f, C * 0.88f * SQ, stick_grey(198, 255));
        {
            static const float rings[3] = { 0.62f, 0.44f, 0.26f };
            for (k = 0; k < 3; k++)
            {
                ring_ellipse(tipx, tipy - C * 0.02f + C * 0.016f, C * rings[k], C * rings[k] * SQ, C * 0.06f, stick_grey(178, 255));
                ring_ellipse(tipx, tipy - C * 0.03f, C * (rings[k] - 0.035f), C * (rings[k] - 0.035f) * SQ, C * 0.035f, stick_grey(222, 255));
            }
        }
        fill_ellipse(tipx, tipy - C * 0.02f, C * 0.075f, C * 0.075f * SQ, stick_grey(100, 255));
        fill_ellipse(tipx, tipy - C * 0.005f, C * 0.04f, C * 0.04f * SQ, stick_grey(75, 255));
        (void)c; (void)hi; (void)bx0; (void)by0; (void)bx1; (void)by1; (void)cx; (void)cy;
        break;
    }
    case UI_ICON_GLOBE:
    {
        const float rx = w * 0.5f - 12, ry = h * 0.5f - 12;
        t *= 0.6f;   // the tunnel calmer (the main menu's card and Settings' tile)
        for (k = 0; k < 7; k++)
        {
            const float z = fmodf(k / 7.0f + t * 0.55f, 1.0f), sc = z * z, rw = 12 + sc * (w - 24), rh = 9 + sc * (h - 24);
            UiRoundRing(cx - rw * 0.5f, cy - rh * 0.5f, rw, rh, rh * 0.2f, 1.5f, kodi_shade(hi, 1.0f, (int)(255 * 2.4f * z * (1 - z))));
        }
        for (k = 0; k < 28; k++)
        {
            const float a = k * 2.3999f, z = fmodf(k * 0.137f + t * (0.5f + 0.02f * (k % 7)), 1.0f), z2 = z + 0.09f > 1 ? 1 : z + 0.09f;
            kodi_cline(cx + cosf(a) * rx * z * z, cy + sinf(a) * ry * z * z, cx + cosf(a) * rx * z2 * z2, cy + sinf(a) * ry * z2 * z2, 1.5f,
                       D3DCOLOR_ARGB((int)(230 * z), 220, 255, 230), bx0, by0, bx1, by1);
        }
        for (k = 0; k < 12; k++)
        {
            const float a = k * 2.399f + 0.7f, z = fmodf(k * 0.13f + t * 0.42f, 1.0f);
            UiText(UI_BOLD, 8 + 9 * z, cx + cosf(a) * rx * z * z * 0.92f, cy + sinf(a) * ry * z * z * 0.92f, D3DCOLOR_ARGB((int)(210 * z), 200, 255, 215),
                   k & 1 ? "1" : "0", UI_CENTER);
        }
        break;
    }
    case UI_ICON_GRAPHICS:
    {
        // a lattice of triangles drifting, and one big one breathing
        const float step = 34, off = fmodf(t * 26, step), hh = step * 0.866f;
        for (k = -2; k < (int)(w / step) + 4; k++)
        {
            const float px = x + k * step - off;
            kodi_cline(px, by0, px + (h - 20) * 0.577f, by1, 1.0f, kodi_shade(hi, 1, 60), bx0, by0, bx1, by1);
            kodi_cline(px, by0, px - (h - 20) * 0.577f, by1, 1.0f, kodi_shade(hi, 1, 60), bx0, by0, bx1, by1);
        }
        for (k = 0; by0 + k * hh < by1; k++) UiLine(bx0, by0 + k * hh, bx1, by0 + k * hh, 1.0f, kodi_shade(hi, 1, 45));
        {
            const float g = 0.5f + 0.5f * sinf(t * 3), r = h * 0.36f;
            float xy[8];
            xy[0] = cx; xy[1] = cy - r; xy[2] = cx + r * 0.866f; xy[3] = cy + r * 0.5f; xy[4] = cx - r * 0.866f; xy[5] = cy + r * 0.5f; xy[6] = xy[0]; xy[7] = xy[1];
            UiPolyline(xy, 4, 2.0f, 1.0f, kodi_shade(hi, 1, (int)(90 + 90 * g)));
        }
        break;
    }
    case UI_ICON_SCREEN:
    {
        const float sx = x + fmodf(t * 0.8f, 1.4f) * w - 0.2f * w;
        for (k = 0; by0 + k * 4 < by1; k++) UiRect(bx0, by0 + k * 4, bx1 - bx0, 1, D3DCOLOR_ARGB(46, 0, 0, 0));
        for (k = 0; k < 16; k++)
            kodi_cline(sx + k * 2, by0, sx + k * 2 - 30, by1, 2.0f, D3DCOLOR_ARGB((int)(70 * (1 - fabsf(k - 8) / 8.0f)), 255, 255, 255), bx0, by0, bx1, by1);
        break;
    }
    case UI_ICON_CONTROLS:
    {
        static const D3DCOLOR face[4] = { D3DCOLOR_ARGB(255, 80, 200, 90), D3DCOLOR_ARGB(255, 220, 70, 70), D3DCOLOR_ARGB(255, 60, 120, 230), D3DCOLOR_ARGB(255, 230, 190, 50) };
        static const char *const letter[4] = { "A", "B", "X", "Y" };
        for (k = 0; k < 8; k++)
        {
            const float z = fmodf(k / 8.0f + t * 0.25f, 1.0f), bx = bx0 + 12 + fmodf(k * 53.0f, bx1 - bx0 - 24), byy = by1 - 12 - z * (by1 - by0 - 24);
            const float r = 9 + 2.5f * sinf(t * 5 + k), a = 1 - fabsf(z - 0.5f) * 2;
            UiCircle(bx, byy, r, kodi_shade(face[k & 3], 1, (int)(60 + 120 * a)));
            UiText(UI_BOLD, 11, bx, byy, D3DCOLOR_ARGB((int)(200 * a), 255, 255, 255), letter[k & 3], UI_CENTER);
        }
        break;
    }
    case UI_ICON_SOUND:
    {
        const int n = 16;
        const float bw = (bx1 - bx0) / n;
        for (k = 0; k < n; k++)
        {
            const float v = 0.5f + 0.5f * sinf(t * 7 + k * 0.9f) * sinf(t * 3.1f + k * 0.4f), bh = 8 + v * (h * 0.5f);
            UiRoundRect(bx0 + k * bw, by1 - bh, bw - 4, bh, 3, kodi_shade(hi, 1, (int)(60 + 90 * v)), kodi_shade(hi, 1, (int)(30 + 50 * v)));
        }
        for (k = 0; k < 3; k++)
        {
            const float z = fmodf(k / 3.0f + t * 0.6f, 1.0f), r = 20 + z * (h * 0.42f - 26);
            UiRoundRing(cx - r, y + h * 0.4f - r, r * 2, r * 2, r, 2.0f, kodi_shade(hi, 1, (int)(170 * (1 - z))));
        }
        break;
    }
    case UI_ICON_SYSTEM:
    {
        // the tracks (fractions of the box), a pulse running along each twice
        static const float path[4][8] = { { 0, .2f, .3f, .2f, .38f, .32f, 1, .32f }, { 0, .78f, .2f, .78f, .3f, .62f, 1, .62f },
                                          { 1, .86f, .66f, .86f, .58f, .74f, 0, .74f }, { .52f, 0, .52f, .26f, .6f, .4f, .6f, 1 } };
        int j;
        for (k = 0; k < 4; k++)
        {
            float xy[8], len = 0, seg[3];
            for (j = 0; j < 4; j++) { xy[j * 2] = bx0 + path[k][j * 2] * (bx1 - bx0); xy[j * 2 + 1] = by0 + path[k][j * 2 + 1] * (by1 - by0); }
            UiPolyline(xy, 4, 2.0f, 1.0f, kodi_shade(hi, 1, 70));
            for (j = 0; j < 3; j++) { seg[j] = sqrtf((xy[j * 2 + 2] - xy[j * 2]) * (xy[j * 2 + 2] - xy[j * 2]) + (xy[j * 2 + 3] - xy[j * 2 + 1]) * (xy[j * 2 + 3] - xy[j * 2 + 1])); len += seg[j]; }
            for (j = 0; j < 2; j++)
            {
                float pos = fmodf(t * 0.5f + j * 0.5f + k * 0.17f, 1.0f) * len;
                int q;
                for (q = 0; q < 3; q++)
                {
                    if (pos <= seg[q] && seg[q] > 0)
                    {
                        const float f = pos / seg[q];
                        UiCircle(xy[q * 2] + (xy[q * 2 + 2] - xy[q * 2]) * f, xy[q * 2 + 1] + (xy[q * 2 + 3] - xy[q * 2 + 1]) * f, 3.5f, D3DCOLOR_ARGB(230, 255, 255, 255));
                        break;
                    }
                    pos -= seg[q];
                }
            }
        }
        break;
    }
    case UI_ICON_INTERFACE:
        for (k = 0; k < 6; k++)
        {
            const float z = fmodf(k / 6.0f + t * 0.18f, 1.0f), ww = 48, hh = 30;
            const float wx = bx0 + fmodf(k * 61.0f, bx1 - bx0 - ww) + sinf(t + k) * 6, wy = by1 - hh - z * (by1 - by0 - hh);
            const int a = (int)(120 * sinf(z * 3.14159f));
            if (wx < bx0 || wx + ww > bx1) continue;
            UiRoundRing(wx, wy, ww, hh, 5, 1.5f, kodi_shade(hi, 1, a));
            UiRect(wx, wy + 8, ww, 1.5f, kodi_shade(hi, 1, a));
            UiRect(wx + 5, wy + 13, 16, 12, kodi_shade(hi, 1, a / 3));
        }
        break;
    case UI_ICON_HD:
    {
        // big pixels growing sharper, again and again
        const float ph = fmodf(t * 0.6f, 1.0f);
        const float cell = 8 + 22 * (1 - ph) * (1 - ph);
        float px, py;
        for (py = by0; py < by1; py += cell)
            for (px = bx0; px < bx1; px += cell)
            {
                const float v = 0.5f + 0.5f * sinf(px * 0.03f + py * 0.05f + 1.3f) * cosf(px * 0.02f - py * 0.04f);
                UiRect(px, py, (px + cell > bx1 ? bx1 - px : cell) - 1, (py + cell > by1 ? by1 - py : cell) - 1, kodi_shade(c, 0.4f + 0.6f * v, 80));
            }
        break;
    }
    case UI_ICON_CHART:
        for (k = 0; k < 7; k++)
        {
            const float g = fmodf(t * 1.2f - k * 0.12f + 2.2f, 2.2f), v = (0.3f + 0.6f * ((k * 37) % 10) / 10.0f) * (g < 1 ? g : 1);
            const float bwid = (bx1 - bx0 - 6 * 8) / 7, bxx = bx0 + k * (bwid + 8);
            UiRoundRect(bxx, by1 - 4 - v * (h * 0.6f), bwid, v * (h * 0.6f), 4, kodi_shade(hi, 1, 100), kodi_shade(hi, 1, 50));
        }
        UiRect(bx0, by1 - 3, bx1 - bx0, 2, kodi_shade(hi, 1, 90));
        break;
    case UI_ICON_INFO:
    {
        for (k = 0; k < 30; k++)
        {
            const float sx = bx0 + fmodf(k * 97.31f, bx1 - bx0), sy = by0 + fmodf(k * 61.7f, by1 - by0);
            const int a = (int)(200 * (0.5f + 0.5f * sinf(t * 4 + k * 1.7f)));
            UiLine(sx - 3, sy, sx + 3, sy, 1.2f, D3DCOLOR_ARGB(a, 255, 255, 255));
            UiLine(sx, sy - 3, sx, sy + 3, 1.2f, D3DCOLOR_ARGB(a, 255, 255, 255));
        }
        {
            const float z = fmodf(t * 0.5f, 1.0f), sx = bx0 + z * (bx1 - bx0) * 1.3f, sy = by0 + z * (by1 - by0) * 0.6f;
            kodi_cline(sx - 40, sy - 18, sx, sy, 2.0f, D3DCOLOR_ARGB(200, 255, 255, 255), bx0, by0, bx1, by1);
        }
        break;
    }
    }
}
