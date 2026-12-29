"""Генерує tests/imgs_gen.h: маленькі картинки всіх підтримуваних різновидів і пікселі, які з них мають вийти.
Потрібен Pillow. Запуск: python tools/genimgs.py > tests/imgs_gen.h"""
import io, random, sys
from PIL import Image

random.seed(1)
W, H = 37, 21

def smooth(mode='RGB'):
    im = Image.new('RGBA', (W, H))
    for y in range(H):
        for x in range(W):
            im.putpixel((x, y), (x * 255 // (W - 1), y * 255 // (H - 1), (x + y) * 255 // (W + H - 2), 255 if mode != 'RGBA' else (x * 11 + y * 7) % 256))
    return im.convert(mode)

out, n = [], 0

def add(name, data, want, tol):
    want = want.convert('RGBA')
    b = ','.join(str(v) for v in data)
    p = ','.join('0x%08Xu' % (a << 24 | r << 16 | g << 8 | b_) for r, g, b_, a in (want.getpixel((x, y)) for y in range(want.height) for x in range(want.width)))
    out.append('static const uint8_t img%d[] = {%s};\nstatic const uint32_t px%d[] = {%s};' % (len(rows), b, len(rows), p))
    rows.append('    { "%s", img%d, sizeof img%d, %d, %d, px%d, %d },' % (name, len(rows), len(rows), want.width, want.height, len(rows), tol))

rows = []

def save(im, fmt, **kw):
    f = io.BytesIO()
    im.save(f, fmt, **kw)
    return f.getvalue()

for mode in ('RGB', 'RGBA', 'L', 'LA', 'P', '1'):
    im = smooth(mode) if mode not in ('P', '1', 'LA') else smooth('RGB').quantize(16) if mode == 'P' else smooth('RGBA').convert('LA') if mode == 'LA' else smooth('L').convert('1')
    add('png ' + mode, save(im, 'PNG'), im, 0)
im = smooth('RGB').quantize(4)
add('png 2 bit', save(im, 'PNG', bits=2), im, 0)
im = smooth('RGB').quantize(8)
add('png palette alpha', save(im, 'PNG', transparency=bytes([0, 128, 255])), Image.open(io.BytesIO(save(im, 'PNG', transparency=bytes([0, 128, 255])))), 0)
noise = Image.frombytes('RGB', (W, H), bytes(random.randrange(256) for _ in range(W * H * 3)))
add('png noise', save(noise, 'PNG'), noise, 0)
for q, sub, prog in ((90, 0, False), (90, 2, False), (85, 1, False), (90, 2, True), (80, 0, True)):
    d = save(smooth('RGB'), 'JPEG', quality=q, subsampling=sub, progressive=prog)
    add('jpeg q%d sub%d%s' % (q, sub, ' progressive' if prog else ''), d, Image.open(io.BytesIO(d)), 40 if sub else 6)
d = save(smooth('L'), 'JPEG', quality=90)
add('jpeg gray', d, Image.open(io.BytesIO(d)), 6)
d = save(smooth('RGB'), 'JPEG', quality=90, restart_marker_blocks=2)
add('jpeg restart', d, Image.open(io.BytesIO(d)), 40)
im = smooth('RGB').quantize(64)
add('gif', save(im, 'GIF'), im, 0)
add('gif interlaced', save(im, 'GIF', interlace=1), im, 0)
for mode in ('RGB', 'P', '1'):
    im = smooth('RGB') if mode == 'RGB' else smooth('RGB').quantize(32) if mode == 'P' else smooth('L').convert('1')
    add('bmp ' + mode, save(im, 'BMP'), im, 0)

def webp(im, tol, name, **kw):
    d = save(im, 'WEBP', **kw)
    add('webp ' + name, d, Image.open(io.BytesIO(d)), tol)
big = Image.frombytes('RGB', (W, H), bytes(random.randrange(256) for _ in range(W * H * 3))).resize((90, 70), Image.BICUBIC)      # усі режими передбачення
webp(smooth('RGB'), 3, 'smooth', quality=80)
webp(smooth('RGBA'), 3, 'alpha', quality=80)
webp(big, 3, 'noise q30', quality=30, method=6)
webp(big, 3, 'noise q90', quality=90, method=4)
webp(big, 3, 'noise q0', quality=0, method=0)
webp(smooth('RGB'), 0, 'lossless', lossless=True)
webp(smooth('RGBA'), 0, 'lossless alpha', lossless=True, exact=True)
webp(big, 0, 'lossless noise', lossless=True, method=6)
webp(smooth('RGB').quantize(4).convert('RGB'), 0, 'lossless 4 colours', lossless=True)
webp(smooth('L').convert('1').convert('RGB'), 0, 'lossless 2 colours', lossless=True)
webp(smooth('RGB').quantize(100).convert('RGB'), 0, 'lossless 100 colours', lossless=True)
ic = smooth('RGBA').resize((32, 32))
add('ico png', save(ic, 'ICO', sizes=[(16, 16), (32, 32)]), ic, 0)
add('ico bmp', save(ic, 'ICO', sizes=[(16, 16), (32, 32)], bitmap_format='bmp'), ic, 0)

fr = [Image.new('RGB', (8, 8), c) for c in ((255, 0, 0), (0, 255, 0), (0, 0, 255))]
anim = save(fr[0], 'GIF', save_all=True, append_images=fr[1:], duration=[100, 200, 300], loop=0)

sys.stdout.reconfigure(encoding='utf-8', newline='\n')
print('/* Згенеровано tools/genimgs.py */')
print('\n'.join(out))
print('static const uint8_t anim_gif[] = {%s};' % ','.join(map(str, anim)))
print('static const struct { const char *name; const uint8_t *d; uint32_t n; int w, h; const uint32_t *px; int tol; } imgs[] = {')
print('\n'.join(rows))
print('};')
