# The app's images, in SEGAEMU's style: python arte.py   (writes *.z for ui.h, and sce_sys/)
# *.z: width, height (16 bits each), bytes a pixel (8 bits: 4 the screen's colours, 1 a mask), and the pixels with zlib
import math, struct, zlib, pathlib
from PIL import Image, ImageDraw, ImageFont, ImageFilter
D = pathlib.Path(__file__).resolve().parent
F = D.parent.parent / 'upstream/assets/fonts'
WHITE, YELLOW, ORANGE = (223, 231, 251), (255, 210, 63), (255, 154, 31)
CON = D / 'sce_sys/livearea/contents'

def save(name, im, n=4):
    im = im.convert('RGBA' if n == 4 else 'L')
    (D / (name + '.z')).write_bytes(struct.pack('<HHB', *im.size, n) + zlib.compress(im.tobytes(), 9))
def gradient(w, h, stops):
    im = Image.new('RGB', (1, h))
    for y in range(h):
        t = y / (h - 1)
        for (a, ca), (b, cb) in zip(stops, stops[1:]):
            if a <= t <= b:
                k = (t - a) / (b - a); im.putpixel((0, y), tuple(round(p + (q - p) * k) for p, q in zip(ca, cb))); break
    return im.resize((w, h))
def logo(width):                                  # MODEL1 with its line under it
    S = 4; f = ImageFont.truetype(str(F / 'BarlowCondensed-BoldItalic.ttf'), 400)
    a, b = f.getbbox('MODEL'), f.getbbox('1'); adv = f.getlength('MODEL')
    im = Image.new('RGBA', (int(adv + b[2]) + 40, 460)); d = ImageDraw.Draw(im)
    d.text((10, 0), 'MODEL', font=f, fill=WHITE, stroke_width=5, stroke_fill=WHITE)
    d.text((10 + adv + 8, 0), '1', font=f, fill=YELLOW, stroke_width=5, stroke_fill=YELLOW)
    im = im.crop(im.getbbox()); w, h = im.size
    out = Image.new('RGBA', (w + 16, h + 62)); out.alpha_composite(im, (12, 0))
    bar = Image.new('RGB', (w + 16, 1))
    for x in range(w + 16): bar.putpixel((x, 0), tuple(round(p + (q - p) * x / (w + 16)) for p, q in zip(YELLOW, ORANGE)))
    m = Image.new('L', out.size); ImageDraw.Draw(m).polygon([(8, h + 26), (w + 16, h + 26), (w + 8, h + 61), (0, h + 61)], fill=255)
    out.paste(bar.resize(out.size), (0, 0), m)
    return out.resize((width, round(out.height * width / out.width)), Image.LANCZOS)
def grid(im, top, colour=(58, 86, 190)):          # the floor, in perspective
    w, h = im.size; S = 3; g = Image.new('L', (w * S, h * S)); d = ImageDraw.Draw(g); H = (h - top) * S
    for i in range(-40, 41): d.line([(w * S / 2 + i * 14 * S, top * S), (w * S / 2 + i * w * S * 0.21, h * S)], fill=200, width=S)
    for i in range(1, 30): d.line([(0, top * S + H / i ** 1.25), (w * S, top * S + H / i ** 1.25)], fill=200, width=S)
    g = g.resize((w, h), Image.LANCZOS); fade = Image.new('L', (1, h), 0)
    for y in range(top, h): fade.putpixel((0, y), min(255, 90 + int(150 * min(1, (y - top) / (h - top) * 2.5))))
    a = Image.composite(g, Image.new('L', (w, h)), Image.new('L', (w, h), 255)); f = fade.resize((w, h))
    a = Image.merge('L', [Image.eval(a, lambda v: v)]); from PIL import ImageChops
    im.paste(colour, (0, 0), ImageChops.multiply(a, f)); return im
def stick(size):                                  # a joystick in flat polygons, as the board draws them
    S = size * 8; im = Image.new('RGBA', (S, S)); d = ImageDraw.Draw(im)
    sh = lambda c, k: tuple(max(0, min(255, round(v * k))) for v in c) + (255,)
    u = S / 100; base = (190, 203, 240)
    top = [(16, 82), (28, 74), (72, 74), (84, 82), (72, 90), (28, 90)]
    d.polygon([(x * u, y * u) for x, y in [(16, 82), (28, 90), (28, 99), (16, 91)]], fill=sh(base, .55))
    d.polygon([(x * u, y * u) for x, y in [(28, 90), (72, 90), (72, 99), (28, 99)]], fill=sh(base, .75))
    d.polygon([(x * u, y * u) for x, y in [(72, 90), (84, 82), (84, 91), (72, 99)]], fill=sh(base, .45))
    d.polygon([(x * u, y * u) for x, y in top], fill=sh(base, 1.1))
    d.polygon([(x * u, y * u) for x, y in [(43, 48), (50, 48), (50, 84), (43, 82)]], fill=sh(base, .8))
    d.polygon([(x * u, y * u) for x, y in [(50, 48), (57, 48), (57, 82), (50, 84)]], fill=sh(base, .5))
    R, cx, cy, N, M = 31, 50, 32, 8, 5; L = (-.5, -.62, .6)
    P = lambda i, j: (math.sin(math.pi * j / M) * math.cos(2 * math.pi * (i + .3) / N), -math.cos(math.pi * j / M), math.sin(math.pi * j / M) * math.sin(2 * math.pi * (i + .3) / N))
    tilt = lambda p: (p[0], p[1] * .93 - p[2] * .36, p[1] * .36 + p[2] * .93)
    for j in range(M):
        for i in range(N):
            q = [tilt(P(*a)) for a in ((i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1))]
            n = [sum(c) / 4 for c in zip(*q)]; l = math.sqrt(sum(v * v for v in n)); n = [v / l for v in n]
            if n[2] < -.05: continue
            k = .42 + .75 * max(0, sum(a * b for a, b in zip(n, L)))
            c = tuple(min(255, v * k + max(0, k - .98) * 500) for v in YELLOW) + (255,)
            d.polygon([((cx + R * p[0]) * u, (cy + R * p[1]) * u) for p in q], fill=tuple(round(v) for v in c))
    return im.resize((size, size), Image.LANCZOS)
def font(name, size):                             # masks one after another, and where each goes
    f = ImageFont.truetype(str(F / 'BarlowCondensed-SemiBold.ttf'), size); W = 512; x = y = row = 0; g = []; sheet = Image.new('L', (W, 1024))
    for ch in [chr(c) for c in range(32, 127)] + list('áéíóúñÁÉÍÓÚÑ¿¡·…'):
        b = f.getbbox(ch); w, h = max(0, b[2] - b[0]), max(0, b[3] - b[1])
        if x + w + 1 > W: x = 0; y += row + 1; row = 0
        ImageDraw.Draw(sheet).text((x - b[0], y - b[1]), ch, font=f, fill=255)
        g.append(struct.pack('<7h', ord(ch), x, y, w, h, b[0], b[1]) + struct.pack('<h', round(f.getlength(ch)))); x += w + 1; row = max(row, h)
    (D / (name + '.f')).write_bytes(struct.pack('<H', len(g)) + b''.join(g)); save(name, sheet.crop((0, 0, W, y + row + 1)), 1)
def button(which, size=26):
    S = size * 8; im = Image.new('RGBA', (S, S)); d = ImageDraw.Draw(im); w = S // 11
    d.ellipse((0, 0, S - 1, S - 1), fill=(40, 58, 112, 255)); a, b = S * .3, S * .7
    if which == 'x': d.line((a, a, b, b), fill=(140, 180, 255, 255), width=w); d.line((a, b, b, a), fill=(140, 180, 255, 255), width=w)
    elif which == 's': a, b = S * .32, S * .68; d.line([(a, a), (b, a), (b, b), (a, b), (a, a), (b, a)], fill=(235, 130, 190, 255), width=w, joint='curve')
    else: d.line([(S / 2, S * .25), (S * .74, S * .67), (S * .26, S * .67), (S / 2, S * .25), (S * .74, S * .67)], fill=(110, 220, 170, 255), width=w, joint='curve')
    return im.resize((size, size), Image.LANCZOS)

NIGHT = [(0, (9, 18, 50)), (.75, (4, 8, 28)), (1, (2, 5, 18))]
BLUE = [(0, (24, 38, 112)), (.58, (10, 20, 62)), (1, (3, 6, 24))]
save('fondo', gradient(960, 544, NIGHT)); save('titulo', logo(230))
s = grid(gradient(960, 544, BLUE), 330); l = logo(470); s.paste(l, (245, 110), l); save('portada', s)
for p in sorted((D / 'fotos').glob('*.png')): save('foto_' + p.stem, Image.open(p).convert('RGB').resize((480, 272), Image.LANCZOS))
for n, size in (('letra34', 34), ('letra24', 24)): font(n, size)
save('cruz', button('x')); save('triangulo', button('t')); save('cuadrado', button('s'))

def indexed(im, path): im.convert('RGB').quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(path, optimize=True)
bg = grid(gradient(840, 500, BLUE), 290); l = logo(420); bg.paste(l, (210, 62), l); indexed(bg, CON / 'bg.png')
st = gradient(280, 158, [(0, (34, 58, 150)), (1, (12, 22, 62))]); l = logo(170); st.paste(l, (55, (158 - l.height) // 2), l); indexed(st, CON / 'startup.png')
ic = gradient(128, 128, [(0, (34, 58, 150)), (1, (5, 9, 30))]); j = stick(80); ic.paste(j, (24, 6), j); l = logo(100); ic.paste(l, (14, 91), l); indexed(ic, D / 'sce_sys/icon0.png')
