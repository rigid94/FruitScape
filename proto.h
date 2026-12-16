// proto.h - what FruitScape (the phone app) and FruitScape Host (the PC program, host/fruitscape_host.py) say to each
// other. Everything is little-endian. host/fruitscape_host.py has the same numbers: change both together.
//
// Finding the PC: the app sends FS_ASK as a UDP datagram to the network's broadcast address, port FS_PORT. A host
// answers FS_ANS + u16 its TCP port + 8 bytes host id + its name (UTF-8, up to 32 bytes).
//
// The connection (TCP): messages of u32 payload length, u8 type, payload.
//   app  -> HELLO  u8 version, u8 mode (FS_MODE_*), 16 bytes device id, 16 bytes app nonce, the console's name
//   host -> CHAL   16 bytes host nonce, u8 1 while the host is taking pairing codes
//   app  -> PROOF  HMAC-SHA256(key, "C" + device id + app nonce + host nonce)
//   host -> OK     HMAC-SHA256(key, "S" + the same) [+ pairing: the new 32-byte token XOR HMAC(key, "T" + the same)]
//        or NO     u8 FS_NO_*
// key: pairing: SHA256(FS_PAIR_LABEL + the six digits the host shows); later: the token the pairing handed over.
// So neither the code nor the token crosses the network. What follows is not encrypted: this is for a home network.
#pragma once

#define FS_PORT 47823
#define FS_ASK "FSCAPE1?"
#define FS_ANS "FSCAPE1!"
#define FS_VERSION 1
#define FS_PAIR_LABEL "FruitScape pair v1"
#define FS_MAX_FROM_HOST (2u << 20)

enum { FS_MODE_PAIR = 1, FS_MODE_AUTH = 2 };
enum { FS_NO_CODE = 1, FS_NO_UNKNOWN = 2, FS_NO_CLOSED = 3, FS_NO_VERSION = 5 };

enum {
    FS_HELLO = 1, FS_CHAL = 2, FS_PROOF = 3, FS_OK = 4, FS_NO = 5,
    // app -> host
    FS_VIEW = 0x10,     // u16 seq, i32 sx sy sw sh (window pixels), u16 dx dy dw dh (screen pixels), u8 sideways, u8 fps, u8 quality
    FS_MOVE = 0x11,     // i32 x, y: the pointer, in window pixels
    FS_BUTTON = 0x12,   // u8 which (0 left, 1 right), u8 down, i32 x, y
    FS_WHEEL = 0x13,    // i8 notches (+ away from the player), i32 x, y
    FS_KEY = 0x14,      // u8 FS_KEY_*, u8 down
    FS_TEXT = 0x15,     // u8 1: Enter after it, then UTF-8 text
    FS_ACK = 0x16,      // u32 the frame that is now on the phone
    FS_PING = 0x17,     // u32 anything; comes back in a PONG
    FS_PAUSE = 0x18,    // u8 1: no frames until 0
    // host -> app
    FS_INFO = 0x20,     // u8 FS_WIN_*, u16 window width, height, then its title
    FS_FRAME = 0x21,    // u32 number, u16 the view's seq, u8 n, then n of: u8 tile, u32 length, a JPEG
    FS_PONG = 0x22,
};
enum { FS_KEY_LEFT = 1, FS_KEY_RIGHT, FS_KEY_UP, FS_KEY_DOWN, FS_KEY_ENTER, FS_KEY_ESCAPE, FS_KEY_SPACE, FS_KEY_BACKSPACE, FS_KEY_COUNT };
enum { FS_WIN_NONE = 0, FS_WIN_OK = 1, FS_WIN_MINIMIZED = 2 };

// The phone's screen: 384 x 640, in twelve textures (FruitBasket's phonekit.portrait.hd_tiles order)
#define FS_W 384
#define FS_H 640
#define FS_TILES 12
#define FS_TILE_LIST {{0, 0, 256}, {256, 0, 128}, {256, 128, 128}, {0, 256, 128}, {128, 256, 128}, {256, 256, 128}, \
                      {0, 384, 128}, {128, 384, 128}, {256, 384, 128}, {0, 512, 128}, {128, 512, 128}, {256, 512, 128}}
