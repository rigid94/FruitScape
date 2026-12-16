// fs_app.h - what the PC tests reach into app.c for
#pragma once
#include <stdint.h>
#include "view.h"

struct fs_app_look {
    int state, rows, menu, keyboard;      // state: 0 start, 1 code, 2 connecting, 3 stream
    double ptr_x, ptr_y;                  // the pointer, in the window's pixels
    int win_w, win_h, zoom, sideways, camera, have_picture;
    fs_view view;
    char note[240];
};
void fs_app_pad(uint16_t held, uint16_t pressed, double now);   // one controller sample
int fs_app_frame(uint8_t *out);                                 // the screen's textures as last packed (384 x 640 bytes, slot order)
void fs_app_look(struct fs_app_look *out);
