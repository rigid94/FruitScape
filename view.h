// view.h - which part of the PC's window is on the phone, and where. The window is W x H pixels; the phone's screen
// is 384 x 640 upright, or 640 x 384 when the picture is laid sideways. At "fit" the whole window shows, centered;
// zoomed in, the visible part follows the pointer.
#pragma once
#include "proto.h"

typedef struct {
    int sx, sy, sw, sh;   // the part of the window, in its pixels
    int dx, dy, dw, dh;   // where it goes on the screen (640 x 384 when sideways)
    int rot;              // 1: sideways
} fs_view;

static inline int fs_screen_w(int rot) { return rot ? FS_H : FS_W; }
static inline int fs_screen_h(int rot) { return rot ? FS_W : FS_H; }
static inline double fs_fit(int w, int h, int rot) {
    double a = (double)fs_screen_w(rot) / w, b = (double)fs_screen_h(rot) / h;
    return a < b ? a : b;
}

// One axis: size the window's extent, screen the screen's, scale screen pixels per window pixel, at the pointer,
// *pan where the visible part starts (kept between calls, so the picture only moves when the pointer nears an edge).
static inline void fs_view_axis(int size, int screen, double scale, double at, double *pan, int *s, int *sn, int *d, int *dn) {
    double vis = screen / scale;
    if (vis >= size) {
        *s = 0; *sn = size;
        *dn = (int)(size * scale + 0.5);
        if (*dn > screen) *dn = screen;
        if (*dn < 1) *dn = 1;
        *d = (screen - *dn) / 2;
        *pan = 0;
        return;
    }
    double p = *pan, margin = vis * 0.25;
    if (at < p + margin) p = at - margin;
    if (at > p + vis - margin) p = at - (vis - margin);
    if (p > size - vis) p = size - vis;
    if (p < 0) p = 0;
    *pan = p;
    *sn = (int)(vis + 0.5);
    *s = (int)(p + 0.5);
    if (*s + *sn > size) *s = size - *sn;
    *d = 0; *dn = screen;
}

// level: screen pixels per window pixel, 0 = fit
static inline void fs_view_make(fs_view *v, int w, int h, int rot, double level, double px, double py, double *pan_x, double *pan_y) {
    double scale = level > 0 ? level : fs_fit(w, h, rot);
    v->rot = rot;
    fs_view_axis(w, fs_screen_w(rot), scale, px, pan_x, &v->sx, &v->sw, &v->dx, &v->dw);
    fs_view_axis(h, fs_screen_h(rot), scale, py, pan_y, &v->sy, &v->sh, &v->dy, &v->dh);
}
static inline double fs_view_scale(const fs_view *v) { return v->sw ? (double)v->dw / v->sw : 1; }
// a window point on the screen
static inline void fs_view_point(const fs_view *v, double wx, double wy, int *x, int *y) {
    *x = v->dx + (int)((wx - v->sx) * v->dw / (v->sw ? v->sw : 1));
    *y = v->dy + (int)((wy - v->sy) * v->dh / (v->sh ? v->sh : 1));
}
