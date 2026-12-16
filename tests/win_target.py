#!/usr/bin/env python3
"""win_target.py <log file> [seconds] - a window for trying FruitScape Host on Windows without RuneLite: 765 x 503,
four colored quarters, titled "FruitScape Test". It comes to the front, writes the clicks, wheel turns and keys it
gets to the log (a line each), and closes by itself."""
import json, sys, time, tkinter as tk
log, life = sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 20
open(log, 'w').close()
def note(**e):
    with open(log, 'a') as f: f.write(json.dumps(e) + '\n')
root = tk.Tk(); root.title('FruitScape Test'); root.geometry('765x503+120+120'); root.resizable(False, False)
c = tk.Canvas(root, width=765, height=503, highlightthickness=0, bd=0); c.pack()
for box, color in (((0, 0, 382, 251), '#c81e1e'), ((382, 0, 765, 251), '#1ec81e'), ((0, 251, 382, 503), '#1e1ec8'), ((382, 251, 765, 503), '#c8c81e')):
    c.create_rectangle(*box, fill=color, outline=color)
rel = lambda e: dict(x=round(e.x / max(c.winfo_width(), 1), 3), y=round(e.y / max(c.winfo_height(), 1), 3))
c.bind('<ButtonPress-1>', lambda e: note(e='down', which=0, **rel(e)))
c.bind('<ButtonRelease-1>', lambda e: note(e='up', which=0, **rel(e)))
c.bind('<ButtonPress-3>', lambda e: note(e='down', which=1, **rel(e)))
c.bind('<ButtonRelease-3>', lambda e: note(e='up', which=1, **rel(e)))
c.bind('<MouseWheel>', lambda e: note(e='wheel', delta=e.delta))
root.bind('<KeyPress>', lambda e: note(e='key', key=e.keysym, char=e.char))
root.bind('<KeyRelease>', lambda e: note(e='keyup', key=e.keysym))
root.attributes('-topmost', True); root.lift(); root.focus_force()
root.after(int(life * 1000), root.destroy)
note(e='ready')
root.mainloop()
