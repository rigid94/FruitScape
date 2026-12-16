// draw.h - the app's own drawing on the phone's picture: boxes, text and the pointer. Coordinates are the screen's as
// the player reads it: 384 x 640, or 640 x 384 when the picture lies sideways (then everything is turned with it).
#pragma once
#include <stdint.h>
#include "proto.h"

typedef struct {
    uint8_t *px;   // FS_W x FS_H pixels, 4 bytes each (R, G, B, x)
    int rot;       // 1: sideways
} fs_canvas;

int cv_w(const fs_canvas *c);
int cv_h(const fs_canvas *c);
void cv_fill(const fs_canvas *c, int x, int y, int w, int h, uint32_t rgb, int alpha);   // alpha 0..255
int cv_text_w(const char *s, int big);
int cv_text_h(int big);
int cv_text(const fs_canvas *c, int x, int y, const char *s, int big, uint32_t rgb);     // one line; the x after it
// Lines broken at spaces to fit w ("\n" starts a new one); center: each line centered in w. Returns the y under it.
int cv_wrap(const fs_canvas *c, int x, int y, int w, const char *s, int big, uint32_t rgb, int center);
void cv_pointer(const fs_canvas *c, int x, int y);
