#!/usr/bin/env python3
"""FruitScape: the PC's RuneLite window on the phone. One page, the whole phone screen: twelve textures that app.c
repaints (phonekit.portrait's 384 x 640 layout) with the picture FruitScape Host sends, and with its own screens (the
list of PCs, the pairing code, the menu), which it draws itself. Page 0 is the live page (Makefile: PHONE_LIVE_PAGE=0)."""
import os, sys
# FruitBasket's layout tools: from the clone the Makefile names (FRUITBASKET), by default next to this folder
sys.path.insert(0, os.path.join(os.environ.get('FRUITBASKET') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'FruitBasket'), 'sdk', 'layout'))
from phonekit import App, look
from phonekit.portrait import portrait_hd
from phonekit.ui import LP, panel

# The home icon (our own drawing, tools/make_icon.py); glyph: until it loads.
ICON = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'icon.png')
app = App(name='FruitScape', slug='fruitscape', glyph='APP_ICON_AI_ASSISTANT_SMALL', icon=ICON, version='0.1.1', author='rigid94',
          description='Old School RuneScape on the phone: your RuneLite window, streamed from your PC',
          depiction='FruitScape shows the RuneLite window of your own PC on the phone and sends the pointer, clicks and a few keys back.\n'
                    'RuneLite itself stays on the PC: run FruitScape Host there (it comes with the app, see its GitHub page) and pair '
                    'the console once with the code it shows.\nFor your home network. Not made by or connected to Jagex or RuneLite.',
          header=False, **look.app_args())
W, H = 864, 1536


@app.screen
def screen():
    import pathlib
    from PIL import Image
    blank = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'build') / 'blank.png'
    blank.parent.mkdir(exist_ok=True, parents=True)
    if not blank.exists():
        Image.new('RGB', (256, 256), '#17130f').save(blank)
    return panel('PANEL_FruitScape', [portrait_hd(app, blank)], LP(W, H, ha='HALIGN_CENTER'))


app.main()
