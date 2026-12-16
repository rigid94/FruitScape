#!/usr/bin/env python3
"""win_check.py <port> <code> <target's log> <out.png> - plays the phone's part against a FruitScape Host running on
this Windows PC (started with --window "FruitScape Test" --bind 127.0.0.1): pairs, asks for the whole window, checks
the picture, then clicks, turns the wheel, presses a key and types, and checks that the test window got exactly that.
The mouse really moves for a moment; it is put back where it was."""
import ctypes, hashlib, hmac, io, json, os, socket, struct, sys, time
from PIL import Image
port, code, log, out = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
TILES = [(0, 0, 256), (256, 0, 128), (256, 128, 128), (0, 256, 128), (128, 256, 128), (256, 256, 128),
         (0, 384, 128), (128, 384, 128), (256, 384, 128), (0, 512, 128), (128, 512, 128), (256, 512, 128)]
def msg(t, p=b''): return struct.pack('<IB', len(p), t) + p
def exact(s, n):
    b = b''
    while len(b) < n:
        part = s.recv(n - len(b))
        if not part: raise SystemExit('the host closed the connection')
        b += part
    return b
def recv(s):
    n, t = struct.unpack('<IB', exact(s, 5)); return t, exact(s, n)
mac = lambda key, tag, ctx: hmac.new(key, tag + ctx, hashlib.sha256).digest()
def connect(key, mode, devid):
    s = socket.create_connection(('127.0.0.1', port), timeout=5)
    nc = os.urandom(16)
    s.sendall(msg(1, bytes([1, mode]) + devid + nc + b'check'))
    t, p = recv(s); assert t == 2, t
    ctx = devid + nc + p[:16]
    s.sendall(msg(3, mac(key, b'C', ctx)))
    t, p = recv(s)
    if t != 4: return None, None
    assert p[:32] == mac(key, b'S', ctx), 'the host did not prove itself'
    token = bytes(a ^ b for a, b in zip(p[32:64], mac(key, b'T', ctx))) if mode == 1 else None
    return s, token

devid = os.urandom(16)
s, _ = connect(hashlib.sha256(b'FruitScape pair v1' + b'000000').digest(), 1, devid)
assert s is None, 'a wrong code was accepted'
print('wrong code refused')
s, token = connect(hashlib.sha256(b'FruitScape pair v1' + code.encode()).digest(), 1, devid)
assert s and len(token) == 32
print('paired')
s.close()
s, _ = connect(token, 2, devid)
assert s, 'the token was refused'
print('connected again with the token')
s.settimeout(5)
w = h = 0
while not w:
    t, p = recv(s)
    if t == 0x20:
        state, w, h = struct.unpack('<BHH', p[:5]); title = p[5:].decode()
        if state != 1:
            print('window state %d (%d x %d), waiting' % (state, w, h)); w = 0
print('window: "%s", %d x %d' % (title, w, h))
scale = min(384 / w, 640 / h); dw, dh = round(w * scale), round(h * scale); dx, dy = (384 - dw) // 2, (640 - dh) // 2
s.sendall(msg(0x10, struct.pack('<H4i4H3B', 1, 0, 0, w, h, dx, dy, dw, dh, 0, 20, 85)))
screen, frames, sizes, t0 = Image.new('RGB', (384, 640)), 0, [], time.time()
while frames < 6 and time.time() - t0 < 5:
    try: t, p = recv(s)
    except socket.timeout: break
    if t != 0x21: continue
    number, seq, n = struct.unpack('<IHB', p[:7]); at = 7
    for _ in range(n):
        i, ln = struct.unpack('<BI', p[at:at + 5]); at += 5
        screen.paste(Image.open(io.BytesIO(p[at:at + ln])), TILES[i][:2]); at += ln
    sizes.append(len(p)); frames += 1
    s.sendall(msg(0x16, struct.pack('<I', number)))
    if frames == 1: s.settimeout(0.7)   # (a still window: no more frames come, which is right)
screen.save(out)
print('frames: %d, bytes each: %s' % (frames, sizes))
assert frames >= 1
def near(px, want): return all(abs(a - b) < 45 for a, b in zip(px, want))
q = lambda fx, fy: screen.getpixel((dx + int(dw * fx), dy + int(dh * fy)))
for (fx, fy), want, name in (((.25, .25), (200, 30, 30), 'red'), ((.75, .25), (30, 200, 30), 'green'), ((.25, .75), (30, 30, 200), 'blue'), ((.75, .75), (200, 200, 30), 'yellow')):
    assert near(q(fx, fy), want), 'the %s quarter is %s' % (name, q(fx, fy))
assert screen.getpixel((5, 5)) == (0, 0, 0) or max(screen.getpixel((5, 5))) < 12
print('picture: the four quarters are where they belong')

class POINT(ctypes.Structure): _fields_ = [('x', ctypes.c_long), ('y', ctypes.c_long)]
was = POINT(); ctypes.windll.user32.GetCursorPos(ctypes.byref(was))
s.settimeout(5)
x, y = w // 4, h // 4
s.sendall(msg(0x11, struct.pack('<ii', x, y))); time.sleep(0.15)
s.sendall(msg(0x12, struct.pack('<BBii', 0, 1, x, y))); time.sleep(0.08)
s.sendall(msg(0x12, struct.pack('<BBii', 0, 0, x, y))); time.sleep(0.15)
x2, y2 = w * 3 // 4, h * 3 // 4
s.sendall(msg(0x12, struct.pack('<BBii', 1, 1, x2, y2))); time.sleep(0.08)
s.sendall(msg(0x12, struct.pack('<BBii', 1, 0, x2, y2))); time.sleep(0.15)
s.sendall(msg(0x13, struct.pack('<bii', 1, x2, y2))); time.sleep(0.15)
s.sendall(msg(0x14, bytes([1, 1]))); time.sleep(0.08)
s.sendall(msg(0x14, bytes([1, 0]))); time.sleep(0.15)
s.sendall(msg(0x15, bytes([1]) + b'hi')); time.sleep(0.5)
s.sendall(msg(0x12, struct.pack('<BBii', 0, 1, x, y))); time.sleep(0.1)   # held when the phone goes away...
s.close(); time.sleep(0.6)                                                # ...the host lets go of it
ctypes.windll.user32.SetCursorPos(was.x, was.y)
ev = [json.loads(l) for l in open(log) if l.strip()]
for e in ev: print('  ', e)
downs = [e for e in ev if e['e'] == 'down']; ups = [e for e in ev if e['e'] == 'up']
assert len(downs) == 3 and len(ups) == 3, 'clicks: %d down, %d up' % (len(downs), len(ups))
assert downs[0]['which'] == 0 and abs(downs[0]['x'] - .25) < .02 and abs(downs[0]['y'] - .25) < .02
assert downs[1]['which'] == 1 and abs(downs[1]['x'] - .75) < .02 and abs(downs[1]['y'] - .75) < .02
assert [e['delta'] for e in ev if e['e'] == 'wheel'] == [120]
keys = [e['key'] for e in ev if e['e'] == 'key']
assert keys[0] == 'Left' and ''.join(e['char'] for e in ev if e['e'] == 'key' and e['char'] in 'hi' and e['char']) == 'hi' and keys[-1] == 'Return', keys
print('input: two clicks where they were aimed, one wheel notch, Left, "hi", Enter; the held button was let go')
print('ALL OK')
