// The app against a real FruitScape Host (its stand-in window: four colored quarters, 765 x 503) and the desktop
// phone: find the PC, pair with the code (a wrong one first), check the picture, move the pointer, click, zoom, turn
// the picture, use the camera keys, the wheel and the menu, disconnect, come back without a code, and lose the PC.
// What the phone would show at each step is saved (test-N.bin: 384 x 640 of BC7 in slot order; tests/frames.py).
#include "phone_desktop.h"
#include "app_gen.h"
#include "../bc7.h"
#include "../fs_app.h"
#include "../link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); look(); printf("note: %s\n", L.note); exit(1); } } while (0)

static struct fs_app_look L;
static void look(void) { fs_app_look(&L); }
static double clock_s;
static void run(int ms, uint16_t held, uint16_t pressed) {   // real time passes too: the link is a real thread
    for (int t = 0; t < ms; t += 20) {
        usleep(20 * 1000);
        clock_s += .02;
        fs_app_pad(held, pressed, clock_s);   // the console gives a sample every tick, pressed or not
        pressed = 0;
        desktop_advance(20);
    }
    look();
}
static void tap(uint16_t button) { run(60, button, button); run(100, 0, 0); }
#define WAIT(cond, ms) do { int t_; for (t_ = 0; t_ < (ms) && !(cond); t_ += 40) run(40, 0, 0); CHECK(cond); } while (0)

static const struct { int x, y, side; } tiles[FS_TILES] = FS_TILE_LIST;
static uint8_t frame[FS_W * FS_H], rgb[FS_W * FS_H * 3];
static void decode(void) {
    static uint8_t tile[256 * 256 * 3];
    size_t at = 0;
    CHECK(fs_app_frame(frame));
    for (int i = 0; i < FS_TILES; i++) {
        fs_bc7_unpack(frame + at, tiles[i].side, tile);
        for (int y = 0; y < tiles[i].side; y++)
            memcpy(rgb + ((size_t)(tiles[i].y + y) * FS_W + (size_t)tiles[i].x) * 3, tile + (size_t)y * (size_t)tiles[i].side * 3, (size_t)tiles[i].side * 3);
        at += (size_t)(tiles[i].side * tiles[i].side);
    }
}
static void save(int n) {
    char name[64];
    decode();
    snprintf(name, sizeof name, "test-%d.bin", n);
    FILE *f = fopen(name, "wb");
    CHECK(f && fwrite(frame, 1, sizeof frame, f) == sizeof frame);
    fclose(f);
}
// the color at a screen pixel: 'r', 'g', 'b', 'y' (the stand-in window's quarters), 'k' black, '?' something else
static char color(int x, int y) {
    const uint8_t *p = rgb + ((size_t)y * FS_W + (size_t)x) * 3;
    int r = p[0] > 140, g = p[1] > 140, b = p[2] > 140, dark = p[0] < 70 && p[1] < 70 && p[2] < 70;
    return dark ? 'k' : r && !g && !b ? 'r' : !r && g && !b ? 'g' : !r && !g && b ? 'b' : r && g && !b ? 'y' : '?';
}
static int events(const char *needle) {   // how many of the host's event lines have this in them
    static char buf[1 << 20];
    FILE *f = fopen("events.log", "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    int count = 0;
    for (char *p = buf; (p = strstr(p, needle)); p += strlen(needle)) count++;
    return count;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    desktop_caps(0xffffffffu);
    desktop_start();
    desktop_phone(1, 1, 1);
    desktop_event(PHONE_EV_PAGE(0));

    // the PC answers the search
    WAIT(L.rows == 1, 6000);
    run(300, 0, 0);
    save(1);
    CHECK(L.state == 0);

    // pick it: it wants its code. A wrong one is refused, the right one connects
    tap(PHONE_PAD_CROSS);
    CHECK(L.state == 1);
    save(2);
    tap(PHONE_PAD_CROSS);
    CHECK(desktop_keyboard() && L.keyboard);
    CHECK(!desktop_keyboard_finish(PHONE_TEXT_OK, "000000"));
    run(200, 0, 0);
    WAIT(L.state != 2, 6000);
    CHECK(L.state == 1 && strstr(L.note, "didn't match"));
    tap(PHONE_PAD_CROSS);
    CHECK(desktop_keyboard());
    CHECK(!desktop_keyboard_finish(PHONE_TEXT_OK, "123456"));
    WAIT(L.state == 3, 6000);
    WAIT(L.have_picture && L.win_w == 765 && L.win_h == 503, 5000);
    run(600, 0, 0);
    save(3);   // the whole window, centered: 384 x 252 at y 194
    CHECK(L.view.sw == 765 && L.view.sh == 503 && L.view.dw == 384 && L.view.dx == 0 && L.view.dy == (640 - L.view.dh) / 2);
    int top = L.view.dy, hh = L.view.dh;
    printf("fit: the window is at y %d, %d high\n", top, hh);
    CHECK(color(10, top + 50) == 'r' && color(375, top + 50) == 'g');   // (beside the Controls panel, under the moving box)
    CHECK(color(10, top + hh - 20) == 'b' && color(375, top + hh - 20) == 'y');
    CHECK(color(40, 60) == 'k');

    // the pointer starts in the middle; holding Right moves it, and the PC's mouse with it
    CHECK(L.ptr_x > 380 && L.ptr_x < 385 && L.ptr_y > 249 && L.ptr_y < 254);
    run(400, PHONE_PAD_RIGHT, 0);
    run(200, 0, 0);
    CHECK(L.ptr_x > 420 && L.ptr_y > 249 && L.ptr_y < 254);
    CHECK(events("\"move\"") > 0);
    // Cross: one click where the pointer is; Square: one right click
    char want[96];
    tap(PHONE_PAD_CROSS);
    run(200, 0, 0);
    snprintf(want, sizeof want, "\"which\": 0, \"down\": 1, \"x\": %d, \"y\": %d", (int)L.ptr_x, (int)L.ptr_y);
    CHECK(events(want) == 1 && events("\"which\": 0, \"down\": 0") == 1);
    tap(PHONE_PAD_SQUARE);
    run(200, 0, 0);
    CHECK(events("\"which\": 1, \"down\": 1") == 1 && events("\"which\": 1, \"down\": 0") == 1);
    // holding Cross while moving is a drag: one press, one release
    run(300, PHONE_PAD_CROSS | PHONE_PAD_DOWN, PHONE_PAD_CROSS);
    run(200, 0, 0);
    CHECK(events("\"which\": 0, \"down\": 1") == 2 && events("\"which\": 0, \"down\": 0") == 2 && L.ptr_y > 260);
    save(4);

    // R1: zoom in. 75%: the window's width no longer fits, so the part around the pointer shows; its height still does
    tap(PHONE_PAD_R1);
    WAIT(L.zoom == 1 && L.view.sw == 512 && L.view.dw == 384 && L.view.sh == 503 && L.view.dh == 377, 2000);
    run(700, 0, 0);
    save(5);
    printf("zoom 75%%: the window from %d, %d (%d x %d)\n", L.view.sx, L.view.sy, L.view.sw, L.view.sh);
    CHECK(L.view.sx <= (int)L.ptr_x && (int)L.ptr_x < L.view.sx + L.view.sw);
    CHECK(color(5, L.view.dy + 60) != 'k' && color(378, L.view.dy + 60) != 'k' && color(5, 5) == 'k');   // side to side now
    tap(PHONE_PAD_R1);
    CHECK(L.zoom == 2);
    tap(PHONE_PAD_R1);
    WAIT(L.zoom == 3 && L.view.dh == 640 && L.view.sh == 427 && L.view.sw == 256, 2000);   // 150%: the screen is full
    run(700, 0, 0);
    save(10);
    CHECK(color(5, 5) != 'k' && color(378, 634) != 'k');
    CHECK(L.view.sy <= (int)L.ptr_y && (int)L.ptr_y < L.view.sy + L.view.sh);
    tap(PHONE_PAD_L1);
    tap(PHONE_PAD_L1);
    tap(PHONE_PAD_L1);
    CHECK(L.zoom == 0);

    // R3: sideways. 640 x 384 turned a quarter clockwise: the window's top left is at the phone's top right
    tap(PHONE_PAD_R3);
    WAIT(L.sideways && L.view.rot == 1 && L.view.dh == 384, 2000);
    run(700, 0, 0);
    save(6);
    int ux = L.view.dx + L.view.dw / 8, uy = L.view.dh / 4;   // a point in the window's red quarter, sideways
    CHECK(color(FS_W - 1 - uy, ux) == 'r');
    CHECK(color(FS_W - 1 - uy, L.view.dx + L.view.dw * 7 / 8) == 'g');
    CHECK(color(FS_W - 1 - L.view.dh * 7 / 8, ux) == 'b');
    tap(PHONE_PAD_R3);
    WAIT(!L.sideways && L.view.rot == 0, 2000);

    // L3: the D-pad is the camera's arrow keys, down and up with the button
    tap(PHONE_PAD_L3);
    CHECK(L.camera);
    double px = L.ptr_x;
    run(300, PHONE_PAD_LEFT, PHONE_PAD_LEFT);
    CHECK(events("\"key\": \"left\", \"down\": 1") == 1 && events("\"key\": \"left\", \"down\": 0") == 0);
    run(200, 0, 0);
    CHECK(events("\"key\": \"left\", \"down\": 0") == 1 && L.ptr_x == px);
    tap(PHONE_PAD_L3);
    CHECK(!L.camera);
    // R2: the wheel
    tap(PHONE_PAD_R2);
    run(200, 0, 0);
    CHECK(events("\"notches\": 1") == 1);

    // the menu: type a message
    tap(PHONE_PAD_TRIANGLE);
    CHECK(L.menu);
    run(200, 0, 0);
    save(7);
    tap(PHONE_PAD_CROSS);
    CHECK(desktop_keyboard() && !L.menu);
    CHECK(!desktop_keyboard_finish(PHONE_TEXT_OK, "hello there"));
    run(300, 0, 0);
    CHECK(events("\"text\": \"hello there\", \"enter\": 1") == 1);
    // ... press Escape
    tap(PHONE_PAD_TRIANGLE);
    tap(PHONE_PAD_DOWN); tap(PHONE_PAD_DOWN);
    tap(PHONE_PAD_CROSS);
    run(200, 0, 0);
    CHECK(events("\"key\": \"escape\", \"down\": 1") == 1 && events("\"key\": \"escape\", \"down\": 0") == 1);
    CHECK(events("\"which\": 0, \"down\": 1") == 2);   // (the Cross that chose in the menu was not a click in the game)

    // putting the phone away pauses the picture and lets go of everything; back, it goes on
    run(100, PHONE_PAD_CROSS, PHONE_PAD_CROSS);
    desktop_phone(1, 1, 0);
    run(300, 0, 0);
    CHECK(events("\"which\": 0, \"down\": 0") == 3);
    desktop_phone(1, 1, 1);
    run(800, 0, 0);
    CHECK(L.state == 3 && L.have_picture);
    decode();
    CHECK(color(10, top + 50) == 'r');

    // the menu: disconnect. The PC lets go of everything; the paired PC is then one press away, no code
    tap(PHONE_PAD_TRIANGLE);
    for (int i = 0; i < 6; i++) tap(PHONE_PAD_DOWN);
    tap(PHONE_PAD_CROSS);
    CHECK(L.state == 0 && strstr(L.note, "Disconnected"));
    WAIT(events("\"release\"") == 1, 3000);
    WAIT(L.rows == 1, 3000);
    run(500, 0, 0);
    save(8);
    CHECK(L.state == 0);   // (it does not connect by itself after a Disconnect)
    tap(PHONE_PAD_CROSS);
    WAIT(L.state == 3, 6000);
    WAIT(L.have_picture, 5000);
    CHECK(!desktop_keyboard());

    // the PC's program ends: the app says so and goes back to looking for it
    FILE *f = fopen("host.pid", "r");
    int pid = 0;
    CHECK(f && fscanf(f, "%d", &pid) == 1 && pid > 1);
    fclose(f);
    char cmd[64];
    snprintf(cmd, sizeof cmd, "kill %d", pid);
    CHECK(system(cmd) == 0);
    WAIT(L.state == 0 && strstr(L.note, "dropped"), 9000);
    run(4500, 0, 0);
    save(9);
    CHECK(L.state == 0 && L.rows == 1);   // still listed (paired), not answering

    // forgetting it: nothing is listed any more
    lk_forget();
    run(500, 0, 0);
    CHECK(L.rows == 0);
    desktop_stop();
    printf("test_app: %d checks passed\n", checks);
    return 0;
}
