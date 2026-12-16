// link.c - see link.h. One thread: while searching it asks the network for hosts; told to connect it opens the TCP
// connection, proves itself (proto.h) and then reads the PC's messages until the connection ends. The app's loop
// writes its small messages (pointer, clicks, views) straight to the socket.
#include "link.h"
#include "crypto.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>

#define MAX_FOUND 6
static const struct { int x, y, side; } tiles[FS_TILES] = FS_TILE_LIST;

static void nolog(const char *fmt, ...) { (void)fmt; }
static void (*logf_)(const char *fmt, ...) = nolog;
#define L(...) logf_(__VA_ARGS__)

static pthread_t thread;
static int started, quit;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;        // everything below up to the surface
static char dir_[300], console_[40];
static int searching, want_connect, want_disconnect;
static lk_host target; static char target_code[16];
static lk_status st = {.rtt_ms = -1};
static lk_host found[MAX_FOUND]; static int n_found;
static uint8_t devid[16], token[32]; static int have_token; static lk_host saved;

static pthread_mutex_t send_mu = PTHREAD_MUTEX_INITIALIZER;   // the socket, for writers
static int live_fd = -1;

static pthread_mutex_t surf_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t surface[FS_W * FS_H * 4]; static unsigned surf_gen, surf_view;

double lk_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

// ---- the pairing, kept in the app's folder: this console's id, the PC and the token it handed over
static void save_file(void) {   // (under mu)
    char path[400], hex[80];
    snprintf(path, sizeof path, "%s/link.txt", dir_);
    FILE *f = fopen(path, "w");
    if (!f) { L("link: can't write %s", path); return; }
    chmod(path, 0600);
    fs_hex(devid, 16, hex);
    fprintf(f, "device %s\n", hex);
    if (have_token) {
        fs_hex(saved.id, 8, hex);
        fprintf(f, "host %s %d %s %s\n", saved.ip, saved.port, hex, saved.name);
        fs_hex(token, 32, hex);
        fprintf(f, "token %s\n", hex);
    }
    fclose(f);
}
static void load_file(void) {
    char path[400], line[300], ip[48], hex[80], name[40];
    int have_dev = 0, have_host = 0, have_tok = 0, port;
    snprintf(path, sizeof path, "%s/link.txt", dir_);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "device ", 7) && strlen(line + 7) >= 32)
            have_dev = !fs_unhex(line + 7, devid, 16);
        else if (!strncmp(line, "token ", 6) && strlen(line + 6) >= 64)
            have_tok = !fs_unhex(line + 6, token, 32);
        else if (!strncmp(line, "host ", 5)) {
            name[0] = 0;
            if (sscanf(line, "host %47s %d %16s %39[^\n]", ip, &port, hex, name) >= 3 && strlen(hex) == 16 && !fs_unhex(hex, saved.id, 8)) {
                snprintf(saved.ip, sizeof saved.ip, "%s", ip);
                saved.port = port;
                snprintf(saved.name, sizeof saved.name, "%s", name[0] ? name : "PC");
                have_host = 1;
            }
        }
    }
    if (f)
        fclose(f);
    have_token = have_host && have_tok;
    if (!have_dev) {
        if (fs_random(devid, 16))
            for (int i = 0; i < 16; i++)
                devid[i] = (uint8_t)(rand() ^ (int)(lk_now() * 1000) >> i);
        save_file();
    }
}

int lk_saved(lk_host *out) {
    pthread_mutex_lock(&mu);
    int have = have_token;
    if (out)
        *out = saved;
    pthread_mutex_unlock(&mu);
    return have;
}
void lk_forget(void) {
    pthread_mutex_lock(&mu);
    have_token = 0;
    memset(token, 0, sizeof token);
    memset(&saved, 0, sizeof saved);
    save_file();
    pthread_mutex_unlock(&mu);
}

// ---- sockets
static int wait_fd(int fd, short ev, int ms) {   // 1 ready, 0 not in time, -1 broken
    struct pollfd p = {fd, ev, 0};
    for (;;) {
        int r = poll(&p, 1, ms);
        if (r < 0 && errno == EINTR)
            continue;
        return r < 0 ? -1 : r > 0;
    }
}
static int send_all(int fd, const void *buf, size_t n) {
    const uint8_t *p = buf;
    while (n) {
#ifdef MSG_NOSIGNAL
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
#else
        ssize_t k = send(fd, p, n, 0);
#endif
        if (k <= 0) {
            if (k < 0 && errno == EINTR)
                continue;
            return -1;
        }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}
static int send_msg_fd(int fd, int type, const void *payload, uint32_t n) {
    uint8_t buf[5 + 600];
    if (n > 600)
        return -1;
    buf[0] = (uint8_t)n; buf[1] = (uint8_t)(n >> 8); buf[2] = (uint8_t)(n >> 16); buf[3] = (uint8_t)(n >> 24);
    buf[4] = (uint8_t)type;
    if (n)
        memcpy(buf + 5, payload, n);
    return send_all(fd, buf, 5 + n);
}
static void send_msg(int type, const void *payload, uint32_t n) {   // the app's loop, and this thread's acks and pings
    pthread_mutex_lock(&send_mu);
    if (live_fd >= 0 && send_msg_fd(live_fd, type, payload, n))
        shutdown(live_fd, SHUT_RDWR);   // the reader notices and ends the connection
    pthread_mutex_unlock(&send_mu);
}
static int recv_all(int fd, void *buf, size_t n, int ms) {
    uint8_t *p = buf;
    double until = lk_now() + ms / 1000.0;
    while (n) {
        double left = until - lk_now();
        if (left <= 0 || wait_fd(fd, POLLIN, (int)(left * 1000) + 1) != 1)
            return -1;
        ssize_t k = recv(fd, p, n, 0);
        if (k <= 0) {
            if (k < 0 && errno == EINTR)
                continue;
            return -1;
        }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}
// One message during the handshake: its type (payload in buf, *n bytes), or -1
static int recv_msg(int fd, uint8_t *buf, uint32_t cap, uint32_t *n, int ms) {
    uint8_t h[5];
    if (recv_all(fd, h, 5, ms))
        return -1;
    *n = h[0] | (uint32_t)h[1] << 8 | (uint32_t)h[2] << 16 | (uint32_t)h[3] << 24;
    if (*n > cap || recv_all(fd, buf, *n, ms))
        return -1;
    return h[4];
}
static int tcp_connect(const char *ip, int port, int ms) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1)
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, (const struct sockaddr *)&a, sizeof a);
    if (r < 0 && errno == EINPROGRESS) {
        int e = 0;
        socklen_t el = sizeof e;
        r = wait_fd(fd, POLLOUT, ms) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el) == 0 && e == 0 ? 0 : -1;
    }
    if (r < 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, fl);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    struct timeval tv = {0, 400 * 1000};   // a write never holds the app's loop for long
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}
static int local_ip(struct in_addr *out) {   // (no packet is sent: this only asks which address would be used)
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    inet_pton(AF_INET, "10.255.255.255", &a.sin_addr);
    socklen_t al = sizeof a;
    int ok = !connect(fd, (struct sockaddr *)&a, sizeof a) && !getsockname(fd, (struct sockaddr *)&a, &al);
    close(fd);
    if (!ok || !a.sin_addr.s_addr)
        return -1;
    *out = a.sin_addr;
    return 0;
}

// ---- finding hosts
static int udp = -1;
static void ask_to(const char *ip, in_addr_t raw) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(FS_PORT);
    if (ip) {
        if (inet_pton(AF_INET, ip, &a.sin_addr) != 1)
            return;
    } else
        a.sin_addr.s_addr = raw;
    sendto(udp, FS_ASK, 8, 0, (struct sockaddr *)&a, sizeof a);
}
static void ask(void) {
    if (udp < 0) {
        udp = socket(AF_INET, SOCK_DGRAM, 0);
        if (udp < 0)
            return;
        int one = 1;
        setsockopt(udp, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    }
    ask_to("255.255.255.255", 0);
    struct in_addr me;
    if (!local_ip(&me))
        ask_to(NULL, me.s_addr | htonl(0xff));   // the usual home network: the last number is the broadcast
    pthread_mutex_lock(&mu);
    char ip[48];
    snprintf(ip, sizeof ip, "%s", have_token ? saved.ip : "");
    pthread_mutex_unlock(&mu);
    if (ip[0])
        ask_to(ip, 0);
#ifndef __PROSPERO__
    if (getenv("FSCAPE_PROBE"))   // (tests)
        ask_to(getenv("FSCAPE_PROBE"), 0);
#endif
}
static void hear(int ms) {
    if (udp < 0 || wait_fd(udp, POLLIN, ms) != 1)
        return;
    uint8_t b[96];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t n = recvfrom(udp, b, sizeof b - 1, 0, (struct sockaddr *)&from, &fl);
    if (n < 18 || memcmp(b, FS_ANS, 8))
        return;
    lk_host h;
    memset(&h, 0, sizeof h);
    inet_ntop(AF_INET, &from.sin_addr, h.ip, sizeof h.ip);
    h.port = b[8] | b[9] << 8;
    memcpy(h.id, b + 10, 8);
    size_t k = (size_t)n - 18;
    if (k > sizeof h.name - 1)
        k = sizeof h.name - 1;
    memcpy(h.name, b + 18, k);
    for (char *c = h.name; *c; c++)
        if ((unsigned char)*c < 32)
            *c = ' ';
    if (!h.name[0])
        snprintf(h.name, sizeof h.name, "PC");
    h.seen = lk_now();
    pthread_mutex_lock(&mu);
    int at = -1;
    for (int i = 0; i < n_found; i++)
        if (!memcmp(found[i].id, h.id, 8))
            at = i;
    if (at < 0 && n_found < MAX_FOUND)
        at = n_found++;
    if (at >= 0)
        found[at] = h;
    if (have_token && !memcmp(saved.id, h.id, 8) && (strcmp(saved.ip, h.ip) || saved.port != h.port)) {
        snprintf(saved.ip, sizeof saved.ip, "%s", h.ip);   // the paired PC has a new address
        saved.port = h.port;
        save_file();
    }
    pthread_mutex_unlock(&mu);
}
void lk_search(int on) {
    pthread_mutex_lock(&mu);
    searching = on;
    pthread_mutex_unlock(&mu);
}
int lk_found(lk_host *out, int max) {
    double now = lk_now();
    int n = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < n_found;) {
        if (now - found[i].seen > 4) {
            found[i] = found[--n_found];
            continue;
        }
        if (n < max)
            out[n++] = found[i];
        i++;
    }
    pthread_mutex_unlock(&mu);
    return n;
}

// ---- one connection
static void set_state(int state, int error) {
    pthread_mutex_lock(&mu);
    st.state = state;
    if (error >= 0)
        st.error = error;
    pthread_mutex_unlock(&mu);
}
static int handshake(int fd, const lk_host *h, const char *code) {   // 0, or an LK_E_*
    uint8_t m[96], in[128], key[32], ctx[48], want[32], nc[16];
    uint32_t n = 0;
    int pair = code && code[0];
    if (fs_random(nc, 16))
        return LK_E_REACH;
    if (pair) {
        char s[64];
        int k = snprintf(s, sizeof s, "%s%s", FS_PAIR_LABEL, code);
        fs_sha256(s, (size_t)k, key);
    } else
        memcpy(key, token, 32);
    m[0] = FS_VERSION;
    m[1] = pair ? FS_MODE_PAIR : FS_MODE_AUTH;
    memcpy(m + 2, devid, 16);
    memcpy(m + 18, nc, 16);
    size_t name_n = strlen(console_);
    memcpy(m + 34, console_, name_n);
    if (send_msg_fd(fd, FS_HELLO, m, (uint32_t)(34 + name_n)))
        return LK_E_REACH;
    int t = recv_msg(fd, in, sizeof in, &n, 5000);
    if (t == FS_NO && n >= 1 && in[0] == FS_NO_VERSION)
        return LK_E_VERSION;
    if (t != FS_CHAL || n < 16)
        return LK_E_REACH;
    memcpy(ctx, devid, 16);
    memcpy(ctx + 16, nc, 16);
    memcpy(ctx + 32, in, 16);
    fs_hmac(key, 32, "C", 1, ctx, 48, m);
    if (send_msg_fd(fd, FS_PROOF, m, 32))
        return LK_E_REACH;
    t = recv_msg(fd, in, sizeof in, &n, 8000);
    if (t == FS_NO && n >= 1)
        return in[0] == FS_NO_CODE ? LK_E_CODE : in[0] == FS_NO_CLOSED ? LK_E_CLOSED : in[0] == FS_NO_VERSION ? LK_E_VERSION : LK_E_UNKNOWN;
    if (t != FS_OK || n < (pair ? 64u : 32u))
        return LK_E_REACH;
    fs_hmac(key, 32, "S", 1, ctx, 48, want);
    if (!fs_equal(want, in, 32))
        return LK_E_HOST;
    if (pair) {
        uint8_t mask[32];
        fs_hmac(key, 32, "T", 1, ctx, 48, mask);
        pthread_mutex_lock(&mu);
        for (int i = 0; i < 32; i++)
            token[i] = in[32 + i] ^ mask[i];
        saved = *h;
        have_token = 1;
        save_file();
        pthread_mutex_unlock(&mu);
    }
    return 0;
}

static void on_frame(const uint8_t *p, uint32_t n) {
    if (n < 7)
        return;
    uint32_t number = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    unsigned seq = p[4] | p[5] << 8, count = p[6];
    uint8_t *pix[FS_TILES] = {0};
    uint32_t at = 7;
    int bad = count > FS_TILES;
    for (unsigned k = 0; k < count && !bad; k++) {
        if (at + 5 > n) { bad = 1; break; }
        unsigned i = p[at];
        uint32_t len = p[at + 1] | (uint32_t)p[at + 2] << 8 | (uint32_t)p[at + 3] << 16 | (uint32_t)p[at + 4] << 24;
        at += 5;
        if (i >= FS_TILES || len > n - at || pix[i]) { bad = 1; break; }
        int w, h;
        pix[i] = fs_jpeg(p + at, (int)len, &w, &h);
        if (!pix[i] || w != tiles[i].side || h != tiles[i].side)
            bad = 1;
        at += len;
    }
    if (!bad) {   // all of it at once: the app never sees half a picture
        pthread_mutex_lock(&surf_mu);
        for (int i = 0; i < FS_TILES; i++)
            if (pix[i])
                for (int y = 0; y < tiles[i].side; y++)
                    memcpy(surface + ((size_t)(tiles[i].y + y) * FS_W + (size_t)tiles[i].x) * 4, pix[i] + (size_t)y * (size_t)tiles[i].side * 4,
                           (size_t)tiles[i].side * 4);
        surf_gen++;
        surf_view = seq;
        pthread_mutex_unlock(&surf_mu);
        pthread_mutex_lock(&mu);
        st.frames++;
        pthread_mutex_unlock(&mu);
    } else
        L("link: a picture from the PC couldn't be read");
    for (int i = 0; i < FS_TILES; i++)
        if (pix[i])
            fs_jpeg_free(pix[i]);
    uint8_t a[4] = {(uint8_t)number, (uint8_t)(number >> 8), (uint8_t)(number >> 16), (uint8_t)(number >> 24)};
    send_msg(FS_ACK, a, 4);   // (also for one that couldn't be read: the PC keeps sending)
}

static void session(const lk_host *h, const char *code) {
    pthread_mutex_lock(&mu);
    st.state = LK_CONNECTING; st.error = 0; st.host = *h; st.frames = 0; st.rtt_ms = -1; st.win = FS_WIN_NONE; st.win_w = st.win_h = 0; st.title[0] = 0;
    int can = (code && code[0]) || have_token;
    pthread_mutex_unlock(&mu);
    if (!can) { set_state(LK_OFF, LK_E_UNKNOWN); return; }
    int fd = tcp_connect(h->ip, h->port, 4000);
    if (fd < 0) { L("link: no answer from %s", h->ip); set_state(LK_OFF, LK_E_REACH); return; }
    int e = handshake(fd, h, code);
    if (e) {
        L("link: %s refused (%d)", h->ip, e);
        close(fd);
        if (e == LK_E_UNKNOWN && !(code && code[0]))
            lk_forget();   // the PC lost the pairing: the code is needed again
        set_state(LK_OFF, e);
        return;
    }
    L("link: connected to %s (%s)", h->name, h->ip);
    pthread_mutex_lock(&surf_mu);
    memset(surface, 0, sizeof surface);
    surf_gen++;
    pthread_mutex_unlock(&surf_mu);
    pthread_mutex_lock(&send_mu);
    live_fd = fd;
    pthread_mutex_unlock(&send_mu);
    set_state(LK_ON, 0);

    uint8_t *rx = malloc(FS_MAX_FROM_HOST + 5);
    size_t have = 0;
    double heard = lk_now(), pinged = 0;
    int lost = !rx;
    while (!lost) {
        pthread_mutex_lock(&mu);
        int leave = want_disconnect || want_connect || quit;
        pthread_mutex_unlock(&mu);
        if (leave)
            break;
        double now = lk_now();
        if (now - pinged >= 1) {
            uint32_t ms = (uint32_t)(now * 1000);
            pinged = now;
            send_msg(FS_PING, &ms, 4);   // (both ends are little-endian machines)
        }
        if (now - heard > 6) { lost = 1; break; }
        int r = wait_fd(fd, POLLIN, 50);
        if (r < 0) { lost = 1; break; }
        if (!r)
            continue;
        ssize_t k = recv(fd, rx + have, FS_MAX_FROM_HOST + 5 - have, 0);
        if (k <= 0) {
            if (k < 0 && (errno == EINTR || errno == EAGAIN))
                continue;
            lost = 1;
            break;
        }
        have += (size_t)k;
        heard = lk_now();
        size_t at = 0;
        while (have - at >= 5) {
            uint32_t n = rx[at] | (uint32_t)rx[at + 1] << 8 | (uint32_t)rx[at + 2] << 16 | (uint32_t)rx[at + 3] << 24;
            if (n > FS_MAX_FROM_HOST) { lost = 1; break; }
            if (have - at - 5 < n)
                break;
            const uint8_t *p = rx + at + 5;
            int type = rx[at + 4];
            if (type == FS_FRAME)
                on_frame(p, n);
            else if (type == FS_INFO && n >= 5) {
                pthread_mutex_lock(&mu);
                st.win = p[0]; st.win_w = p[1] | p[2] << 8; st.win_h = p[3] | p[4] << 8;
                size_t tn = n - 5 < sizeof st.title - 1 ? n - 5 : sizeof st.title - 1;
                memcpy(st.title, p + 5, tn);
                st.title[tn] = 0;
                pthread_mutex_unlock(&mu);
            } else if (type == FS_PONG && n >= 4) {
                uint32_t then;
                memcpy(&then, p, 4);
                pthread_mutex_lock(&mu);
                st.rtt_ms = (int)((uint32_t)(lk_now() * 1000) - then);
                pthread_mutex_unlock(&mu);
            }
            at += 5 + n;
        }
        memmove(rx, rx + at, have - at);
        have -= at;
    }
    free(rx);
    pthread_mutex_lock(&send_mu);
    live_fd = -1;
    pthread_mutex_unlock(&send_mu);
    close(fd);
    L("link: %s", lost ? "the connection dropped" : "disconnected");
    set_state(LK_OFF, lost ? LK_E_LOST : 0);
}

static void *run(void *arg) {
    (void)arg;
    double asked = 0;
    for (;;) {
        pthread_mutex_lock(&mu);
        int stop = quit, go = want_connect, look = searching;
        lk_host h = target;
        char code[16];
        snprintf(code, sizeof code, "%s", target_code);
        want_connect = want_disconnect = 0;
        pthread_mutex_unlock(&mu);
        if (stop)
            break;
        if (go) {
            session(&h, code);
            continue;
        }
        if (look) {
            double now = lk_now();
            if (now - asked >= 1) {
                asked = now;
                ask();
            }
            hear(100);
        } else {
            struct timespec ts = {0, 50 * 1000 * 1000};
            nanosleep(&ts, NULL);
        }
    }
    return NULL;
}

void lk_init(const char *dir, const char *console_name, void (*log)(const char *fmt, ...)) {
    if (started)
        return;
    snprintf(dir_, sizeof dir_, "%s", dir);
    snprintf(console_, sizeof console_, "%s", console_name);
    if (log)
        logf_ = log;
    load_file();
    started = !pthread_create(&thread, NULL, run, NULL);
    if (!started)
        L("link: the thread did not start");
}
void lk_stop(void) {
    if (!started)
        return;
    pthread_mutex_lock(&mu);
    quit = 1;
    pthread_mutex_unlock(&mu);
    pthread_join(thread, NULL);
    if (udp >= 0)
        close(udp);
    udp = -1;
    started = 0;
    quit = 0;
}
void lk_connect(const lk_host *h, const char *code) {
    pthread_mutex_lock(&mu);
    target = *h;
    snprintf(target_code, sizeof target_code, "%s", code ? code : "");
    want_connect = 1;
    st.state = LK_CONNECTING;   // (so the app sees it at once)
    st.error = 0;
    st.host = *h;
    pthread_mutex_unlock(&mu);
}
void lk_disconnect(void) {
    pthread_mutex_lock(&mu);
    want_disconnect = 1;
    want_connect = 0;
    pthread_mutex_unlock(&mu);
}
void lk_get(lk_status *s) {
    pthread_mutex_lock(&mu);
    *s = st;
    pthread_mutex_unlock(&mu);
}

// ---- to the PC
static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, int v) { uint32_t u = (uint32_t)v; p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8); p[2] = (uint8_t)(u >> 16); p[3] = (uint8_t)(u >> 24); }
void lk_view(unsigned seq, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int sideways, int fps, int quality) {
    uint8_t m[29];
    put16(m, (int)seq);
    put32(m + 2, sx); put32(m + 6, sy); put32(m + 10, sw); put32(m + 14, sh);
    put16(m + 18, dx); put16(m + 20, dy); put16(m + 22, dw); put16(m + 24, dh);
    m[26] = (uint8_t)!!sideways; m[27] = (uint8_t)fps; m[28] = (uint8_t)quality;
    send_msg(FS_VIEW, m, sizeof m);
}
void lk_move(int x, int y) {
    uint8_t m[8];
    put32(m, x); put32(m + 4, y);
    send_msg(FS_MOVE, m, sizeof m);
}
void lk_button(int which, int down, int x, int y) {
    uint8_t m[10] = {(uint8_t)which, (uint8_t)!!down};
    put32(m + 2, x); put32(m + 6, y);
    send_msg(FS_BUTTON, m, sizeof m);
}
void lk_wheel(int notches, int x, int y) {
    uint8_t m[9] = {(uint8_t)(int8_t)notches};
    put32(m + 1, x); put32(m + 5, y);
    send_msg(FS_WHEEL, m, sizeof m);
}
void lk_key(int key, int down) {
    uint8_t m[2] = {(uint8_t)key, (uint8_t)!!down};
    send_msg(FS_KEY, m, sizeof m);
}
void lk_text(const char *utf8, int enter) {
    uint8_t m[1 + 512];
    size_t n = strlen(utf8);
    if (n > 512)
        n = 512;
    m[0] = (uint8_t)!!enter;
    memcpy(m + 1, utf8, n);
    send_msg(FS_TEXT, m, (uint32_t)(1 + n));
}
void lk_pause(int on) {
    uint8_t m = (uint8_t)!!on;
    send_msg(FS_PAUSE, &m, 1);
}

int lk_surface(uint8_t *rgbx, unsigned *gen, unsigned *view_seq) {
    pthread_mutex_lock(&surf_mu);
    int fresh = surf_gen != *gen;
    if (fresh) {
        memcpy(rgbx, surface, sizeof surface);
        *gen = surf_gen;
        *view_seq = surf_view;
    }
    pthread_mutex_unlock(&surf_mu);
    return fresh;
}
