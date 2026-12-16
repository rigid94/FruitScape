#!/usr/bin/env python3
"""make_font.py [font.h] - the two sizes of letters the app draws its own screens with (draw.c), from Pillow's
built-in font (Aileron, SIL Open Font License). Printable ASCII; each glyph: its width and its coverage, 0..255."""
import os, sys
from PIL import Image, ImageDraw, ImageFont
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'font.h')
lines = ['// font.h - made by tools/make_font.py: do not edit. Letters from Pillow\'s built-in font (Aileron, SIL OFL 1.1).',
         '#pragma once', '#include <stdint.h>',
         'typedef struct { int height; uint8_t width[95]; uint16_t at[95]; const uint8_t *cover; } fs_font;']
for tag, size in (('SMALL', 13), ('BIG', 22)):
    font = ImageFont.load_default(size=size)
    ascent, descent = font.getmetrics(); height = ascent + descent + 1
    widths, offsets, data = [], [], []
    for c in range(32, 127):
        w = max(1, int(round(font.getlength(chr(c)))))
        im = Image.new('L', (w + 4, height), 0)
        ImageDraw.Draw(im).text((0, 0), chr(c), font=font, fill=255)
        im = im.crop((0, 0, w, height))
        widths.append(w); offsets.append(len(data)); data += list(im.tobytes())
    assert len(data) < 65536, len(data)
    lines.append('static const uint8_t FS_FONT_%s_COVER[%d] = {' % (tag, len(data)))
    for i in range(0, len(data), 40):
        lines.append(','.join(str(v) for v in data[i:i + 40]) + ',')
    lines.append('};')
    lines.append('static const fs_font FS_FONT_%s = {%d, {%s}, {%s}, FS_FONT_%s_COVER};' % (
        tag, height, ','.join(map(str, widths)), ','.join(map(str, offsets)), tag))
    print(tag, 'height', height, 'bytes', len(data))
open(out, 'w', newline='\n').write('\n'.join(lines) + '\n'); print('wrote', out)
