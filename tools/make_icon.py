#!/usr/bin/env python3
"""make_icon.py [icon.png] - FruitScape's home-screen icon: an orange in a red, gold-trimmed cape, with a sword and a
shield. Our own drawing (flat colors, heavy outlines), made here with Pillow: no game artwork is used."""
import math, os, sys
from PIL import Image, ImageDraw

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'icon.png')
S, F = 1024, 256
LINE = (38, 22, 10, 255)


def turned(points, angle, ox, oy):
    a = math.radians(angle); c, s = math.cos(a), math.sin(a)
    return [(ox + x * c - y * s, oy + x * s + y * c) for x, y in points]


def shape(d, points, fill, width=14, outline=LINE):
    d.polygon(points, fill=fill)
    d.line(points + [points[0]], fill=outline, width=width, joint='curve')


im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
# the tile: dark stone, lighter toward the top
tile = Image.new('RGBA', (S, S))
td = ImageDraw.Draw(tile)
for y in range(S):
    t = y / (S - 1)
    td.line([(0, y), (S, y)], fill=(int(74 - 34 * t), int(62 - 30 * t), int(46 - 24 * t), 255))
mask = Image.new('L', (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle((0, 0, S - 1, S - 1), radius=224, fill=255)
im.paste(tile, (0, 0), mask)
d = ImageDraw.Draw(im)
d.rounded_rectangle((10, 10, S - 11, S - 11), radius=214, outline=(24, 17, 10, 255), width=20)

# the cape, behind the orange: red, a darker fold, a gold hem
cape = [(330, 300), (694, 300), (790, 560), (850, 880), (735, 925), (622, 880), (512, 930), (402, 880), (289, 925), (174, 880), (234, 560)]
shape(d, cape, (181, 26, 30, 255))
d.polygon([(512, 300), (694, 300), (790, 560), (850, 880), (735, 925), (622, 880), (512, 930)], fill=(143, 17, 22, 255))
hem = [(174, 880), (289, 925), (402, 880), (512, 930), (622, 880), (735, 925), (850, 880)]
d.line(hem, fill=(244, 196, 48, 255), width=30, joint='curve')
d.line([(190, 842), (289, 884), (402, 840), (512, 888), (622, 840), (735, 884), (834, 842)], fill=LINE, width=8, joint='curve')
d.line(cape + [cape[0]], fill=LINE, width=14, joint='curve')

# the orange
box = (262, 300, 762, 790)
d.ellipse(box, fill=(255, 140, 26, 255))
cut = Image.new('L', (S, S), 0)                                      # the shaded side: a crescent, lower right
cd = ImageDraw.Draw(cut)
cd.ellipse(box, fill=255)
cd.ellipse((212, 240, 700, 716), fill=0)
im.paste(Image.new('RGBA', (S, S), (214, 96, 0, 255)), (0, 0), cut)
d = ImageDraw.Draw(im)
d.ellipse((330, 360, 470, 450), fill=(255, 190, 110, 255))           # the shine
for x, y in ((560, 420), (630, 520), (520, 560), (600, 650), (450, 640), (680, 610), (400, 520)):
    d.ellipse((x - 9, y - 9, x + 9, y + 9), fill=(226, 108, 6, 255))   # the peel's dimples
d.ellipse(box, outline=LINE, width=14)

# the cape's shoulders and clasp, over the orange
shape(d, [(300, 372), (352, 300), (470, 300), (420, 352)], (181, 26, 30, 255), 12)
shape(d, [(724, 372), (672, 300), (554, 300), (604, 352)], (143, 17, 22, 255), 12)
d.ellipse((470, 288, 554, 372), fill=(244, 196, 48, 255), outline=LINE, width=12)
d.ellipse((496, 314, 528, 346), fill=(181, 26, 30, 255), outline=LINE, width=6)
# stem and leaf
shape(d, [(498, 206), (530, 206), (526, 292), (502, 292)], (98, 64, 30, 255), 10)
shape(d, turned([(0, 0), (60, -52), (150, -58), (210, 0), (150, 46), (60, 42)], -24, 528, 236), (86, 176, 52, 255), 12)
d.line(turned([(14, 0), (196, 0)], -24, 528, 236), fill=(40, 104, 28, 255), width=8)

# the sword, on the right: steel blade, gold guard and pommel
ox, oy, ang = 742, 690, 20
shape(d, turned([(0, -500), (-36, -440), (-36, 0), (36, 0), (36, -440)], ang, ox, oy), (214, 222, 230, 255))
d.polygon(turned([(0, -500), (0, 0), (36, 0), (36, -440)], ang, ox, oy), fill=(160, 172, 186, 255))
d.line(turned([(0, -470), (0, -6)], ang, ox, oy), fill=(108, 120, 134, 255), width=8)
d.line(turned([(0, -500), (-36, -440), (-36, 0), (36, 0), (36, -440), (0, -500)], ang, ox, oy), fill=LINE, width=14, joint='curve')
shape(d, turned([(-112, 0), (112, 0), (112, 44), (-112, 44)], ang, ox, oy), (244, 196, 48, 255))
shape(d, turned([(-24, 44), (24, 44), (24, 150), (-24, 150)], ang, ox, oy), (110, 70, 34, 255))
px, py = turned([(0, 176)], ang, ox, oy)[0]
d.ellipse((px - 38, py - 38, px + 38, py + 38), fill=(244, 196, 48, 255), outline=LINE, width=12)

# the shield, in front on the left: steel, a red field with a gold boss
sh = [(150, 520), (430, 520), (430, 690), (396, 790), (290, 880), (184, 790), (150, 690)]
shape(d, sh, (198, 206, 216, 255))
d.polygon([(290, 520), (430, 520), (430, 690), (396, 790), (290, 880)], fill=(150, 162, 176, 255))
inner = [(190, 560), (390, 560), (390, 684), (364, 764), (290, 826), (216, 764), (190, 684)]
d.polygon(inner, fill=(181, 26, 30, 255))
d.polygon([(290, 560), (390, 560), (390, 684), (364, 764), (290, 826)], fill=(143, 17, 22, 255))
d.line(inner + [inner[0]], fill=LINE, width=10, joint='curve')
d.ellipse((246, 630, 334, 718), fill=(244, 196, 48, 255), outline=LINE, width=10)
d.line(sh + [sh[0]], fill=LINE, width=14, joint='curve')

# keep everything inside the rounded tile, then down to size
clipped = Image.new('RGBA', (S, S), (0, 0, 0, 0))
clipped.paste(im, (0, 0), mask)
clipped.resize((F, F), Image.LANCZOS).save(out)
print('wrote', out)
