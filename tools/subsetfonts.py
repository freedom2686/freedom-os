"""Готує fonts/*.ttf: лишає латиницю, кирилицю, грецьку й розділові знаки, прибирає підказки та зайві таблиці.
Потрібен fonttools. Запуск: python tools/subsetfonts.py <каталог з оригіналами шрифтів, імена - нижче>"""
import os, sys
from fontTools import subset
from fontTools.ttLib import TTFont

RANGES = [(0x20, 0x17F), (0x192, 0x192), (0x218, 0x21B), (0x2C6, 0x2DD), (0x384, 0x3CE), (0x400, 0x4FF), (0x1E80, 0x1E85), (0x1EF2, 0x1EF3), (0x2010, 0x2027), (0x2030, 0x203A), (0x2044, 0x2044),
          (0x20A0, 0x20BF), (0x2105, 0x2105), (0x2113, 0x2116), (0x2122, 0x2122), (0x2190, 0x2195), (0x21BA, 0x21BB), (0x2302, 0x2302), (0x2202, 0x2265), (0x2500, 0x25CF), (0x2713, 0x2717)]
src, dst = sys.argv[1], os.path.join(os.path.dirname(__file__), '..', 'fonts')
os.makedirs(dst, exist_ok=True)
for a, b in (('Roboto-Regular.ttf', 'sans.ttf'), ('Roboto-Bold.ttf', 'bold.ttf'), ('DejaVuSansMono.ttf', 'mono.ttf'),
             ('FixelText-Regular.ttf', 'fixel.ttf'), ('FixelText-SemiBold.ttf', 'fixelb.ttf'), ('Arsenal-Regular.ttf', 'arsenal.ttf'), ('Arsenal-Bold.ttf', 'arsenalb.ttf')):
    o = subset.Options()
    o.hinting = False; o.layout_features = []; o.name_IDs = [0, 1, 2, 13, 14]; o.notdef_outline = True; o.legacy_cmap = False
    o.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'DSIG', 'LTSH', 'VDMX', 'hdmx', 'gasp', 'kern', 'FFTM', 'post']
    f = TTFont(os.path.join(src, a))
    s = subset.Subsetter(o)
    s.populate(unicodes=[c for x, y in RANGES for c in range(x, y + 1)])
    s.subset(f)
    f.save(os.path.join(dst, b))
    print(b, os.path.getsize(os.path.join(dst, b)), 'glyphs', f['maxp'].numGlyphs)
