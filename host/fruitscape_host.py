#!/usr/bin/env python3
"""FruitScape Host - shows your RuneLite window on the GTA VI phone (the FruitScape app) and passes the phone's
pointer, clicks and keys back to it.

    python fruitscape_host.py            wait for the phone; RuneLite can be started before or after
    python fruitscape_host.py --pair     also take a new pairing code (for another console, or after "Forget this PC")

What it does and does not do:
  - It copies the picture of ONE window (RuneLite's) and nothing else on the PC.
  - It only passes input on while that window is in front, and only inside it: the mouse, a few keys (arrows, Enter,
    Escape, Space, Backspace) and typed text. One press on the controller is one press here: nothing is repeated or
    automated for you.
  - A console has to be paired once with the six-digit code this program shows. The link is for your home network:
    it is not encrypted, so don't type passwords through it.
Needs Python 3.9+, numpy and Pillow (opencv-python makes it faster, if installed).
"""
import argparse
import hashlib
import hmac
import io
import ipaddress
import json
import os
import secrets
import socket
import struct
import sys
import threading
import time

import numpy as np
from PIL import Image

try:
    import cv2
except Exception:   # optional
    cv2 = None

VERSION = '0.1'
PORT = 47823
ASK, ANS = b'FSCAPE1?', b'FSCAPE1!'
PROTO = 1
PAIR_LABEL = b'FruitScape pair v1'
MODE_PAIR, MODE_AUTH = 1, 2
NO_CODE, NO_UNKNOWN, NO_CLOSED, NO_VERSION = 1, 2, 3, 5
HELLO, CHAL, PROOF, OK, NO = 1, 2, 3, 4, 5
VIEW, MOVE, BUTTON, WHEEL, KEY, TEXT, ACK, PING, PAUSE = 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18
INFO, FRAME, PONG = 0x20, 0x21, 0x22
WIN_NONE, WIN_OK, WIN_MIN = 0, 1, 2
KEYS = {1: 'left', 2: 'right', 3: 'up', 4: 'down', 5: 'enter', 6: 'escape', 7: 'space', 8: 'backspace'}
SW, SH = 384, 640
TILES = [(0, 0, 256), (256, 0, 128), (256, 128, 128), (0, 256, 128), (128, 256, 128), (256, 256, 128),
         (0, 384, 128), (128, 384, 128), (256, 384, 128), (0, 512, 128), (128, 512, 128), (256, 512, 128)]
MAX_FROM_APP = 4096
IN_FLIGHT = 2          # frames sent and not yet shown by the phone: more would only add delay


def say(*a):
    print(time.strftime('%H:%M:%S'), *a, flush=True)


# ---------------------------------------------------------------------------------------------------------------
# pictures
def resize(img, w, h):
    """img: rows x columns x 3 (B, G, R). Averaging when it shrinks (small text stays readable), cubic when it grows."""
    if img.shape[1] == w and img.shape[0] == h:
        return img
    shrink = w <= img.shape[1] and h <= img.shape[0]
    if cv2 is not None:
        return cv2.resize(np.ascontiguousarray(img), (w, h), interpolation=cv2.INTER_AREA if shrink else cv2.INTER_CUBIC)
    im = Image.fromarray(np.ascontiguousarray(img))
    return np.asarray(im.resize((w, h), Image.BOX if shrink else Image.BICUBIC))


def jpeg(tile, quality):
    """One tile (B, G, R) as a JPEG with full-resolution color: colored text on a dark background smears otherwise."""
    if cv2 is not None:
        params = [cv2.IMWRITE_JPEG_QUALITY, quality]
        if hasattr(cv2, 'IMWRITE_JPEG_SAMPLING_FACTOR_444'):
            params += [cv2.IMWRITE_JPEG_SAMPLING_FACTOR, cv2.IMWRITE_JPEG_SAMPLING_FACTOR_444]
        ok, buf = cv2.imencode('.jpg', np.ascontiguousarray(tile), params)
        if ok:
            return buf.tobytes()
    out = io.BytesIO()
    Image.fromarray(np.ascontiguousarray(tile[:, :, ::-1])).save(out, 'JPEG', quality=quality, subsampling=0)
    return out.getvalue()


class View:
    """Which part of the window goes where on the phone. Sideways: the picture is laid out 640 wide and 384 high and
    then turned a quarter clockwise onto the phone's upright screen."""

    def __init__(self, payload):
        (self.seq, self.sx, self.sy, self.sw, self.sh, self.dx, self.dy, self.dw, self.dh,
         rot, fps, quality) = struct.unpack('<H4i4H3B', payload[:29])
        self.rot = rot & 1
        self.fps = min(max(fps, 2), 30)
        self.quality = min(max(quality, 30), 95)
        vw, vh = (SH, SW) if self.rot else (SW, SH)
        ok = (0 < self.sw <= 16384 and 0 < self.sh <= 16384 and abs(self.sx) <= 32768 and abs(self.sy) <= 32768 and
              self.dw > 0 and self.dh > 0 and self.dx + self.dw <= vw and self.dy + self.dh <= vh)
        if not ok:
            raise ValueError('bad view')


def compose(frame, v):
    """The phone's 640 x 384 x 3 picture for this window picture and view."""
    vw, vh = (SH, SW) if v.rot else (SW, SH)
    canvas = np.zeros((vh, vw, 3), np.uint8)
    if frame is not None:
        h, w = frame.shape[:2]
        x0, y0, x1, y1 = max(v.sx, 0), max(v.sy, 0), min(v.sx + v.sw, w), min(v.sy + v.sh, h)
        if x1 > x0 and y1 > y0:
            fx, fy = v.dw / v.sw, v.dh / v.sh
            ox0, oy0 = v.dx + round((x0 - v.sx) * fx), v.dy + round((y0 - v.sy) * fy)
            ox1, oy1 = v.dx + round((x1 - v.sx) * fx), v.dy + round((y1 - v.sy) * fy)
            if ox1 > ox0 and oy1 > oy0:
                canvas[oy0:oy1, ox0:ox1] = resize(frame[y0:y1, x0:x1], ox1 - ox0, oy1 - oy0)
    if v.rot:
        canvas = np.ascontiguousarray(np.rot90(canvas, -1))
    return canvas


# ---------------------------------------------------------------------------------------------------------------
# the window: Windows
class WinBackend:
    """RuneLite's window through the Win32 API (ctypes): its picture with PrintWindow, input with SendInput."""
    name = 'windows'

    def __init__(self, title, exact_class, view_only, whole=False, keep=False, stack=True):
        import ctypes
        from ctypes import wintypes as wt
        self.ct, self.wt = ctypes, wt
        self.title, self.exact_class, self.view_only = title.lower(), exact_class, view_only
        self.crop = bool(exact_class) and not whole    # RuneLite: only the game's own picture
        self.stack = self.crop and stack               # fixed mode, phone upright: its blocks one above the other
        self.rot, self.stacked, self.menu_until = 0, False, 0
        self.stone = None
        self.fixed, self.known, self.fixed_at, self.looked_at, self.full = False, False, 0, 0, None
        self.reshape = self.crop and not keep          # and its window in the phone's shape
        u = self.u = ctypes.WinDLL('user32', use_last_error=True)
        g = self.g = ctypes.WinDLL('gdi32', use_last_error=True)
        k = self.k = ctypes.WinDLL('kernel32', use_last_error=True)
        k.GetCurrentThreadId.argtypes, k.GetCurrentThreadId.restype = [], wt.DWORD
        try:
            u.SetProcessDpiAwarenessContext.argtypes = [ctypes.c_void_p]
            u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))   # per monitor: window sizes in real pixels
        except Exception:
            pass
        H, P = ctypes.c_void_p, ctypes.POINTER
        self.ENUM = ctypes.WINFUNCTYPE(wt.BOOL, H, wt.LPARAM)
        sig = {
            u: {'EnumWindows': ([self.ENUM, wt.LPARAM], wt.BOOL), 'IsWindowVisible': ([H], wt.BOOL), 'IsWindow': ([H], wt.BOOL),
                'GetWindowTextW': ([H, wt.LPWSTR, ctypes.c_int], ctypes.c_int), 'GetClassNameW': ([H, wt.LPWSTR, ctypes.c_int], ctypes.c_int),
                'GetClientRect': ([H, P(wt.RECT)], wt.BOOL), 'ClientToScreen': ([H, P(wt.POINT)], wt.BOOL),
                'IsIconic': ([H], wt.BOOL), 'GetDC': ([H], H), 'ReleaseDC': ([H, H], ctypes.c_int),
                'PrintWindow': ([H, H, wt.UINT], wt.BOOL), 'GetForegroundWindow': ([], H), 'SetForegroundWindow': ([H], wt.BOOL),
                'WindowFromPoint': ([wt.POINT], H), 'GetAncestor': ([H, wt.UINT], H), 'GetSystemMetrics': ([ctypes.c_int], ctypes.c_int),
                'MapVirtualKeyW': ([wt.UINT, wt.UINT], wt.UINT), 'ShowWindow': ([H, ctypes.c_int], wt.BOOL),
                'BringWindowToTop': ([H], wt.BOOL), 'GetWindowThreadProcessId': ([H, ctypes.c_void_p], wt.DWORD),
                'AttachThreadInput': ([wt.DWORD, wt.DWORD, wt.BOOL], wt.BOOL),
                'EnumChildWindows': ([H, self.ENUM, wt.LPARAM], wt.BOOL), 'GetWindowRect': ([H, P(wt.RECT)], wt.BOOL),
                'GetParent': ([H], H), 'IsZoomed': ([H], wt.BOOL), 'MonitorFromWindow': ([H, wt.DWORD], H),
                'GetMonitorInfoW': ([H, ctypes.c_void_p], wt.BOOL),
                'GetWindowPlacement': ([H, ctypes.c_void_p], wt.BOOL), 'SetWindowPlacement': ([H, ctypes.c_void_p], wt.BOOL),
                'SetWindowPos': ([H, H, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT], wt.BOOL)},
            g: {'CreateCompatibleDC': ([H], H), 'SelectObject': ([H, H], H), 'DeleteObject': ([H], wt.BOOL), 'DeleteDC': ([H], wt.BOOL),
                'BitBlt': ([H, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, H, ctypes.c_int, ctypes.c_int, wt.DWORD], wt.BOOL),
                'GdiFlush': ([], wt.BOOL)},
        }
        for lib, fns in sig.items():
            for fn, (args, res) in fns.items():
                getattr(lib, fn).argtypes, getattr(lib, fn).restype = args, res

        class BITMAPINFOHEADER(ctypes.Structure):
            _fields_ = [('biSize', wt.DWORD), ('biWidth', wt.LONG), ('biHeight', wt.LONG), ('biPlanes', wt.WORD), ('biBitCount', wt.WORD),
                        ('biCompression', wt.DWORD), ('biSizeImage', wt.DWORD), ('biXPelsPerMeter', wt.LONG), ('biYPelsPerMeter', wt.LONG),
                        ('biClrUsed', wt.DWORD), ('biClrImportant', wt.DWORD)]
        self.BITMAPINFOHEADER = BITMAPINFOHEADER
        g.CreateDIBSection.argtypes = [H, P(BITMAPINFOHEADER), wt.UINT, P(ctypes.c_void_p), H, wt.DWORD]
        g.CreateDIBSection.restype = H

        UP = ctypes.c_size_t

        class MOUSEINPUT(ctypes.Structure):
            _fields_ = [('dx', wt.LONG), ('dy', wt.LONG), ('mouseData', wt.DWORD), ('dwFlags', wt.DWORD), ('time', wt.DWORD), ('dwExtraInfo', UP)]

        class KEYBDINPUT(ctypes.Structure):
            _fields_ = [('wVk', wt.WORD), ('wScan', wt.WORD), ('dwFlags', wt.DWORD), ('time', wt.DWORD), ('dwExtraInfo', UP)]

        class _U(ctypes.Union):
            _fields_ = [('mi', MOUSEINPUT), ('ki', KEYBDINPUT)]

        class INPUT(ctypes.Structure):
            _fields_ = [('type', wt.DWORD), ('u', _U)]
        self.INPUT, self.MOUSEINPUT, self.KEYBDINPUT = INPUT, MOUSEINPUT, KEYBDINPUT
        u.SendInput.argtypes, u.SendInput.restype = [wt.UINT, P(INPUT), ctypes.c_int], wt.UINT

        self.hwnd = None
        self.size, self.memdc, self.bitmap, self.old, self.pixels = None, None, None, None, None
        self.black, self.from_screen = 0, False
        self.area = None             # the part of the window that is sent: x, y, w, h
        self.room = None             # the space RuneLite gives the game: w, h
        self.fitted, self.before = None, None
        self.held_buttons, self.held_keys = set(), set()
        self.lock = threading.Lock()

    # ---- which window
    def _text(self, fn, hwnd):
        buf = self.ct.create_unicode_buffer(256)
        fn(hwnd, buf, 256)
        return buf.value

    def _matches(self, hwnd):
        if not self.u.IsWindowVisible(hwnd):
            return False
        title = self._text(self.u.GetWindowTextW, hwnd).lower()
        if self.exact_class:   # RuneLite: a Java window called "RuneLite" or "RuneLite - <name>", not a browser tab about it
            return self._text(self.u.GetClassNameW, hwnd) == self.exact_class and (title == self.title or title.startswith(self.title + ' - '))
        return title.startswith(self.title)

    def find(self):
        if self.hwnd and self.u.IsWindow(self.hwnd) and self._matches(self.hwnd):
            return self.hwnd
        found = []

        def each(hwnd, _):
            if self._matches(hwnd):
                found.append(hwnd)
                return False
            return True
        self.u.EnumWindows(self.ENUM(each), 0)
        self.hwnd = found[0] if found else None
        return self.hwnd

    def title_text(self):
        return self._text(self.u.GetWindowTextW, self.hwnd) if self.hwnd else ''

    # ---- the game inside the window
    def _canvas(self, hwnd, w, h):
        """RuneLite draws the game on a canvas inside a canvas: the outer one is the room the window leaves for it, the
        inner one the game itself (765 x 503 in fixed mode, however big the window is). -> the inner one, in the window."""
        self.room = None
        if not self.crop:
            return 0, 0, w, h
        o = self.wt.POINT(0, 0)
        self.u.ClientToScreen(hwnd, self.ct.byref(o))
        seen = {}

        def each(k, _):
            if self.u.IsWindowVisible(k) and self._text(self.u.GetClassNameW, k) == 'SunAwtCanvas':
                q = self.wt.RECT()
                self.u.GetWindowRect(k, self.ct.byref(q))
                seen[k] = (q.left - o.x, q.top - o.y, q.right - q.left, q.bottom - q.top)
            return True
        self.u.EnumChildWindows(hwnd, self.ENUM(each), 0)
        for k, (x, y, cw, ch) in seen.items():
            outer = seen.get(self.u.GetParent(k))
            if outer:
                x0, y0, x1, y1 = max(x, 0), max(y, 0), min(x + cw, w), min(y + ch, h)
                if x1 - x0 >= 200 and y1 - y0 >= 200:
                    self.room = outer[2:]
                    return x0, y0, x1 - x0, y1 - y0
        return 0, 0, w, h

    # Fixed mode is 765 x 503: the scene with the chat box under it, the map and the side panel at their right. Upright,
    # the phone shows the scene and chat box across its width, and below them the map and (8% larger) the panel, on stone.
    # Every point of a block stands for one point of the game, so a click is still one click where it was aimed.
    # (x, y, w, h in the game, x, y, w, h in the picture)
    MAIN, MAP, PANEL = (0, 0, 519, 503, 0, 0, 519, 503), (516, 0, 249, 168, 0, 600, 249, 168), (516, 168, 249, 335, 249, 503, 270, 362)
    # A right-click menu on the panel reaches left over the scene. While one can be open the row shows that part too, in
    # the map's place; the panel itself doesn't move.
    PANEL_WIDE = (286, 168, 479, 335, 0, 503, 519, 362)
    STACK = (519, 865)               # the phone's shape exactly

    @staticmethod
    def _stone(w, h):
        """Dark stone blocks for behind the map."""
        rng = np.random.default_rng(7)
        out = np.zeros((h, w, 3), float)
        y, row = 0, 0
        while y < h:
            bh, x = 24, -(row % 2) * 22 - int(rng.integers(0, 8))
            while x < w:
                bw = int(rng.integers(36, 56))
                x0, x1, y1 = max(x, 0), min(x + bw, w), min(y + bh, h)
                if x1 > x0:
                    b = np.full((y1 - y, x1 - x0), 46 + rng.uniform(-6, 6))
                    b[:2] += 12
                    b[:, :2] += 7
                    b[-2:] -= 16
                    b[:, -2:] -= 13
                    out[y:y1, x0:x1] = b[:, :, None]
                x += bw
            y, row = y + bh, row + 1
        rough = np.asarray(Image.fromarray(rng.integers(0, 255, (h // 3 + 1, w // 3 + 1), np.uint8)).resize((w, h), Image.BICUBIC), float)
        out += ((rough - 127) / 127 * 6)[:, :, None]
        return np.clip(out * (0.70, 0.92, 1.0), 0, 255).astype(np.uint8)     # (blue, green, red: a little warm, as the game's)

    def _blocks(self):
        return (self.MAIN, self.PANEL_WIDE) if time.monotonic() < self.menu_until else (self.MAIN, self.MAP, self.PANEL)

    def _unstack(self, x, y):
        """A point of the picture -> (the game's point, whether a block is there)."""
        if not self.stacked:
            return x, y, True
        best = None
        for sx, sy, sw, sh, dx, dy, dw, dh in self._blocks():
            cx, cy = min(max(x, dx), dx + dw - 1), min(max(y, dy), dy + dh - 1)
            d = abs(cx - x) + abs(cy - y)
            if best is None or d < best[0]:
                best = (d, sx + int((cx - dx + 0.5) * sw / dw), sy + int((cy - dy + 0.5) * sh / dh))
        return best[1], best[2], best[0] == 0

    # The brightness of the side panel's two stone edges, 40 rows of 12: they look the same whatever is open in the panel.
    EDGES = ('A<DA=7=@C>97?=IH?8@BKB:7DAJF?8@BHB:=D?JF=7?AHA7>><IF<6?CHA6;<9JF<7?CHA78<8FD<7?BF@78?<IF=6?CH@7>'
           ';:IF<6?CHA6<78JF<6?CHA7976GD<7@BD?77;:IF=6@CHA7:<:IG<6?CHA6>9:JF<6@CHA7>89HE<7@BF@7<57IF=6@CH@79'
           '68IF<6?CHA68<:JG<6?CHA7>99HE<7?BF@7<68IF=7?DHA8967IF<6?CHA77::IF<6@CHA6;89IF<7@CHA7:68GD<6?BF@78'
           '67IF<6@CHA77::JF<6@CHA6<9:IF<7@CGA7<68DD<7@@F@7956IF<6@CHA7767IF<6ACHA6888IF<6ACHA7;57HD<7@BF@79'
           '36IF=6@CHA7735IF<6@CHA6657IF<7@CHA7856FD<7@BF@7847IF=6@CHA7:46IG<6@CHA7925IF<6@CHA6724IF<6>CHA76')

    def _is_fixed(self, game):
        """Is this the fixed-mode game, at its own size or stretched (RuneLite's Stretched Mode)? Not the login screen."""
        h, w = game.shape[:2]
        now = time.monotonic()
        if self.full != (w, h):
            self.full, self.fixed, self.fixed_at, self.looked_at = (w, h), False, now, 0
        if now - self.looked_at < 0.5:
            return self.fixed
        self.looked_at = now
        fx, fy, parts = w / 765, h / 503, []
        for x0, x1 in ((519, 549), (732, 762)):
            a = game[int(208 * fy):int(460 * fy), int(x0 * fx):int(x1 * fx), 1]
            parts.append(np.asarray(Image.fromarray(np.ascontiguousarray(a)).resize((6, 40), Image.BOX), float))
        a = np.concatenate(parts, 1)
        b = np.array([ord(c) for c in self.EDGES], float).reshape(40, 12)
        a, b = a - a.mean(), b - b.mean()
        like = float((a * b).sum() / np.sqrt((a * a).sum() * (b * b).sum() + 1e-9))
        if like > 0.85:
            self.fixed, self.known, self.fixed_at = True, True, now
        elif like < 0.5 and now - self.fixed_at > 2:      # (a menu can cover the edges for a moment)
            # another look of the interface (a resource pack): go by the size, and the name in the title once logged in
            self.fixed = not self.known and (w, h) == (765, 503) and ' - ' in self.title_text()
        return self.fixed

    def _arrange(self, game):
        fixed = self.crop and self._is_fixed(game)
        self.stacked = bool(fixed and self.stack and not self.rot)
        if not fixed:
            return game
        h, w = game.shape[:2]
        if (w, h) != (765, 503):     # stretched: back to the game's own shape
            game = np.asarray(Image.fromarray(np.ascontiguousarray(game)).resize((765, 503), Image.BOX if w >= 765 and h >= 503 else Image.BILINEAR))
        if not self.stacked:
            return game
        if self.stone is None:
            self.stone = self._stone(249, 362)
        out = np.empty((self.STACK[1], self.STACK[0], 3), np.uint8)
        out[503:, :249] = self.stone
        for sx, sy, sw, sh, dx, dy, dw, dh in self._blocks():
            part = game[sy:sy + sh, sx:sx + sw]
            if (sw, sh) != (dw, dh):
                part = np.asarray(Image.fromarray(np.ascontiguousarray(part)).resize((dw, dh), Image.BICUBIC))
            out[dy:dy + dh, dx:dx + dw] = part
        return out

    def fit(self, rot):
        """Give the window the phone's shape, once each time the phone connects or turns its picture. Only when the game
        fills its room (the resizable layouts): a fixed-mode game would stay as it is. unfit() puts the window back."""
        if not self.reshape or self.fitted == rot or not self.room or not self.area:
            return
        if self.fixed or ' - ' not in self.title_text() or time.monotonic() - self.fixed_at < 2:
            return          # fixed mode (stretched, it fills its room too), or not logged in yet
        if abs(self.room[0] - self.area[2]) > 4 or abs(self.room[1] - self.area[3]) > 4:
            return
        ct, wt, u, hwnd = self.ct, self.wt, self.u, self.hwnd
        self.fitted = rot
        mi = (wt.DWORD * 10)(40)
        if not u.GetMonitorInfoW(u.MonitorFromWindow(hwnd, 2), mi):
            return
        left, top, right, bottom = [ct.c_long(v).value for v in mi[5:9]]
        if self.before is None:
            place = (wt.DWORD * 11)(44)
            if not u.GetWindowPlacement(hwnd, place):
                return
            self.before = (hwnd, place)
        if u.IsZoomed(hwnd):
            u.ShowWindow(hwnd, 9)
            time.sleep(0.3)
        # what is around the game: the frame, the title bar, RuneLite's side panel
        wr, cr = wt.RECT(), wt.RECT()
        u.GetWindowRect(hwnd, ct.byref(wr))
        u.GetClientRect(hwnd, ct.byref(cr))
        self._canvas(hwnd, cr.right, cr.bottom)
        if not self.room:
            return
        ex, ey = wr.right - wr.left - self.room[0], wr.bottom - wr.top - self.room[1]
        gw, gh = (839, 503) if rot else (765, 1275)    # the game's smallest size in the phone's shape: the biggest text
        ww, wh = min(gw + ex, right - left), min(gh + ey, bottom - top)
        x, y = min(max(wr.left, left), right - ww), min(max(wr.top, top), bottom - wh)
        u.SetWindowPos(hwnd, None, x, y, ww, wh, 0x0004 | 0x0010)   # (not raised, not activated)

    def unfit(self):
        before, self.before, self.fitted = self.before, None, None
        if before and self.u.IsWindow(before[0]):
            self.u.SetWindowPlacement(before[0], before[1])

    # ---- its picture
    def _surface(self, w, h):
        if self.size == (w, h):
            return
        self._free()
        ct = self.ct
        screen = self.u.GetDC(None)
        self.memdc = self.g.CreateCompatibleDC(screen)
        self.u.ReleaseDC(None, screen)
        bi = self.BITMAPINFOHEADER(ct.sizeof(self.BITMAPINFOHEADER), w, -h, 1, 32, 0, 0, 0, 0, 0, 0)   # top row first
        bits = ct.c_void_p()
        self.bitmap = self.g.CreateDIBSection(self.memdc, ct.byref(bi), 0, ct.byref(bits), None, 0)
        if not self.bitmap or not bits.value:
            raise OSError('no memory for a %d x %d picture' % (w, h))
        self.old = self.g.SelectObject(self.memdc, self.bitmap)
        self.pixels = np.frombuffer((ct.c_ubyte * (w * h * 4)).from_address(bits.value), np.uint8).reshape(h, w, 4)
        self.size = (w, h)

    def _free(self):
        if self.memdc:
            self.g.SelectObject(self.memdc, self.old)
            self.g.DeleteObject(self.bitmap)
            self.g.DeleteDC(self.memdc)
        self.size, self.memdc, self.bitmap, self.pixels = None, None, None, None

    def capture(self):
        """(picture or None, WIN_*). The picture is only good until the next call."""
        with self.lock:
            hwnd = self.find()
            if not hwnd:
                return None, WIN_NONE
            if self.u.IsIconic(hwnd):
                return None, WIN_MIN
            rc = self.wt.RECT()
            if not self.u.GetClientRect(hwnd, self.ct.byref(rc)) or rc.right < 16 or rc.bottom < 16:
                return None, WIN_MIN
            w, h = min(rc.right, 8192), min(rc.bottom, 8192)
            self._surface(w, h)
            ok = False
            if not self.from_screen:
                ok = bool(self.u.PrintWindow(hwnd, self.memdc, 3))   # the window's own picture, covered or not
                self.g.GdiFlush()
                if ok and not self.pixels[::16, ::16, :3].any():
                    self.black += 1
                    if self.black == 30:   # a second or two of nothing: this window doesn't draw that way
                        self.from_screen = True
                        say('The window gives no picture of its own: copying it from the screen instead (keep it uncovered).')
                else:
                    self.black = 0
            if self.from_screen or not ok:
                pt = self.wt.POINT(0, 0)
                self.u.ClientToScreen(hwnd, self.ct.byref(pt))
                screen = self.u.GetDC(None)
                self.g.BitBlt(self.memdc, 0, 0, w, h, screen, pt.x, pt.y, 0x00CC0020)
                self.u.ReleaseDC(None, screen)
                self.g.GdiFlush()
            x, y, cw, ch = self.area = self._canvas(hwnd, w, h)
            return self._arrange(self.pixels[y:y + ch, x:x + cw, :3]), WIN_OK

    # ---- input: only while the window is in front, and only inside it
    def _send(self, *inputs):
        arr = (self.INPUT * len(inputs))(*inputs)
        self.u.SendInput(len(inputs), arr, self.ct.sizeof(self.INPUT))

    def _mouse(self, flags, x=0, y=0, data=0):
        i = self.INPUT(type=0)
        i.u.mi = self.MOUSEINPUT(x, y, data & 0xffffffff, flags, 0, 0)
        return i

    def _key(self, vk, scan, flags):
        i = self.INPUT(type=1)
        i.u.ki = self.KEYBDINPUT(vk, scan, flags, 0, 0)
        return i

    def _in_front(self):
        return bool(self.hwnd) and not self.view_only and self.u.GetForegroundWindow() == self.hwnd

    def activate(self):
        """Bring the window to the front (the phone connected, or clicked while something else was in front)."""
        hwnd = self.find()
        if not hwnd or self.view_only:
            return False
        u = self.u
        if u.GetForegroundWindow() == hwnd:
            return True
        if u.IsIconic(hwnd):
            u.ShowWindow(hwnd, 9)   # restore
        front = u.GetForegroundWindow()
        me, other = self.k.GetCurrentThreadId(), u.GetWindowThreadProcessId(front, None) if front else 0
        joined = bool(other and other != me and u.AttachThreadInput(me, other, True))
        u.BringWindowToTop(hwnd)
        u.SetForegroundWindow(hwnd)
        if joined:
            u.AttachThreadInput(me, other, False)
        if u.GetForegroundWindow() != hwnd:
            # Windows only lets the program that was last typed in change the front window: a tap on Alt makes us that
            self._send(self._key(0x12, 0, 0), self._key(0x12, 0, 2))
            u.SetForegroundWindow(hwnd)
        time.sleep(0.05)
        return u.GetForegroundWindow() == hwnd

    def _at(self, x, y):
        """Picture pixels -> (screen point, SendInput's 0..65535 coordinates), kept inside the picture."""
        ax, ay, w, h = self.area or (0, 0, 1, 1)
        x, y, _ = self._unstack(x, y)
        if self.fixed:     # the game's 765 x 503 -> its canvas, which may be stretched
            x, y = int((x + 0.5) * w / 765), int((y + 0.5) * h / 503)
        pt = self.wt.POINT(ax + min(max(x, 0), w - 1), ay + min(max(y, 0), h - 1))
        self.u.ClientToScreen(self.hwnd, self.ct.byref(pt))
        m = self.u.GetSystemMetrics
        vx, vy, vw, vh = m(76), m(77), max(m(78), 2), max(m(79), 2)
        return pt, int((pt.x - vx) * 65535 / (vw - 1)), int((pt.y - vy) * 65535 / (vh - 1))

    def move(self, x, y):
        if self._in_front():
            _, nx, ny = self._at(x, y)
            self._send(self._mouse(0x0001 | 0x8000 | 0x4000, nx, ny))

    def button(self, which, down, x, y):
        if which not in (0, 1):
            return
        dn, up = ((0x0002, 0x0004), (0x0008, 0x0010))[which]
        if not down:
            if which in self.held_buttons:
                self.held_buttons.discard(which)
                self._send(self._mouse(up))
                if which == 0:
                    self.menu_until = 0      # (a choice was made, or the menu closed)
            return
        if self.view_only or not self.hwnd:
            return
        if not self._in_front() and not self.activate():
            return
        gx, gy, there = self._unstack(x, y)
        if not there:
            return                                   # the stone around the map
        pt, nx, ny = self._at(x, y)
        if self.u.GetAncestor(self.u.WindowFromPoint(pt), 2) != self.hwnd:
            return                                   # something else is over that spot
        if which == 1:
            self.menu_until = time.monotonic() + 8 if self.stacked and gx >= 516 and gy >= 168 else 0
        self.held_buttons.add(which)
        self._send(self._mouse(0x0001 | 0x8000 | 0x4000, nx, ny), self._mouse(dn))

    def wheel(self, notches, x, y):
        if self._in_front() and notches:
            pt, nx, ny = self._at(x, y)
            if self.u.GetAncestor(self.u.WindowFromPoint(pt), 2) == self.hwnd:
                self._send(self._mouse(0x0001 | 0x8000 | 0x4000, nx, ny), self._mouse(0x0800, data=120 * max(min(notches, 3), -3)))

    VK = {'left': (0x25, 1), 'right': (0x27, 1), 'up': (0x26, 1), 'down': (0x28, 1), 'enter': (0x0D, 0), 'escape': (0x1B, 0),
          'space': (0x20, 0), 'backspace': (0x08, 0)}

    def key(self, name, down):
        vk, ext = self.VK[name]
        scan = self.u.MapVirtualKeyW(vk, 0)
        if not down:
            if name in self.held_keys:
                self.held_keys.discard(name)
                self._send(self._key(vk, scan, ext | 2))
            return
        if self._in_front():
            self.held_keys.add(name)
            self._send(self._key(vk, scan, ext))

    def text(self, text, enter):
        if not self._in_front():
            return
        units = text.encode('utf-16-le')
        for i in range(0, len(units), 2):
            c = units[i] | units[i + 1] << 8
            self._send(self._key(0, c, 4), self._key(0, c, 4 | 2))
            time.sleep(0.004)
        if enter:
            self._send(self._key(0x0D, self.u.MapVirtualKeyW(0x0D, 0), 0), self._key(0x0D, self.u.MapVirtualKeyW(0x0D, 0), 2))

    def release_all(self):
        """Nothing stays pressed when the phone goes away."""
        for which in list(self.held_buttons):
            self.button(which, 0, 0, 0)
        for name in list(self.held_keys):
            self.key(name, 0)


# ---------------------------------------------------------------------------------------------------------------
# the window: a stand-in for tests (any system; --fake)
class FakeBackend:
    """A 765 x 503 "game": four colored quarters, a white box that moves, a mark where it was last clicked. What the
    phone asks for is written to --events, a line each."""
    name = 'fake'
    W, H = 765, 503

    def __init__(self, events):
        self.n, self.marks, self.events, self.lock = 0, [], events, threading.Lock()
        base = np.zeros((self.H, self.W, 3), np.uint8)
        hw, hh = self.W // 2, self.H // 2
        base[:hh, :hw] = (30, 30, 200)      # top left: red (B, G, R)
        base[:hh, hw:] = (30, 200, 30)      # top right: green
        base[hh:, :hw] = (200, 30, 30)      # bottom left: blue
        base[hh:, hw:] = (30, 200, 200)     # bottom right: yellow
        self.base = base
        if events:
            open(events, 'w').close()

    def log(self, **e):
        if self.events:
            with self.lock, open(self.events, 'a') as f:
                f.write(json.dumps(e) + '\n')

    def find(self):
        return 1

    def activate(self):
        return True

    def fit(self, rot):
        pass

    def unfit(self):
        pass

    def title_text(self):
        return 'RuneLite - Test'

    def capture(self):
        img = self.base.copy()
        self.n += 1
        x = 20 + (self.n * 7) % (self.W - 80)
        img[20:60, x:x + 40] = 255
        for mx, my in self.marks[-8:]:
            img[max(my - 5, 0):my + 6, max(mx - 5, 0):mx + 6] = (255, 0, 255)
        return img, WIN_OK

    def move(self, x, y):
        self.log(e='move', x=x, y=y)

    def button(self, which, down, x, y):
        if down:
            self.marks.append((x, y))
        self.log(e='button', which=which, down=down, x=x, y=y)

    def wheel(self, notches, x, y):
        self.log(e='wheel', notches=notches, x=x, y=y)

    def key(self, name, down):
        self.log(e='key', key=name, down=down)

    def text(self, text, enter):
        self.log(e='text', text=text, enter=enter)

    def release_all(self):
        self.log(e='release')


# ---------------------------------------------------------------------------------------------------------------
# who may connect
class State:
    """The host's id and the consoles it is paired with: <folder>/host.json. Tokens are secrets, like SSH keys."""

    def __init__(self, folder):
        self.path = os.path.join(folder, 'host.json')
        self.lock = threading.Lock()
        os.makedirs(folder, exist_ok=True)
        try:
            with open(self.path) as f:
                self.data = json.load(f)
        except (OSError, ValueError):
            self.data = {}
        self.data.setdefault('id', secrets.token_hex(8))
        self.data.setdefault('devices', {})
        self.save()

    def save(self):
        tmp = self.path + '.tmp'
        with open(tmp, 'w') as f:
            json.dump(self.data, f, indent=1)
        os.replace(tmp, self.path)

    def token(self, devid):
        d = self.data['devices'].get(devid.hex())
        return bytes.fromhex(d['token']) if d else None

    def add(self, devid, token, name):
        with self.lock:
            self.data['devices'][devid.hex()] = {'token': token.hex(), 'name': name, 'paired': time.strftime('%Y-%m-%d %H:%M')}
            self.save()


class Pairing:
    def __init__(self, fixed=None):
        self.fixed, self.code, self.wrong, self.lock = fixed, None, 0, threading.Lock()

    def open(self):
        with self.lock:
            self.code = self.fixed or '%06d' % secrets.randbelow(10 ** 6)
            self.wrong = 0
        say('')
        say('   Pairing code:  %s %s' % (self.code[:3], self.code[3:]))
        say('   On the phone: open FruitScape, pick this PC and enter the code.')
        say('')

    def close(self):
        with self.lock:
            self.code = None

    def miss(self):
        with self.lock:
            self.wrong += 1
            again = self.wrong >= 5
        if again:
            say('Five wrong codes: making a new one.')
            self.open()


def mac(key, tag, ctx):
    return hmac.new(key, tag + ctx, hashlib.sha256).digest()


def recv_exact(conn, n):
    buf = bytearray()
    while len(buf) < n:
        part = conn.recv(n - len(buf))
        if not part:
            raise ConnectionError('closed')
        buf += part
    return bytes(buf)


def recv_msg(conn, limit=MAX_FROM_APP):
    n, t = struct.unpack('<IB', recv_exact(conn, 5))
    if n > limit:
        raise ConnectionError('message too long')
    return t, recv_exact(conn, n)


def pack_msg(t, payload=b''):
    return struct.pack('<IB', len(payload), t) + payload


def handshake(conn, state, pairing):
    """True once the console has proved it knows the pairing code or its token."""
    conn.settimeout(8)
    t, p = recv_msg(conn)
    if t != HELLO or len(p) < 34:
        return False
    if p[0] != PROTO:
        conn.sendall(pack_msg(NO, bytes([NO_VERSION])))
        return False
    mode, devid, nc = p[1], p[2:18], p[18:34]
    name = ''.join(c for c in p[34:66].decode('utf-8', 'replace') if c.isprintable())[:32] or 'console'
    ns = secrets.token_bytes(16)
    code = pairing.code
    conn.sendall(pack_msg(CHAL, ns + bytes([1 if code else 0])))
    t, proof = recv_msg(conn)
    if t != PROOF or len(proof) != 32:
        return False
    ctx = devid + nc + ns
    if mode == MODE_PAIR:
        if not code:
            conn.sendall(pack_msg(NO, bytes([NO_CLOSED])))
            return False
        key = hashlib.sha256(PAIR_LABEL + code.encode()).digest()
        if not hmac.compare_digest(proof, mac(key, b'C', ctx)):
            time.sleep(1)
            pairing.miss()
            conn.sendall(pack_msg(NO, bytes([NO_CODE])))
            return False
        token = secrets.token_bytes(32)
        state.add(devid, token, name)
        pairing.close()
        masked = bytes(a ^ b for a, b in zip(token, mac(key, b'T', ctx)))
        conn.sendall(pack_msg(OK, mac(key, b'S', ctx) + masked))
        say('Paired with "%s". It can connect without a code from now on.' % name)
        return True
    token = state.token(devid)
    if mode != MODE_AUTH or not token or not hmac.compare_digest(proof, mac(token, b'C', ctx)):
        conn.sendall(pack_msg(NO, bytes([NO_UNKNOWN])))
        return False
    conn.sendall(pack_msg(OK, mac(token, b'S', ctx)))
    return True


# ---------------------------------------------------------------------------------------------------------------
# one connected phone
class Session:
    def __init__(self, conn, backend, args):
        self.conn, self.backend, self.args = conn, backend, args
        self.view, self.paused, self.acked, self.sent_no = None, False, 0, 0
        self.alive, self.send_lock = True, threading.Lock()
        self.heard = time.monotonic()

    def send(self, t, payload=b''):
        with self.send_lock:
            self.conn.sendall(pack_msg(t, payload))

    def close(self):
        self.alive = False
        try:
            self.conn.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def reader(self):
        b = self.backend
        try:
            while self.alive:
                t, p = recv_msg(self.conn)
                self.heard = time.monotonic()
                if t == VIEW and len(p) >= 29:
                    self.view = View(p)
                elif t == MOVE and len(p) >= 8:
                    b.move(*struct.unpack('<ii', p[:8]))
                elif t == BUTTON and len(p) >= 10:
                    which, down, x, y = struct.unpack('<BBii', p[:10])
                    b.button(which, 1 if down else 0, x, y)
                elif t == WHEEL and len(p) >= 9:
                    b.wheel(*struct.unpack('<bii', p[:9]))
                elif t == KEY and len(p) >= 2 and p[0] in KEYS:
                    b.key(KEYS[p[0]], 1 if p[1] else 0)
                elif t == TEXT and len(p) >= 1:
                    text = ''.join(c for c in p[1:].decode('utf-8', 'replace') if c >= ' ' and c != '\x7f')[:256]
                    b.text(text, 1 if p[0] else 0)
                elif t == ACK and len(p) >= 4:
                    self.acked = struct.unpack('<I', p[:4])[0]
                elif t == PING:
                    self.send(PONG, p[:4])
                elif t == PAUSE and len(p) >= 1:
                    self.paused = bool(p[0])
        except (OSError, ConnectionError, ValueError, struct.error):
            pass
        self.alive = False

    def run(self):
        b, conn = self.backend, self.conn
        conn.settimeout(10)   # the phone pings every second: ten quiet seconds and it is gone
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        b.activate()
        threading.Thread(target=self.reader, daemon=True).start()
        told, last, last_seq = None, [None] * len(TILES), None
        try:
            while self.alive:
                start = time.monotonic()
                b.rot = self.view.rot if self.view else 0
                frame, win = b.capture()
                size = (frame.shape[1], frame.shape[0]) if frame is not None else (0, 0)
                if (win, size) != told:
                    told = (win, size)
                    self.send(INFO, struct.pack('<BHH', win, *size) + b.title_text().encode('utf-8', 'replace')[:64])
                v = self.view
                if frame is not None and v is not None and not self.paused:
                    b.fit(v.rot)
                if frame is None or v is None or self.paused:
                    if self.paused:
                        last = [None] * len(TILES)
                    time.sleep(0.25 if frame is None else 0.02)
                    continue
                if self.sent_no - self.acked >= IN_FLIGHT:
                    time.sleep(0.004)
                    continue
                canvas = compose(frame, v)
                parts = []
                for i, (x, y, side) in enumerate(TILES):
                    tile = canvas[y:y + side, x:x + side]
                    if last[i] is None or not np.array_equal(tile, last[i]):
                        last[i] = tile.copy()
                        data = jpeg(tile, v.quality)
                        parts.append(struct.pack('<BI', i, len(data)) + data)
                if parts or v.seq != last_seq:   # (a new view with the same pixels still tells the phone where it is)
                    last_seq = v.seq
                    self.sent_no += 1
                    self.send(FRAME, struct.pack('<IHB', self.sent_no, v.seq, len(parts)) + b''.join(parts))
                wait = 1 / min(v.fps, self.args.max_fps) - (time.monotonic() - start)
                if wait > 0:
                    time.sleep(wait)
        except (OSError, ConnectionError):
            pass
        finally:
            self.alive = False
            b.release_all()
            b.unfit()
            try:
                conn.close()
            except OSError:
                pass


# ---------------------------------------------------------------------------------------------------------------
def local_addresses():
    out = []
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(('10.255.255.255', 1))   # (no packet is sent: this only asks which address would be used)
        out.append(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return out or ['this PC']


def home_network(addr):
    try:
        ip = ipaddress.ip_address(addr)
    except ValueError:
        return False
    return ip.is_private or ip.is_loopback or ip.is_link_local


def discovery(bind, port, host_id, name):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((bind, port))
    answer = ANS + struct.pack('<H', port) + host_id + name.encode('utf-8')[:32]
    while True:
        try:
            data, addr = s.recvfrom(64)
            if data.startswith(ASK) and home_network(addr[0]):
                s.sendto(answer, addr)
        except OSError:
            time.sleep(0.5)


def main():
    ap = argparse.ArgumentParser(description='FruitScape Host: your RuneLite window on the GTA VI phone.')
    ap.add_argument('--window', help='a window whose title starts with this, instead of RuneLite')
    ap.add_argument('--port', type=int, default=PORT)
    ap.add_argument('--bind', default='', help='listen on this address only (default: every network of this PC)')
    ap.add_argument('--pair', action='store_true', help='take a new pairing code even if a console is already paired')
    ap.add_argument('--view-only', action='store_true', help='show the picture, pass no input on')
    ap.add_argument('--whole-window', action='store_true', help="show RuneLite's whole window, not only the game")
    ap.add_argument('--no-stack', action='store_true', help='upright, show the fixed-mode game as one wide picture')
    ap.add_argument('--keep-size', action='store_true', help="never change the size of RuneLite's window")
    ap.add_argument('--max-fps', type=int, default=30)
    ap.add_argument('--name', default=socket.gethostname(), help='the name the phone shows for this PC')
    ap.add_argument('--state', default=os.path.join(os.path.expanduser('~'), '.fruitscape'), help='where pairings are kept')
    ap.add_argument('--fake', action='store_true', help='a stand-in window, for tests')
    ap.add_argument('--events', help='with --fake: write what the phone asks for to this file')
    ap.add_argument('--code', help='tests: the pairing code')
    args = ap.parse_args()

    if args.fake:
        backend = FakeBackend(args.events)
    elif sys.platform == 'win32':
        backend = WinBackend(args.window or 'RuneLite', None if args.window else 'SunAwtFrame', args.view_only,
                             args.whole_window, args.keep_size, not args.no_stack)
    else:
        sys.exit('FruitScape Host runs on Windows (RuneLite on this system is not supported yet).')
    state, pairing = State(args.state), Pairing(args.code)

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((args.bind, args.port))
    srv.listen(4)
    srv.settimeout(1)   # (so Ctrl+C is noticed on Windows)
    threading.Thread(target=discovery, args=(args.bind, args.port, bytes.fromhex(state.data['id']), args.name), daemon=True).start()

    say('FruitScape Host %s%s' % (VERSION, ' (picture only: input is off)' if args.view_only else ''))
    say('This PC: %s, port %d. If Windows asks, allow it on private networks.' % (', '.join(local_addresses()), args.port))
    say('%s: %s' % (args.window or 'RuneLite', 'found' if backend.find() else 'not open yet (start it any time)'))
    if args.pair or not state.data['devices']:
        pairing.open()
    else:
        say('Paired consoles: %s. (--pair to add another)' % ', '.join(d['name'] for d in state.data['devices'].values()))

    current = None
    while True:
        try:
            conn, addr = srv.accept()
        except socket.timeout:
            continue
        except KeyboardInterrupt:
            break
        conn.settimeout(None)
        if not home_network(addr[0]):
            conn.close()
            continue

        def serve(conn=conn, addr=addr):
            nonlocal current
            try:
                if not handshake(conn, state, pairing):
                    conn.close()
                    return
            except (OSError, ConnectionError, struct.error):
                conn.close()
                return
            if current:
                current.close()   # one phone at a time: the newest wins
            current = session = Session(conn, backend, args)
            say('Phone connected from %s.' % addr[0])
            session.run()
            say('Phone disconnected.')
        threading.Thread(target=serve, daemon=True).start()


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        pass
