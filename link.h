// link.h - the connection to FruitScape Host on the PC (proto.h): finding it on the network, pairing, the picture
// coming in and the pointer going out. It runs on its own thread; everything here may be called from the app's loop.
#pragma once
#include <stdint.h>
#include "proto.h"

enum { LK_OFF, LK_CONNECTING, LK_ON };
enum {
    LK_E_NONE = 0,
    LK_E_REACH,     // no answer at that address
    LK_E_CODE,      // the pairing code was wrong
    LK_E_UNKNOWN,   // the PC doesn't know this console (any more): pair again
    LK_E_CLOSED,    // the PC isn't taking pairing codes right now
    LK_E_VERSION,   // the PC's program is another version
    LK_E_HOST,      // the PC didn't prove it is the one this console was paired with
    LK_E_LOST,      // the connection dropped
};

typedef struct {
    char ip[48];
    int port;
    uint8_t id[8];
    char name[40];
    double seen;   // lk_now() when it last answered
} lk_host;

typedef struct {
    int state, error;         // LK_*, and the last attempt's LK_E_*
    int win, win_w, win_h;    // FS_WIN_*, the window's size in its own pixels
    char title[72];
    unsigned frames;          // pictures received on this connection
    int rtt_ms;               // the last ping's round trip, -1: none yet
    lk_host host;             // the PC connected to, or being tried
} lk_status;

void lk_init(const char *dir, const char *console_name, void (*log)(const char *fmt, ...));
void lk_stop(void);
double lk_now(void);                           // seconds, monotonic

void lk_search(int on);                        // ask the network for hosts once a second while on
int lk_found(lk_host *out, int max);           // the hosts that answered in the last 4 seconds
int lk_saved(lk_host *out);                    // 1: this console is paired with a PC (out: where it was last)
void lk_forget(void);                          // drop that pairing

void lk_connect(const lk_host *h, const char *code);   // code: the six digits, to pair; NULL: the saved pairing
void lk_disconnect(void);
void lk_get(lk_status *s);

// to the PC (nothing happens unless connected)
void lk_view(unsigned seq, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int sideways, int fps, int quality);
void lk_move(int x, int y);
void lk_button(int which, int down, int x, int y);
void lk_wheel(int notches, int x, int y);
void lk_key(int key, int down);
void lk_text(const char *utf8, int enter);
void lk_pause(int on);

// The newest picture: FS_W x FS_H pixels, 4 bytes each (R, G, B, x). Copies it when it is newer than *gen says
// (then returns 1, with *gen and the seq of the view it was made for).
int lk_surface(uint8_t *rgbx, unsigned *gen, unsigned *view_seq);

// jpeg.c: a JPEG as R, G, B, x pixels (NULL: not one); free with fs_jpeg_free
uint8_t *fs_jpeg(const uint8_t *data, int n, int *w, int *h);
void fs_jpeg_free(uint8_t *pixels);
