// FruitScape - your RuneLite window on the GTA VI phone (a FruitBasket app).
// RuneLite keeps running on the PC, where FruitScape Host (host/fruitscape_host.py) copies its window's picture and
// sends it here; this app shows it on the phone's twelve textures and sends the pointer, clicks and a few keys back.
// One press here is one press there: nothing is repeated or done for the player.
//   D-pad      move the pointer (hold: faster)        Cross     click (hold and move: drag)
//   Square     right click                            Triangle  menu (type, Enter, Escape, camera keys, view)
//   L1 / R1    zoom the view out / in                 L2 / R2   mouse wheel
//   L3         D-pad moves the pointer / the camera   R3        picture upright / sideways
//   Circle     leave (the phone's own)
// Every screen is drawn here, on the picture (draw.c): the page is one full-screen live page, like FruitSurf's.
#include "app_gen.h"
#include "phone.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc7.h"
#include "draw.h"
#include "fs_app.h"
#include "link.h"
#include "view.h"

#define W FS_W
#define H FS_H
#define BG 0x17130f
#define PANEL 0x2a2219
#define SEL 0x5a4320
#define ORANGE 0xff981f
#define INK 0xf2e9d8
#define DIM 0xa89c86

static const struct { int x, y, side; } tiles[FS_TILES] = FS_TILE_LIST;
static int slot_of(int i) { return i ? PIC_HD0 + i - 1 : PIC_CANVAS; }

enum { S_START, S_CODE, S_CONNECTING, S_STREAM };
enum { K_NONE, K_CODE, K_ADDRESS, K_MESSAGE };
static int state = S_START, keyboard;
static lk_status ls;
static char note[240];

// ---- the start screen's list: the PCs that answer, and the paired one
#define MAX_ROWS 6
static lk_host rows[MAX_ROWS];
static int n_rows, row_paired[MAX_ROWS], row_live[MAX_ROWS], sel;
static uint8_t sel_id[8];
static lk_host pick;                 // the PC a code is being entered for
static int auto_connect = 1;         // connect to the paired PC without being asked
static double tried_at = -100;

// ---- the stream
static const double LEVELS[] = {0, 0.75, 1.0, 1.5, 2.0};   // screen pixels per window pixel; 0: the whole window
#define N_LEVELS ((int)(sizeof LEVELS / sizeof LEVELS[0]))
static const struct { const char *name; int fps, quality; } PRESETS[] = {{"Balanced", 20, 80}, {"Sharp", 12, 90}, {"Smooth", 30, 65}};
#define N_PRESETS ((int)(sizeof PRESETS / sizeof PRESETS[0]))
static int zoom, sideways, preset, camera;
static int win_w, win_h;
static double ptr_x, ptr_y, pan_x, pan_y;
static fs_view views[16], view_now;   // by seq: the picture on screen may still be an older view's
static unsigned view_seq, shown_seq;
static int view_valid, view_preset = -1;
static double view_at, move_at;
static int moved_x = -1, moved_y = -1;
static int down_left, down_right, down_keys;   // what the PC currently holds for us (keys: PHONE_PAD_* of the D-pad)
static double wheel_at, toast_until, help_until;
static char toast_text[96];
static int menu, menu_sel;

// ---- the pad and the picture
static double pad_t, held_since, move_fx, move_fy;
static int moving, armed, visible;
static double hidden_at;
static uint16_t rep_btn; static double rep_at;
static uint8_t base[W * H * 4], shot[W * H * 4];
static unsigned surf_gen; static int have_picture;
static uint64_t sent[FS_TILES];
static uint8_t packed[FS_TILES][256 * 256];
static int packed_any, dirty = 1;
static double painted_t;

static void say(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(note, sizeof note, fmt, ap);
    va_end(ap);
    dirty = 1;
}
static void toast(double now, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast_text, sizeof toast_text, fmt, ap);
    va_end(ap);
    toast_until = now + 2.5;
    dirty = 1;
}

void app_init(void) {
    zoom = phone_pref_int("zoom", 0);
    if (zoom < 0 || zoom >= N_LEVELS) zoom = 0;
    sideways = !!phone_pref_int("sideways", 0);
    preset = phone_pref_int("picture", 0);
    if (preset < 0 || preset >= N_PRESETS) preset = 0;
    lk_init(phone_dir(), "PS5", phone_log);
}
void app_stop(void) { lk_stop(); }

// ---- the start screen
static void refresh_rows(void) {
    lk_host saved;
    int paired = lk_saved(&saved), seen = 0;
    n_rows = lk_found(rows, MAX_ROWS - 1);
    for (int i = 0; i < n_rows; i++) {
        row_live[i] = 1;
        row_paired[i] = paired && !memcmp(rows[i].id, saved.id, 8);
        seen |= row_paired[i];
    }
    if (paired && !seen) {   // the paired PC isn't answering: still listed, so it can be tried
        rows[n_rows] = saved;
        row_live[n_rows] = 0;
        row_paired[n_rows++] = 1;
    }
    int at = -1;
    for (int i = 0; i < n_rows; i++)
        if (!memcmp(rows[i].id, sel_id, 8))
            at = i;
    sel = at >= 0 ? at : sel >= n_rows ? (n_rows ? n_rows - 1 : 0) : sel;
    if (n_rows)
        memcpy(sel_id, rows[sel].id, 8);
}
static void connect_to(const lk_host *h, const char *code, double now) {
    pick = *h;
    tried_at = now;
    lk_connect(h, code);
    state = S_CONNECTING;
    dirty = 1;
}
static void choose(const lk_host *h, int paired, double now) {
    if (paired) {
        auto_connect = 1;
        note[0] = 0;
        connect_to(h, NULL, now);
    } else {
        pick = *h;
        state = S_CODE;
        say("Enter the 6-digit code that FruitScape Host shows on %s.", h->name);
    }
}
static void release_all(void);
static void leave_stream(void) {
    release_all();
    state = S_START;
    menu = 0;
    have_picture = 0;
    dirty = 1;
}
static void failed(int error, double now) {
    state = S_START;
    tried_at = now;
    switch (error) {
    case LK_E_CODE:
        state = S_CODE;
        say("That code didn't match. Look at the PC and enter it again.");
        break;
    case LK_E_UNKNOWN:
        auto_connect = 0;
        say("%s doesn't know this console (any more). Pick it and enter its code.", pick.name);
        break;
    case LK_E_CLOSED:
        auto_connect = 0;
        say("%s isn't taking codes right now. Start FruitScape Host there with --pair, then pick it again.", pick.name);
        break;
    case LK_E_VERSION:
        auto_connect = 0;
        say("FruitScape Host on %s is another version than this app. Update both.", pick.name);
        break;
    case LK_E_HOST:
        auto_connect = 0;
        say("%s couldn't prove it is the PC this console was paired with. Not connected.", pick.name);
        break;
    default: say("No answer from %s. Is FruitScape Host running on it?", pick.name);
    }
}

// ---- the stream: view, pointer, what is held
static double scale_now(void) { return view_valid ? fs_view_scale(&view_now) : 1; }
static double level_scale(int z) { return LEVELS[z] > 0 ? LEVELS[z] : fs_fit(win_w ? win_w : 765, win_h ? win_h : 503, sideways); }
static void center_on_pointer(void) {
    double s = level_scale(zoom);
    pan_x = ptr_x - fs_screen_w(sideways) / s / 2;
    pan_y = ptr_y - fs_screen_h(sideways) / s / 2;
}
static void zoom_step(int by, double now) {
    double fit = level_scale(0);
    int z = zoom;
    for (;;) {
        z += by;
        if (z < 0 || z >= N_LEVELS) return;                 // already at the end
        if (z == 0 || LEVELS[z] > fit * 1.08) break;        // (a level that shows no more than "fit" is skipped)
    }
    zoom = z;
    phone_pref_set_int("zoom", zoom);
    center_on_pointer();
    if (zoom) toast(now, "Zoom %d%%", (int)(LEVELS[zoom] * 100 + 0.5)); else toast(now, "Whole window");
}
static void release_all(void) {
    if (down_left) lk_button(0, 0, (int)ptr_x, (int)ptr_y);
    if (down_right) lk_button(1, 0, (int)ptr_x, (int)ptr_y);
    static const struct { uint16_t pad; int key; } K[] = {{PHONE_PAD_LEFT, FS_KEY_LEFT}, {PHONE_PAD_RIGHT, FS_KEY_RIGHT}, {PHONE_PAD_UP, FS_KEY_UP}, {PHONE_PAD_DOWN, FS_KEY_DOWN}};
    for (int i = 0; i < 4; i++)
        if (down_keys & K[i].pad) lk_key(K[i].key, 0);
    down_left = down_right = down_keys = 0;
    moving = 0;
    rep_btn = 0;
}
static void enter_stream(double now) {
    state = S_STREAM;
    note[0] = 0;
    win_w = win_h = 0;
    view_valid = 0; view_preset = -1;
    have_picture = 0;
    menu = camera = 0;
    armed = 0;
    down_left = down_right = down_keys = 0;
    moved_x = moved_y = -1;
    help_until = now + 8;
    toast(now, "Connected to %s", ls.host.name);
}
static void stream_tick(double now) {
    if (ls.win == FS_WIN_OK && ls.win_w > 0 && ls.win_h > 0 && (ls.win_w != win_w || ls.win_h != win_h)) {
        win_w = ls.win_w; win_h = ls.win_h;
        ptr_x = win_w / 2.0; ptr_y = win_h / 2.0;
        center_on_pointer();
        dirty = 1;
    }
    if (!win_w) return;
    fs_view v;
    fs_view_make(&v, win_w, win_h, sideways, LEVELS[zoom], ptr_x, ptr_y, &pan_x, &pan_y);
    if ((!view_valid || memcmp(&v, &view_now, sizeof v) || view_preset != preset) && (now - view_at >= 0.03 || now < view_at)) {
        view_seq = (view_seq + 1) & 0xffff;
        views[view_seq & 15] = view_now = v;
        view_valid = 1; view_preset = preset; view_at = now;
        lk_view(view_seq, v.sx, v.sy, v.sw, v.sh, v.dx, v.dy, v.dw, v.dh, v.rot, PRESETS[preset].fps, PRESETS[preset].quality);
    }
    if (((int)ptr_x != moved_x || (int)ptr_y != moved_y) && (now - move_at >= 0.03 || now < move_at)) {
        moved_x = (int)ptr_x; moved_y = (int)ptr_y; move_at = now;
        lk_move(moved_x, moved_y);
    }
}

// ---- the menu
enum { M_TYPE, M_ENTER, M_ESCAPE, M_CAMERA, M_SIDEWAYS, M_PICTURE, M_DISCONNECT, M_FORGET, M_COUNT };
static void menu_label(int i, char *out, size_t n) {
    switch (i) {
    case M_TYPE: snprintf(out, n, "Type a message"); break;
    case M_ENTER: snprintf(out, n, "Press Enter"); break;
    case M_ESCAPE: snprintf(out, n, "Press Escape"); break;
    case M_CAMERA: snprintf(out, n, "D-pad moves: %s", camera ? "the camera" : "the pointer"); break;
    case M_SIDEWAYS: snprintf(out, n, "Picture: %s", sideways ? "sideways" : "upright"); break;
    case M_PICTURE: snprintf(out, n, "Quality: %s", PRESETS[preset].name); break;
    case M_DISCONNECT: snprintf(out, n, "Disconnect"); break;
    default: snprintf(out, n, "Forget this PC");
    }
}
static void set_camera(int on, double now) {
    release_all();
    camera = on;
    toast(now, camera ? "D-pad: camera (arrow keys)" : "D-pad: pointer");
}
static void set_sideways(int on, double now) {
    sideways = on;
    phone_pref_set_int("sideways", sideways);
    if (zoom && LEVELS[zoom] <= level_scale(0) * 1.08) zoom = 0;
    center_on_pointer();
    toast(now, sideways ? "Sideways" : "Upright");
}
static void menu_do(int i, double now) {
    switch (i) {
    case M_TYPE:
        if (!phone_text_input("Message (sent with Enter)", "", 80)) keyboard = K_MESSAGE;
        menu = 0;
        break;
    case M_ENTER: lk_key(FS_KEY_ENTER, 1); lk_key(FS_KEY_ENTER, 0); menu = 0; break;
    case M_ESCAPE: lk_key(FS_KEY_ESCAPE, 1); lk_key(FS_KEY_ESCAPE, 0); menu = 0; break;
    case M_CAMERA: set_camera(!camera, now); break;
    case M_SIDEWAYS: set_sideways(!sideways, now); break;
    case M_PICTURE:
        preset = (preset + 1) % N_PRESETS;
        phone_pref_set_int("picture", preset);
        break;
    case M_DISCONNECT:
        auto_connect = 0;
        lk_disconnect();
        leave_stream();
        say("Disconnected.");
        break;
    case M_FORGET:
        auto_connect = 0;
        lk_disconnect();
        lk_forget();
        leave_stream();
        say("This console is no longer paired with that PC.");
        break;
    }
    dirty = 1;
}

// ---- the pad. A press made before the page opened doesn't count: nothing is read until every button was let go.
static uint16_t stepped(uint16_t held, uint16_t pressed, double now) {   // Up / Down presses, repeating while held
    uint16_t go = pressed & (PHONE_PAD_UP | PHONE_PAD_DOWN);
    if (go) { rep_btn = go; rep_at = now + 0.4; }
    else if (rep_btn && (held & rep_btn) == rep_btn) { if (now >= rep_at) { go = rep_btn; rep_at = now + 0.12; } }
    else rep_btn = 0;
    return go;
}
static void stream_pad(uint16_t held, uint16_t pressed, double now, double dt) {
    if (pressed) help_until = 0;
    if (menu) {
        uint16_t go = stepped(held, pressed, now);
        if (go & PHONE_PAD_UP) menu_sel = (menu_sel + M_COUNT - 1) % M_COUNT;
        if (go & PHONE_PAD_DOWN) menu_sel = (menu_sel + 1) % M_COUNT;
        if (pressed & (PHONE_PAD_TRIANGLE | PHONE_PAD_SQUARE)) menu = 0;
        else if (pressed & PHONE_PAD_CROSS) menu_do(menu_sel, now);
        if (go || pressed) dirty = 1;
        if (!menu) armed = 0;   // the press that closed the menu is not a click in the game: let go first
        return;
    }
    if (pressed & PHONE_PAD_TRIANGLE) {
        release_all();
        menu = 1; menu_sel = 0; dirty = 1;
        return;
    }
    if (pressed & PHONE_PAD_L3) set_camera(!camera, now);
    if (pressed & PHONE_PAD_R3) set_sideways(!sideways, now);
    if (pressed & PHONE_PAD_L1) zoom_step(-1, now);
    if (pressed & PHONE_PAD_R1) zoom_step(1, now);
    if (!win_w) return;
    const uint16_t DIRS = PHONE_PAD_UP | PHONE_PAD_DOWN | PHONE_PAD_LEFT | PHONE_PAD_RIGHT;
    if (camera) {   // the arrow keys go down and up with the D-pad
        static const struct { uint16_t pad; int key; } K[] = {{PHONE_PAD_LEFT, FS_KEY_LEFT}, {PHONE_PAD_RIGHT, FS_KEY_RIGHT}, {PHONE_PAD_UP, FS_KEY_UP}, {PHONE_PAD_DOWN, FS_KEY_DOWN}};
        uint16_t want = (held | pressed) & DIRS;
        for (int i = 0; i < 4; i++)
            if ((want ^ down_keys) & K[i].pad) lk_key(K[i].key, !!(want & K[i].pad));
        down_keys = want;
    } else {
        int dx = !!(held & PHONE_PAD_RIGHT) - !!(held & PHONE_PAD_LEFT), dy = !!(held & PHONE_PAD_DOWN) - !!(held & PHONE_PAD_UP);
        if (dx || dy) {
            if (!moving) { moving = 1; held_since = now; move_fx = move_fy = 0; dt = 0.05; }   // a tap moves a little
            double speed = 50 + (now - held_since) * 520;   // screen pixels a second
            if (speed > 420) speed = 420;
            speed /= scale_now();                           // the same on screen at every zoom
            double nx = ptr_x + dx * speed * dt, ny = ptr_y + dy * speed * dt;
            ptr_x = nx < 0 ? 0 : nx > win_w - 1 ? win_w - 1 : nx;
            ptr_y = ny < 0 ? 0 : ny > win_h - 1 ? win_h - 1 : ny;
            dirty = 1;
        } else moving = 0;
    }
    int cross = !!((held | pressed) & PHONE_PAD_CROSS), square = !!((held | pressed) & PHONE_PAD_SQUARE);
    if (cross != down_left) {   // the button goes down and up with Cross: a tap is a click, holding it drags
        if (cross) { lk_move((int)ptr_x, (int)ptr_y); moved_x = (int)ptr_x; moved_y = (int)ptr_y; }
        lk_button(0, cross, (int)ptr_x, (int)ptr_y);
        down_left = cross;
    }
    if (square != down_right) {
        lk_button(1, square, (int)ptr_x, (int)ptr_y);
        down_right = square;
    }
    int turn = !!(held & PHONE_PAD_R2) - !!(held & PHONE_PAD_L2);
    if (turn && ((pressed & (PHONE_PAD_L2 | PHONE_PAD_R2)) || now - wheel_at >= 0.18)) {
        wheel_at = now;
        lk_wheel(turn, (int)ptr_x, (int)ptr_y);
    }
}
static void start_pad(uint16_t held, uint16_t pressed, double now) {
    if (state == S_CONNECTING) return;
    if (state == S_CODE) {
        if (pressed & PHONE_PAD_CROSS) { if (!phone_text_input("Pairing code", "", 6)) keyboard = K_CODE; }
        else if (pressed & PHONE_PAD_SQUARE) { state = S_START; note[0] = 0; dirty = 1; }
        return;
    }
    uint16_t go = stepped(held, pressed, now);
    if (n_rows && (go & PHONE_PAD_UP)) sel = (sel + n_rows - 1) % n_rows;
    if (n_rows && (go & PHONE_PAD_DOWN)) sel = (sel + 1) % n_rows;
    if (go && n_rows) { memcpy(sel_id, rows[sel].id, 8); dirty = 1; }
    if ((pressed & PHONE_PAD_CROSS) && n_rows) choose(&rows[sel], row_paired[sel], now);
    else if (pressed & PHONE_PAD_SQUARE) { if (!phone_text_input("The PC's address (like 192.168.0.20)", "", 15)) keyboard = K_ADDRESS; }
}
void fs_app_pad(uint16_t held, uint16_t pressed, double now) {
    double dt = now - pad_t;
    pad_t = now;
    if (dt < 0 || dt > 0.1) dt = 0.1;
    if (!armed) {
        if (!held && !pressed) armed = 1;
        return;
    }
    if (keyboard) return;
    if (state == S_STREAM) stream_pad(held, pressed, now, dt); else start_pad(held, pressed, now);
}

void app_event(int ev) {
    if (ev != PHONE_EV_TEXT || !keyboard) return;
    char text[PHONE_TEXT_MAX * 3 + 1];
    int what = keyboard, ok = phone_text_input_result(text, sizeof text) == PHONE_TEXT_OK;
    double now = phone_now();
    keyboard = K_NONE;
    armed = 0;   // (the keyboard's own Cross / Circle is not a press here)
    dirty = 1;
    if (!ok) return;
    if (what == K_MESSAGE) {
        if (text[0] && state == S_STREAM) lk_text(text, 1);
    } else if (what == K_CODE) {
        char code[8]; int n = 0;
        for (const char *c = text; *c; c++)
            if (*c >= '0' && *c <= '9' && n < 7) code[n++] = *c;
        code[n < 7 ? n : 6] = 0;
        if (n != 6) { say("The code is six digits. Look at the PC and enter it again."); return; }
        note[0] = 0;
        connect_to(&pick, code, now);
    } else if (what == K_ADDRESS) {
        unsigned a, b, c, d; char tail;
        if (sscanf(text, " %u.%u.%u.%u %c", &a, &b, &c, &d, &tail) != 4 || a > 255 || b > 255 || c > 255 || d > 255) {
            say("That isn't an address. It looks like 192.168.0.20: FruitScape Host shows it on the PC.");
            return;
        }
        lk_host h, saved;
        memset(&h, 0, sizeof h);
        snprintf(h.ip, sizeof h.ip, "%u.%u.%u.%u", a, b, c, d);
        snprintf(h.name, sizeof h.name, "%s", h.ip);
        h.port = FS_PORT;
        int paired = lk_saved(&saved) && !strcmp(saved.ip, h.ip);
        choose(paired ? &saved : &h, paired, now);
    }
}

// ---- drawing
static void draw_frame(const fs_canvas *c, const char *footer1, const char *footer2) {
    cv_fill(c, 0, 0, W, H, BG, 255);
    cv_fill(c, 0, 0, W, 4, ORANGE, 255);
    cv_text(c, (W - cv_text_w("FruitScape", 1)) / 2, 44, "FruitScape", 1, ORANGE);
    cv_wrap(c, 24, 82, W - 48, "Old School RuneScape from RuneLite on your PC", 0, DIM, 1);
    if (footer1) cv_wrap(c, 16, H - 74, W - 32, footer1, 0, DIM, 1);
    if (footer2) cv_wrap(c, 16, H - 52, W - 32, footer2, 0, DIM, 1);
}
static void draw_start(const fs_canvas *c) {
    draw_frame(c, n_rows ? "Cross: connect    Square: type the PC's address" : "Square: type the PC's address", "Circle: leave");
    int y = 128;
    if (note[0]) y = cv_wrap(c, 24, y, W - 48, note, 0, INK, 1) + 14;
    if (!n_rows) {
        y = cv_wrap(c, 24, y, W - 48, "Looking for FruitScape Host on your network...", 0, INK, 1) + 14;
        cv_wrap(c, 24, y, W - 48, "On the PC with RuneLite, run FruitScape Host. It comes with this app: see FruitScape's page on GitHub. "
                                  "The console and the PC have to be on the same home network.", 0, DIM, 1);
        return;
    }
    if (y < 150) y = 150;
    for (int i = 0; i < n_rows; i++, y += 56) {
        char line[96];
        cv_fill(c, 16, y, W - 32, 50, i == sel ? SEL : PANEL, 255);
        if (i == sel) cv_fill(c, 16, y, 4, 50, ORANGE, 255);
        cv_text(c, 30, y + 7, rows[i].name, 0, INK);
        snprintf(line, sizeof line, "%s%s", rows[i].ip, !row_live[i] ? "  -  not answering" : row_paired[i] ? "  -  paired" : "  -  needs its code");
        cv_text(c, 30, y + 27, line, 0, DIM);
    }
}
static void draw_message(const fs_canvas *c, const char *text, const char *footer1, const char *footer2) {
    draw_frame(c, footer1, footer2);
    cv_wrap(c, 24, 170, W - 48, text, 0, INK, 1);
}
static void draw_stream(const fs_canvas *c, double now) {
    int cw = cv_w(c), ch = cv_h(c);
    if (!have_picture || ls.win != FS_WIN_OK) {
        const char *text = ls.win == FS_WIN_MINIMIZED ? "RuneLite is minimized on the PC. Bring its window back up there."
                         : ls.win == FS_WIN_NONE && ls.rtt_ms >= 0 ? "RuneLite isn't open on the PC. Start it there: the picture comes by itself."
                         : "Waiting for the picture...";
        int th = 70, y = (ch - th) / 2;
        cv_fill(c, 20, y, cw - 40, th, PANEL, 235);
        cv_wrap(c, 32, y + 14, cw - 64, text, 0, INK, 1);
    } else {
        const fs_view *v = &views[shown_seq & 15];
        int free_below = ch - (v->dy + v->dh);
        if (free_below >= 64 && !menu) {   // room under the picture: the controls stay in sight
            int y = v->dy + v->dh + 14;
            y = cv_wrap(c, 12, y, cw - 24, camera ? "D-pad: camera    Cross: click    Square: right click" : "D-pad: pointer    Cross: click    Square: right click", 0, DIM, 1);
            if (free_below >= 100) cv_wrap(c, 12, y, cw - 24, "L1 R1: zoom    L2 R2: wheel    Triangle: menu", 0, DIM, 1);
        }
        int x, y;
        fs_view_point(v, ptr_x, ptr_y, &x, &y);
        cv_pointer(c, x, y);
    }
    if (now < help_until && !menu) {
        int x = (cw - 300) / 2, y = (ch - 190) / 2;
        cv_fill(c, x, y, 300, 190, 0x000000, 205);
        cv_text(c, x + 14, y + 10, "Controls", 0, ORANGE);
        static const char *const lines[] = {"D-pad: move the pointer", "Cross: click (hold: drag)", "Square: right click", "L1 / R1: zoom the view",
                                            "L2 / R2: mouse wheel", "L3: D-pad pointer or camera", "R3: upright or sideways", "Triangle: menu"};
        for (int i = 0; i < 8; i++)
            cv_text(c, x + 14, y + 34 + i * 19, lines[i], 0, INK);
    }
    if (menu) {
        int x = (cw - 300) / 2, rh = 34, y = (ch - (M_COUNT * rh + 60)) / 2;
        cv_fill(c, x, y, 300, M_COUNT * rh + 60, 0x100c08, 240);
        cv_text(c, x + 14, y + 8, "Menu", 0, ORANGE);
        for (int i = 0; i < M_COUNT; i++) {
            char label[64];
            menu_label(i, label, sizeof label);
            if (i == menu_sel) { cv_fill(c, x + 6, y + 32 + i * rh, 288, rh - 4, SEL, 255); cv_fill(c, x + 6, y + 32 + i * rh, 4, rh - 4, ORANGE, 255); }
            cv_text(c, x + 20, y + 32 + i * rh + 6, label, 0, i >= M_DISCONNECT ? 0xffb0a0 : INK);
        }
        cv_wrap(c, x, y + 36 + M_COUNT * rh, 300, "Cross: choose    Triangle: close", 0, DIM, 1);
    } else if (now < toast_until) {
        int tw = cv_text_w(toast_text, 0) + 24, x = (cw - tw) / 2;
        cv_fill(c, x, ch - 44, tw, 28, 0x000000, 200);
        cv_text(c, x + 12, ch - 39, toast_text, 0, INK);
    }
}

static uint64_t hash_tile(int i) {
    uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < tiles[i].side; y++) {
        const uint32_t *row = (const uint32_t *)(const void *)(shot + ((size_t)(tiles[i].y + y) * W + (size_t)tiles[i].x) * 4);
        for (int x = 0; x < tiles[i].side; x++)
            h = (h ^ (row[x] & 0xffffff)) * 1099511628211ull;
    }
    return h ? h : 1;
}
// The screen as it should look now, onto the phone: only the textures whose pixels changed are packed and sent.
static void paint(double now) {
    fs_canvas c = {shot, 0};
    if (state == S_STREAM) {
        unsigned seq = shown_seq;
        if (lk_surface(base, &surf_gen, &seq)) {
            if (!ls.frames) lk_get(&ls);   // (the first picture may be newer than this tick's status)
            if (ls.frames) { shown_seq = seq; have_picture = 1; }
        }
        if (have_picture) memcpy(shot, base, sizeof shot); else memset(shot, 0, sizeof shot);
        c.rot = have_picture ? views[shown_seq & 15].rot : 0;
        draw_stream(&c, now);
    } else if (state == S_CODE) draw_message(&c, note, "Cross: enter the code    Square: back", "Circle: leave");
    else if (state == S_CONNECTING) {
        char text[120];
        snprintf(text, sizeof text, "Connecting to %s...", pick.name);
        draw_message(&c, text, NULL, "Circle: leave");
    } else draw_start(&c);
    for (int i = 0; i < FS_TILES; i++) {
        uint64_t h = hash_tile(i);
        if (h == sent[i]) continue;
        fs_bc7_pack(shot + ((size_t)tiles[i].y * W + (size_t)tiles[i].x) * 4, W * 4, tiles[i].side, packed[i]);
        if (!phone_picture(slot_of(i), packed[i], (uint32_t)(tiles[i].side * tiles[i].side))) sent[i] = h;
        packed_any = 1;
    }
}

void app_tick(double now) {
    if (!phone_live_picture_visible()) {
        if (visible) {
            release_all();
            lk_pause(1);
            lk_search(0);
            hidden_at = now;
            for (int i = 0; i < FS_TILES; i++)
                phone_picture(slot_of(i), NULL, (uint32_t)(tiles[i].side * tiles[i].side));
        }
        visible = 0;
        if (state == S_STREAM && now - hidden_at > 60) {   // put away for a while: let the PC go
            lk_disconnect();
            leave_stream();
            auto_connect = 1;
        }
        return;
    }
    if (!visible) {
        visible = 1;
        dirty = 1;
        armed = 0;
        memset(sent, 0, sizeof sent);
        lk_pause(0);
    }
    lk_status was = ls;
    lk_get(&ls);
    if (was.state != ls.state || was.win != ls.win || was.frames != ls.frames) dirty = 1;
    if (state == S_START) {
        lk_search(1);
        refresh_rows();
        if (now - painted_t >= 0.25) dirty = 1;   // the list changes as PCs answer
        // the paired PC is connected to as soon as it answers (Cross on its row tries it even when it doesn't)
        for (int i = 0; i < n_rows && state == S_START; i++)
            if (auto_connect && !keyboard && row_paired[i] && row_live[i] && (now - tried_at >= 3 || now < tried_at)) {
                note[0] = 0;
                connect_to(&rows[i], NULL, now);
            }
    } else if (state == S_CONNECTING) {
        if (ls.state == LK_ON) enter_stream(now);
        else if (ls.state == LK_OFF) failed(ls.error, now);
    } else if (state == S_STREAM) {
        if (ls.state != LK_ON) {
            leave_stream();
            auto_connect = 1;
            tried_at = now;
            say("The connection to %s dropped. Trying again...", ls.host.name);
        } else stream_tick(now);
    }
    if (!keyboard) {
        uint16_t held = 0, pressed = 0;
        if (phone_pad_state(&held, &pressed)) fs_app_pad(held, pressed, now);
    }
    static int toast_on, help_on;
    if (toast_on != (now < toast_until) || help_on != (now < help_until)) { toast_on = now < toast_until; help_on = now < help_until; dirty = 1; }
    if ((dirty || state == S_STREAM) && (now - painted_t >= 0.033 || now < painted_t)) {
        painted_t = now;
        dirty = 0;
        paint(now);
    }
}

// ---- for the PC tests
int fs_app_frame(uint8_t *out) {
    size_t at = 0;
    for (int i = 0; i < FS_TILES; i++) {
        memcpy(out + at, packed[i], (size_t)(tiles[i].side * tiles[i].side));
        at += (size_t)(tiles[i].side * tiles[i].side);
    }
    return packed_any;
}
void fs_app_look(struct fs_app_look *o) {
    memset(o, 0, sizeof *o);
    o->state = state; o->rows = n_rows; o->menu = menu; o->keyboard = keyboard;
    o->ptr_x = ptr_x; o->ptr_y = ptr_y; o->win_w = win_w; o->win_h = win_h;
    o->zoom = zoom; o->sideways = sideways; o->camera = camera; o->have_picture = have_picture;
    o->view = view_now;
    snprintf(o->note, sizeof o->note, "%s", note);
}
