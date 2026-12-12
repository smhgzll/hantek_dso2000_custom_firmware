#!/usr/bin/env python3
"""dsomod's identity: the mark, the wordmark and every file made from them.

The mark is a rounded screen tile with one trace on it that starts as a sine
and turns into a square wave. The wordmark is "dso" + "mod" in Inter Bold,
"mod" in the accent colour. Everything is drawn here, by code; the only
outside input is the Inter font (SIL OFL 1.1, docs/FONTS.md), whose glyphs
become outlines in the SVG files. docs/BRAND.md explains the identity.

  mkbrand.py INTER_DIR            the SVG and PNG files (assets/brand/,
                                  docs/images/); needs Inkscape
  mkbrand.py INTER_DIR --header   also src/dsomod/brand_art.h, the boot
                                  splash's alpha masks (brand.c, splash.c)
  mkbrand.py INTER_DIR --header-only   brand_art.h alone

INTER_DIR holds Inter-Bold.ttf and Inter-Medium.ttf from Inter 4.1's
extras/ttf/ (the archive whose SHA-256 docs/FONTS.md lists). hb-shape
(HarfBuzz) lays out the text, fontTools reads the outlines, Inkscape renders
the PNG files and the masks, Pillow reads them. With the same tools the
output is the same.
"""
import json, math, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, '..', '..'))            # workspace/custom_fw
REPO = os.path.normpath(os.path.join(FW, '..', '..'))
ASSETS = os.path.join(FW, 'assets', 'brand')
IMAGES = os.path.join(REPO, 'docs', 'images')
HEADER = os.path.join(FW, 'src', 'dsomod', 'brand_art.h')
THEMES = os.path.join(FW, 'mods', '60-dsomod', 'rootfs', 'usr', 'share', 'dsomod', 'themes')

# ------------------------------------------------------------------ colours
# The brand colours (web page, README, files on a PC) are Neon Lab's
# (docs/THEME_SPECIFICATION.md). On the scope the mark takes the colours of
# the theme in use; see tint() and splash.c.
BRAND = dict(bg=0x0B1020, bg2=0x0F1830, panel=0x19243B, panel_hi=0x2A3A5C,
             text=0xD8E6F5, text_dim=0x7C8DA8, grid=0x293950, axis=0x3E5478,
             ch2=0x38E5FF, accent=0x9B8CFF)
ON_LIGHT = dict(text=0x1B2236, accent=0x6A5CE0)     # the wordmark on white


def mix(a, b, t):
    """0xRRGGBB a .. b, t 0..1"""
    c = [round(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t) for s in (16, 8, 0)]
    return c[0] << 16 | c[1] << 8 | c[2]


def hx(c):
    return '#%06X' % c


def tint(p):
    """the mark's colours from a palette (a theme's or BRAND); the same
    formulas are in splash.c"""
    return dict(tile_top=mix(p['panel_hi'], p['accent'], 0.18), tile_bot=p['panel'],
                rim=mix(p['panel_hi'], p['accent'], 0.5), dots=p['axis'],
                trace0=p['ch2'], trace1=p['accent'], glow=p['accent'])


# ----------------------------------------------------------------- geometry
# The mark lives in a 100 x 100 box. Clear space around it: 25 units (a
# quarter of its size) on every side; see docs/BRAND.md.
TILE = (4, 4, 92, 92, 24)          # x, y, w, h, corner radius
SINE = (16, 47, 50, 17)            # x0, x1, centre, amplitude: one period
SQUARE_HI, SQUARE_LO = 33, 67
FALL_X, END_X = 67, 84
TRACE_W, TRACE_W_SMALL = 7.0, 9.0  # the small mark (32 px and less) is bolder
SMALL_SIZE = 28                    # the small mark in brand_art.h (dsomod menu title bar)
GLOW_SIGMA, GLOW_W, GLOW_OPACITY = 3.2, 1.6, 0.55


def trace_points():
    x0, x1, yc, a = SINE
    n = 48
    pts = [(x0 + (x1 - x0) * i / n, yc - a * math.sin(2 * math.pi * i / n)) for i in range(n + 1)]
    pts += [(x1, SQUARE_HI), (FALL_X, SQUARE_HI), (FALL_X, SQUARE_LO), (END_X, SQUARE_LO)]
    return pts


def trace_d():
    return 'M' + ' L'.join('%.3f,%.3f' % p for p in trace_points())


def dots_d():
    """the graticule hint: dotted divisions, drawn as round dots"""
    out = []
    for x in (27, 50, 73):
        for i in range(14):
            out.append((x, 16 + i * 5.23))
    for i in range(15):
        out.append((14 + i * 5.143, 50))
    return out


# ------------------------------------------------------------- the wordmark
_FONTS = {}


def font(inter, weight):
    from fontTools.ttLib import TTFont
    p = os.path.join(inter, 'Inter-%s.ttf' % weight)
    if p not in _FONTS:
        if not os.path.exists(p):
            sys.exit('mkbrand: no %s (INTER_DIR: Inter 4.1 extras/ttf)' % p)
        _FONTS[p] = TTFont(p)
    return p, _FONTS[p]


def text_d(inter, weight, text, size, x, base, tracking=0.0):
    """SVG outline of text: pen at x, baseline at base, size in px, tracking
    in em; returns (path data, advance)"""
    from fontTools.pens.svgPathPen import SVGPathPen
    from fontTools.pens.transformPen import TransformPen
    path, f = font(inter, weight)
    gs, order = f.getGlyphSet(), f.getGlyphOrder()
    s = size / f['head'].unitsPerEm
    out = subprocess.run(['hb-shape', '--output-format=json', '--no-glyph-names',
                          '--features=kern', path, text],
                         capture_output=True, text=True, check=True).stdout
    pen = SVGPathPen(gs, ntos=lambda v: ('%.2f' % v).rstrip('0').rstrip('.'))
    x0 = x
    glyphs = json.loads(out)
    for i, g in enumerate(glyphs):
        gs[order[g['g']]].draw(TransformPen(pen, (s, 0, 0, -s, x + g['dx'] * s, base - g['dy'] * s)))
        x += g['ax'] * s + (tracking * size if i < len(glyphs) - 1 else 0)
    return pen.getCommands(), x - x0


WORD_TRACK = -0.02                 # tighter than the font, as large type wants


def word_parts(inter, size, x, base):
    """'dso' and 'mod' outlines; returns (d_dso, d_mod, total advance)"""
    d1, a1 = text_d(inter, 'Bold', 'dso', size, x, base, WORD_TRACK)
    x2 = x + a1 + WORD_TRACK * size
    d2, a2 = text_d(inter, 'Bold', 'mod', size, x2, base, WORD_TRACK)
    return d1, d2, x2 + a2 - x


# --------------------------------------------------------------- SVG pieces
def mark_svg(col, small=False, glow=True, idp='m'):
    """the mark in its 100 x 100 box, colours from tint()"""
    x, y, w, h, r = TILE
    sw = TRACE_W_SMALL if small else TRACE_W
    d = trace_d()
    g = ['<defs>',
         '<linearGradient id="%s-tile" x1="0" y1="0" x2="0" y2="1">'
         '<stop offset="0" stop-color="%s"/><stop offset="1" stop-color="%s"/></linearGradient>'
         % (idp, hx(col['tile_top']), hx(col['tile_bot'])),
         '<linearGradient id="%s-trace" x1="%d" y1="0" x2="%d" y2="0" gradientUnits="userSpaceOnUse">'
         '<stop offset="0" stop-color="%s"/><stop offset="1" stop-color="%s"/></linearGradient>'
         % (idp, SINE[0], END_X, hx(col['trace0']), hx(col['trace1']))]
    if glow and not small:
        g.append('<filter id="%s-glow" x="-30%%" y="-30%%" width="160%%" height="160%%">'
                 '<feGaussianBlur stdDeviation="%.1f"/></filter>' % (idp, GLOW_SIGMA))
    g.append('</defs>')
    g.append('<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="url(#%s-tile)"/>' % (x, y, w, h, r, idp))
    g.append('<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="none" stroke="%s" '
             'stroke-opacity="0.45" stroke-width="1.5"/>' % (x + 0.75, y + 0.75, w - 1.5, h - 1.5, r - 0.7, hx(col['rim'])))
    if not small:
        g.append('<g fill="%s" fill-opacity="0.5">%s</g>' % (
            hx(col['dots']), ''.join('<circle cx="%.2f" cy="%.2f" r="0.75"/>' % p for p in dots_d())))
        if glow:
            g.append('<path d="%s" fill="none" stroke="%s" stroke-width="%.1f" stroke-linejoin="round" '
                     'stroke-linecap="round" opacity="%.2f" filter="url(#%s-glow)"/>'
                     % (d, hx(col['glow']), sw * GLOW_W, GLOW_OPACITY, idp))
    g.append('<path d="%s" fill="none" stroke="url(#%s-trace)" stroke-width="%.1f" '
             'stroke-linejoin="round" stroke-linecap="round"/>' % (d, idp, sw))
    return '\n'.join(g)


def mono_mark_svg(ink):
    """one colour: a solid tile with the trace cut out of it"""
    x, y, w, h, r = TILE
    return ('<defs><mask id="mono-cut"><rect width="100" height="100" fill="#fff"/>'
            '<path d="%s" fill="none" stroke="#000" stroke-width="%.1f" stroke-linejoin="round" '
            'stroke-linecap="round"/></mask></defs>'
            '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" mask="url(#mono-cut)"/>'
            % (trace_d(), TRACE_W_SMALL, x, y, w, h, r, hx(ink)))


def doc(w, h, body, title=None):
    t = '<title>%s</title>' % title if title else ''
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%g" height="%g" viewBox="0 0 %g %g">%s\n%s\n</svg>\n'
            % (w, h, w, h, t, body))


def logo_svg(inter, text, accent, ink=None, height=100):
    """horizontal logo: mark + wordmark; height in px; ink = one colour"""
    m = 100.0                              # the mark's box
    size = 62.0                            # wordmark font size against a 100 box
    gap = 22.0
    base = 72.0                            # baseline: x-height centred on the tile
    if ink is None:
        mark = mark_svg(tint(BRAND), idp='lg')
        d1, d2, adv = word_parts(inter, size, m + gap, base)
        word = '<path d="%s" fill="%s"/><path d="%s" fill="%s"/>' % (d1, hx(text), d2, hx(accent))
    else:
        mark = mono_mark_svg(ink)
        d1, d2, adv = word_parts(inter, size, m + gap, base)
        word = '<path d="%s" fill="%s"/><path d="%s" fill="%s" fill-opacity="0.72"/>' % (d1, hx(ink), d2, hx(ink))
    w = m + gap + adv + 4
    k = height / 100.0
    return doc(w * k, height, '<g transform="scale(%g)">%s%s</g>' % (k, mark, word), 'dsomod'), w * k


def splash_svg(inter, p, tagline, status, version):
    """the boot splash as a picture (for a PC; the scope draws its own,
    splash.c, with the same layout)"""
    L = splash_layout(inter)
    col = tint(p)
    bgd = ('<defs><linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="%s"/>'
           '<stop offset="1" stop-color="%s"/></linearGradient></defs><rect width="800" height="480" fill="url(#bg)"/>'
           % (hx(p['bg']), hx(p['bg2'])))
    k = L['mark_size'] / 100.0
    body = [bgd, '<g transform="translate(%d,%d) scale(%g)">%s</g>' % (L['mark_x'], L['mark_y'], k, mark_svg(col, idp='sp'))]
    d1, d2, _ = word_parts(inter, L['word_size'], L['word_x'], L['word_base'])
    body.append('<path d="%s" fill="%s"/><path d="%s" fill="%s"/>' % (d1, hx(p['text']), d2, hx(p['accent'])))
    d, a = text_d(inter, 'Medium', tagline, 14, L['word_x'] + 3, L['tag_base'])
    body.append('<path d="%s" fill="%s"/>' % (d, hx(p['text_dim'])))
    if version:
        d, a = text_d(inter, 'Medium', version, 14, 0, 0)
        body.append('<path transform="translate(%g,%g)" d="%s" fill="%s"/>' % (800 - 20 - a, 30, d, hx(p['text_dim'])))
    if status:
        d, a = text_d(inter, 'Medium', status, 14, 0, 0)
        body.append('<path transform="translate(%g,%g)" d="%s" fill="%s"/>' % ((800 - a) / 2, 444, d, hx(p['text_dim'])))
    return doc(800, 480, '\n'.join(body), 'dsomod boot splash')


def banner_svg(inter):
    """README banner, 1280 x 320, dark"""
    p = BRAND
    W, Hh = 1280, 320
    body = ['<defs><linearGradient id="bn" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="%s"/>'
            '<stop offset="1" stop-color="%s"/></linearGradient>'
            '<radialGradient id="bnl" cx="0.3" cy="0.45" r="0.55"><stop offset="0" stop-color="%s" stop-opacity="0.22"/>'
            '<stop offset="1" stop-color="%s" stop-opacity="0"/></radialGradient></defs>'
            % (hx(p['bg']), hx(p['bg2']), hx(p['accent']), hx(p['accent'])),
            '<rect width="%d" height="%d" rx="18" fill="url(#bn)"/>' % (W, Hh),
            '<rect width="%d" height="%d" rx="18" fill="url(#bnl)"/>' % (W, Hh)]
    # a faint graticule: 10 x 4 divisions
    lines = []
    for i in range(1, 16):
        lines.append('<line x1="%d" y1="0" x2="%d" y2="%d"/>' % (i * 80, i * 80, Hh))
    for j in range(1, 4):
        lines.append('<line x1="0" y1="%d" x2="%d" y2="%d"/>' % (j * 80, W, j * 80))
    body.append('<g stroke="%s" stroke-opacity="0.55" stroke-width="1">%s</g>' % (hx(p['grid']), ''.join(lines)))
    ms = 150
    x0, y0 = 120, (Hh - ms) / 2 - 14
    body.append('<g transform="translate(%g,%g) scale(%g)">%s</g>' % (x0, y0, ms / 100.0, mark_svg(tint(p), idp='bn')))
    size = 104
    wx = x0 + ms + 38
    base = y0 + ms / 2 + 0.36 * size
    d1, d2, adv = word_parts(inter, size, wx, base)
    body.append('<path d="%s" fill="%s"/><path d="%s" fill="%s"/>' % (d1, hx(p['text']), d2, hx(p['accent'])))
    d, a = text_d(inter, 'Medium', 'Unofficial custom firmware for Hantek DSO2000 oscilloscopes', 26, wx + 4, base + 54)
    body.append('<path d="%s" fill="%s"/>' % (d, hx(p['text_dim'])))
    return doc(W, Hh, '\n'.join(body), 'dsomod')


# ------------------------------------------------------- the splash layout
def splash_layout(inter):
    """where the mark and the wordmark sit on the 800 x 480 splash; splash.c
    uses the numbers from brand_art.h"""
    ms, ws, gap = 128, 80, 30
    _, _, adv = word_parts(inter, ws, 0, 0)
    gw = ms + gap + adv
    mx = int(round((800 - gw) / 2))
    my = 240 - ms // 2 - 30
    wx = mx + ms + gap
    base = my + ms // 2 + int(round(0.36 * ws))
    return dict(mark_size=ms, mark_x=mx, mark_y=my, word_size=ws, word_x=wx, word_base=base,
                word_adv=adv, tag_base=base + 40)


# ----------------------------------------------------------------- render
def inkscape(svg, png, w=None, h=None):
    cmd = ['inkscape', svg, '--export-type=png', '--export-filename=' + png]
    if w:
        cmd.append('--export-width=%d' % w)
    if h:
        cmd.append('--export-height=%d' % h)
    subprocess.run(cmd, check=True, capture_output=True)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write(text)
    print('  ', os.path.relpath(path, REPO))


def make_files(inter):
    print('mkbrand: files')
    col = tint(BRAND)
    write(os.path.join(ASSETS, 'dsomod-mark.svg'), doc(100, 100, mark_svg(col), 'dsomod'))
    write(os.path.join(ASSETS, 'dsomod-mark-small.svg'), doc(100, 100, mark_svg(col, small=True), 'dsomod'))
    write(os.path.join(ASSETS, 'favicon.svg'), doc(100, 100, mark_svg(col, small=True, idp='f'), 'dsomod'))
    s, _ = logo_svg(inter, BRAND['text'], BRAND['accent'])
    write(os.path.join(ASSETS, 'dsomod-logo.svg'), s)
    s, _ = logo_svg(inter, ON_LIGHT['text'], ON_LIGHT['accent'])
    write(os.path.join(ASSETS, 'dsomod-logo-on-light.svg'), s)
    s, _ = logo_svg(inter, 0, 0, ink=0x000000)
    write(os.path.join(ASSETS, 'dsomod-logo-mono-black.svg'), s)
    s, _ = logo_svg(inter, 0, 0, ink=0xFFFFFF)
    write(os.path.join(ASSETS, 'dsomod-logo-mono-white.svg'), s)
    s, _ = logo_svg(inter, BRAND['text'], BRAND['accent'], height=28)
    write(os.path.join(ASSETS, 'dsomod-logo-header.svg'), s)
    write(os.path.join(ASSETS, 'dsomod-splash.svg'),
          splash_svg(inter, BRAND, 'custom firmware for DSO2000', 'Starting the oscilloscope…', ''))
    write(os.path.join(IMAGES, 'dsomod-banner.svg'), banner_svg(inter))

    print('mkbrand: PNG files')
    j = os.path.join
    for name, w, h in (('favicon.svg', 16, 16), ('favicon.svg', 32, 32), ('favicon.svg', 64, 64)):
        out = j(ASSETS, 'favicon-%d.png' % w)
        inkscape(j(ASSETS, 'dsomod-mark-small.svg' if w <= 32 else 'dsomod-mark.svg'), out, w, h)
        print('  ', os.path.relpath(out, REPO))
    for name, out, w, h in (('dsomod-mark.svg', 'dsomod-mark-512.png', 512, 512),
                            ('dsomod-logo.svg', 'dsomod-logo.png', None, 200),
                            ('dsomod-logo-on-light.svg', 'dsomod-logo-on-light.png', None, 200),
                            ('dsomod-logo-mono-black.svg', 'dsomod-logo-mono-black.png', None, 200),
                            ('dsomod-logo-mono-white.svg', 'dsomod-logo-mono-white.png', None, 200),
                            ('dsomod-splash.svg', 'dsomod-splash-800x480.png', 800, 480)):
        inkscape(j(ASSETS, name), j(ASSETS, out), w, h)
        print('  ', os.path.relpath(j(ASSETS, out), REPO))
    inkscape(j(IMAGES, 'dsomod-banner.svg'), j(IMAGES, 'dsomod-banner.png'), 1280, 320)
    print('  ', os.path.relpath(j(IMAGES, 'dsomod-banner.png'), REPO))


# ------------------------------------------------------- brand_art.h masks
def mask(svg_body, w, h, tmp):
    """render white shapes on transparent at w x h px; returns alpha bytes"""
    from PIL import Image
    p = os.path.join(tmp, 'm.svg')
    with open(p, 'w') as f:
        f.write(doc(w, h, svg_body))
    inkscape(p, p[:-4] + '.png', w, h)
    im = Image.open(p[:-4] + '.png').convert('RGBA')
    return im.getchannel('A').tobytes()


def bbox(a, w, h):
    xs = [i % w for i, v in enumerate(a) if v]
    ys = [i // w for i, v in enumerate(a) if v]
    if not xs:
        return 0, 0, 0, 0
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1


def packbits(b):
    """c < 128: c+1 literal bytes follow; c >= 128: the next byte c-125 times"""
    out = bytearray()
    i, n = 0, len(b)
    while i < n:
        j = i
        while j < n and j - i < 130 and b[j] == b[i]:
            j += 1
        if j - i >= 3:
            out += bytes((j - i + 125, b[i]))
            i = j
            continue
        k = i
        lit = bytearray()
        while k < n and len(lit) < 128:
            if k + 2 < n and b[k] == b[k + 1] == b[k + 2]:
                break
            lit.append(b[k])
            k += 1
        out += bytes((len(lit) - 1,)) + lit
        i = k
    return bytes(out)


def unpackbits(b, n):
    out = bytearray()
    i = 0
    while len(out) < n:
        c = b[i]
        if c < 128:
            out += b[i + 1:i + 2 + c]
            i += 2 + c
        else:
            out += bytes((b[i + 1],)) * (c - 125)
            i += 2
    return bytes(out)


def make_header(inter):
    """the splash's layers as alpha masks at their size on the 800 x 480
    screen, and the small mark's, each cut to its bounding box and
    PackBits-compressed"""
    print('mkbrand: masks for', os.path.relpath(HEADER, REPO))
    L = splash_layout(inter)
    ms = L['mark_size']
    k = ms / 100.0
    x, y, w, h, r = TILE
    d = trace_d()
    W = '#FFFFFF'
    layers = [
        ('TILE', 'mark', '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s"/>' % (x, y, w, h, r, W)),
        ('RIM', 'mark', '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="none" stroke="%s" stroke-opacity="0.45" stroke-width="1.5"/>'
         % (x + 0.75, y + 0.75, w - 1.5, h - 1.5, r - 0.7, W)),
        ('DOTS', 'mark', '<g fill="%s" fill-opacity="0.5">%s</g>' % (W, ''.join('<circle cx="%.2f" cy="%.2f" r="0.75"/>' % p for p in dots_d()))),
        ('GLOW', 'mark', '<defs><filter id="g" x="-30%%" y="-30%%" width="160%%" height="160%%"><feGaussianBlur stdDeviation="%.1f"/></filter></defs>'
         '<path d="%s" fill="none" stroke="%s" stroke-width="%.1f" stroke-linejoin="round" stroke-linecap="round" opacity="%.2f" filter="url(#g)"/>'
         % (GLOW_SIGMA, d, W, TRACE_W * GLOW_W, GLOW_OPACITY)),
        ('TRACE', 'mark', '<path d="%s" fill="none" stroke="%s" stroke-width="%.1f" stroke-linejoin="round" stroke-linecap="round"/>' % (d, W, TRACE_W)),
    ]
    # the small mark (dsomod menu title): tile and a bolder trace, no
    # graticule and no glow; its positions are relative to the mark's corner
    small = [
        ('SMALL_TILE', '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s"/>' % (x, y, w, h, r, W)),
        ('SMALL_TRACE', '<path d="%s" fill="none" stroke="%s" stroke-width="%.1f" stroke-linejoin="round" stroke-linecap="round"/>' % (d, W, TRACE_W_SMALL)),
    ]
    d1, d2, adv = word_parts(inter, L['word_size'], 0, 0)
    out = []
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, kind, body in layers:
            a = mask('<g transform="scale(%g)">%s</g>' % (k, body), ms, ms, tmp)
            out.append((name, L['mark_x'], L['mark_y'], ms, ms, a))
        for name, body in small:
            a = mask('<g transform="scale(%g)">%s</g>' % (SMALL_SIZE / 100.0, body), SMALL_SIZE, SMALL_SIZE, tmp)
            out.append((name, 0, 0, SMALL_SIZE, SMALL_SIZE, a))
        # the wordmark: a box from the pen position, ascender to descender
        ww = int(math.ceil(adv)) + 4
        asc = int(math.ceil(L['word_size'] * 0.97))
        dsc = int(math.ceil(L['word_size'] * 0.25))
        for name, dd in (('DSO', d1), ('MOD', d2)):
            a = mask('<path transform="translate(2,%d)" d="%s" fill="%s"/>' % (asc, dd, W), ww, asc + dsc, tmp)
            out.append((name, L['word_x'] - 2, L['word_base'] - asc, ww, asc + dsc, a))
    lines = ['/* brand_art.h - generated by scripts/brand/mkbrand.py --header; do not edit.',
             ' *',
             ' * The dsomod boot splash\'s artwork (docs/BRAND.md): the mark (a screen',
             ' * tile with a trace that turns from a sine into a square wave) and the',
             ' * wordmark "dso" + "mod" (Inter Bold, SIL Open Font License 1.1,',
             ' * docs/licenses/OFL-Inter.txt), as 8-bit alpha masks placed on the',
             ' * 800 x 480 screen, and the small mark (BRAND_SMALL_*) placed from its',
             ' * own corner. brand.c paints each layer in the colours of the display',
             ' * theme in use. Each mask is cut to its bounding box and',
             ' * PackBits-compressed: a byte c < 128 is followed by c + 1 literal bytes,',
             ' * a byte c >= 128 by one byte repeated c - 125 times.',
             ' *',
             ' * The artwork is part of dsomod, under the repository\'s licence.',
             ' */',
             '#pragma once',
             '#include <stdint.h>',
             '',
             'typedef struct { int16_t x, y, w, h; uint32_t size; const uint8_t *data; } brand_mask_t;',
             '',
             '#define BRAND_MARK_X %d' % L['mark_x'],
             '#define BRAND_MARK_Y %d' % L['mark_y'],
             '#define BRAND_MARK_SIZE %d' % ms,
             '#define BRAND_TRACE_X0 %d     /* the trace colour runs from CH2 here ... */' % int(round(L['mark_x'] + SINE[0] * k)),
             '#define BRAND_TRACE_X1 %d     /* ... to the accent here */' % int(round(L['mark_x'] + END_X * k)),
             '#define BRAND_WORD_X %d' % L['word_x'],
             '#define BRAND_WORD_BASE %d' % L['word_base'],
             '#define BRAND_WORD_W %d' % int(math.ceil(L['word_adv'])),
             '#define BRAND_TAG_BASE %d' % L['tag_base'],
             '#define BRAND_SMALL_SIZE %d   /* the small mark; its masks are placed from its corner */' % SMALL_SIZE,
             '#define BRAND_SMALL_TRACE_X0 %d' % int(round(SINE[0] * SMALL_SIZE / 100.0)),
             '#define BRAND_SMALL_TRACE_X1 %d' % int(round(END_X * SMALL_SIZE / 100.0)),
             '']
    names = []
    for name, ox, oy, mw, mh, a in out:
        x0, y0, x1, y1 = bbox(a, mw, mh)
        cut = b''.join(a[(y0 + j) * mw + x0:(y0 + j) * mw + x1] for j in range(y1 - y0))
        pk = packbits(cut)
        assert unpackbits(pk, len(cut)) == cut
        total += len(pk)
        lines.append('static const uint8_t BRAND_%s_DATA[%d] = {' % (name, len(pk)))
        for i in range(0, len(pk), 20):
            lines.append('    ' + ','.join('%d' % v for v in pk[i:i + 20]) + ',')
        lines.append('};')
        names.append('    [BRAND_%s] = { %d, %d, %d, %d, %d, BRAND_%s_DATA },' % (name, ox + x0, oy + y0, x1 - x0, y1 - y0, len(cut), name))
        print('   %-6s %3dx%-3d at %3d,%3d  %6d -> %5d bytes' % (name, x1 - x0, y1 - y0, ox + x0, oy + y0, len(cut), len(pk)))
    lines.append('')
    lines.append('enum { %s, BRAND_N };' % ', '.join('BRAND_%s' % o[0] for o in out))
    lines.append('static const brand_mask_t BRAND_MASKS[BRAND_N] = {')
    lines += names
    lines.append('};')
    write(HEADER, '\n'.join(lines) + '\n')
    print('mkbrand: %d bytes of mask data' % total)


if __name__ == '__main__':
    if len(sys.argv) < 2 or not os.path.isdir(sys.argv[1]):
        sys.exit(__doc__)
    if '--header-only' not in sys.argv[2:]:
        make_files(sys.argv[1])
    if '--header' in sys.argv[2:] or '--header-only' in sys.argv[2:]:
        make_header(sys.argv[1])
