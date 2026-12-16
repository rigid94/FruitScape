#!/usr/bin/env python3
"""frames.py <folder>: test-N.bin (what the phone was sent: 384 x 640 of BC7 in slot order) -> test-N.png, through
the SDK's own decoder."""
import os, pathlib, sys
sys.path.insert(0, os.path.join(os.environ.get('FRUITBASKET', '../FruitBasket'), 'sdk', 'layout'))
from phonekit.portrait import decode_frame
for f in sorted(pathlib.Path(sys.argv[1]).glob('test-*.bin')):
    decode_frame(f.read_bytes()).save(f.with_suffix('.png'))
    print('frames:', f.with_suffix('.png'))
