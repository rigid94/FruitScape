#!/usr/bin/env python3
"""fit_check.py - on Windows, without RuneLite: a stand-in window built like RuneLite's (a SunAwtFrame with a SunAwtCanvas
inside a SunAwtCanvas) checks that the host sends only the game, gives the window the phone's shape when the game is
resizable, leaves it alone in fixed mode, and puts it back. No input is sent."""
import ctypes, os, sys, threading, time
from ctypes import wintypes as wt
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'host'))
import fruitscape_host as fh
u, k = ctypes.WinDLL('user32'), ctypes.WinDLL('kernel32')
H = ctypes.c_void_p
PROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, H, wt.UINT, ctypes.c_size_t, ctypes.c_ssize_t)
u.DefWindowProcW.argtypes, u.DefWindowProcW.restype = [H, wt.UINT, ctypes.c_size_t, ctypes.c_ssize_t], ctypes.c_ssize_t
u.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD] + [ctypes.c_int] * 4 + [H] * 4
u.CreateWindowExW.restype = H
u.MoveWindow.argtypes = [H] + [ctypes.c_int] * 4 + [wt.BOOL]
u.GetClientRect.argtypes = [H, ctypes.POINTER(wt.RECT)]
u.PostMessageW.argtypes = [H, wt.UINT, ctypes.c_size_t, ctypes.c_ssize_t]
u.ShowWindow.argtypes = [H, ctypes.c_int]
k.GetModuleHandleW.argtypes, k.GetModuleHandleW.restype = [wt.LPCWSTR], H
class WC(ctypes.Structure):
    _fields_ = [('style', wt.UINT), ('proc', PROC), ('a', ctypes.c_int), ('b', ctypes.c_int), ('inst', H), ('icon', H), ('cur', H),
                ('brush', H), ('menu', wt.LPCWSTR), ('name', wt.LPCWSTR)]
win, fixed, TITLE, BAR = {}, [True], 'FruitScape Fit Test', 23
def layout():
    r = wt.RECT(); u.GetClientRect(win['f'], ctypes.byref(r))
    w, h = r.right, r.bottom - BAR
    u.MoveWindow(win['o'], 0, BAR, w, h, True)
    if fixed[0]: u.MoveWindow(win['i'], max((w - 765) // 2, 0), 0, 765, 503, True)
    else: u.MoveWindow(win['i'], 0, 0, w, h, True)
@PROC
def proc(h, m, a, b):
    if m in (5, 0x8001) and len(win) == 3 and h == win['f']: layout()
    if m == 0x10: u.PostQuitMessage(0); return 0
    return u.DefWindowProcW(h, m, a, b)
ready = threading.Event()
def ui():
    inst = k.GetModuleHandleW(None)
    classes = [WC(0, proc, 0, 0, inst, None, None, brush, None, n) for n, brush in (('SunAwtFrame', 6), ('SunAwtCanvas', 14))]
    for c in classes: assert u.RegisterClassW(ctypes.byref(c))
    f = u.CreateWindowExW(0x08000000, 'SunAwtFrame', TITLE, 0x00CF0000, 60, 60, 900, 700, None, None, inst, None)
    o = u.CreateWindowExW(0, 'SunAwtCanvas', '', 0x50000000, 0, 0, 10, 10, f, None, inst, None)
    i = u.CreateWindowExW(0, 'SunAwtCanvas', '', 0x50000000, 0, 0, 10, 10, o, None, inst, None)
    win.update(f=f, o=o, i=i); layout(); u.ShowWindow(f, 4); ready.set()
    m = wt.MSG()
    while u.GetMessageW(ctypes.byref(m), None, 0, 0) > 0: u.DispatchMessageW(ctypes.byref(m))
b = fh.WinBackend(TITLE, 'SunAwtFrame', True)
threading.Thread(target=ui, daemon=True).start(); assert ready.wait(5)
def look():
    time.sleep(0.4); b.capture(); b.fixed_at -= 5; b.looked_at = 0; f, st = b.capture(); assert st == 1, st
    return f.shape[1], f.shape[0]
def rect():
    r = wt.RECT(); b.u.GetWindowRect(win['f'], ctypes.byref(r)); return r.left, r.top, r.right, r.bottom
n = 0
def check(what, ok, got=''):
    global n; n += 1; print('ok  ' if ok else 'FAIL', what, got)
    if not ok: sys.exit(1)
start = rect()
check('fixed mode: only the game is sent', look() == (765, 503), b.area)
b.fit(0); check('fixed mode: the window is left alone', rect() == start and b.before is None)
u.SetWindowTextW.argtypes = [H, wt.LPCWSTR]
u.SetWindowTextW(win['f'], TITLE + ' - Name')
check('fixed mode, logged in, upright: stacked', look() == b.STACK and b.stacked)
g = lambda x, y: b._unstack(x, y)
check('stacked points', g(100, 400) == (100, 400, True) and g(0, 600) == (516, 0, True) and g(249, 503) == (516, 168, True) and
      g(518, 864) == (764, 502, True) and not g(100, 800)[2] and not g(100, 550)[2])
b.menu_until = time.monotonic() + 5
check('panel stays put while its menu is open', all(abs(g(x, y)[0] - 516 - (x - 249) * 249 / 270) <= 1 and g(x, y)[2] for x in (200, 249, 400, 518) for y in (503, 700)))
b.menu_until = 0; b.rot = 1
check('sideways: the whole game', look() == (765, 503) and g(700, 100) == (700, 100, True))
b.rot = 0
fixed[0] = False; u.PostMessageW(win['f'], 0x8001, 0, 0); size = look()
check('resizable: the game fills its room', size == b.room, size)
b.fit(0); w, h = look(); check('upright shape', w >= 765 and (h == 1275 or rect()[3] - rect()[1] >= 900) and h > w, (w, h))
moved = rect(); b.fit(0); time.sleep(0.2); check('only once', rect() == moved)
b.fit(1); check('sideways shape', look() == (839, 503), b.area)
b.unfit(); time.sleep(0.4); check('put back', rect() == start, rect())
u.ShowWindow(win['f'], 3); time.sleep(0.5); big = rect(); look()
b.fit(0); w, h = look(); check('from maximized', not b.u.IsZoomed(win['f']) and h > w >= 765, (w, h))
b.unfit(); time.sleep(0.5); check('maximized again', bool(b.u.IsZoomed(win['f'])) and rect() == big)
u.PostMessageW(win['f'], 0x10, 0, 0)
# Stretched Mode: the same picture at another size
import numpy as np
c = fh.WinBackend(TITLE, 'SunAwtFrame', True)
rng = np.random.default_rng(1); game = np.repeat(np.repeat(rng.integers(0, 255, (51, 77, 3), np.uint8), 10, 0), 10, 1)[:503, :765].copy()
e = np.array([ord(ch) - 48 for ch in c.EDGES], np.uint8).reshape(40, 12) * 4
for n2, (x0, x1) in enumerate(((519, 549), (732, 762))):
    game[208:460, x0:x1] = np.asarray(fh.Image.fromarray(e[:, n2 * 6:n2 * 6 + 6]).resize((30, 252), 0))[:, :, None]
big = np.asarray(fh.Image.fromarray(game).resize((1080, 1841), fh.Image.BILINEAR))
c.area = (0, 23, 1080, 1841); pic = c._arrange(big)
check('stretched: recognized and stacked', c.fixed and c.stacked and pic.shape == (865, 519, 3))
check('stretched: not distorted', np.abs(pic[:503, :519].astype(int) - game[:503, :519]).mean() < 12)
c.hwnd = win['f']; c.u.ClientToScreen = lambda *_: 1
pt = c._at(518, 864)[0]; mid = c._at(249, 503)[0]
check('stretched: clicks land', abs(pt.x - 1079) <= 1 and abs(pt.y - 1862) <= 2 and abs(mid.x - 729) <= 1 and abs(mid.y - 23 - 617) <= 2, (pt.x, pt.y, mid.x, mid.y))
c.rot = 1; check('stretched, sideways: the game in its own shape', c._arrange(big).shape == (503, 765, 3))
print('fit_check: %d checks passed' % n)
