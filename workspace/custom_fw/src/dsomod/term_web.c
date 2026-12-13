/* term_web.c - the web page's Terminal tab: one shell per open terminal, in a
 * process of its own (web.c forks it and passes on what the page sends).
 * docs/TERMINAL.md, docs/WEB_API.md
 *
 * The terminal itself is vt.c, here on the scope: the page gets finished rows
 * and only draws them. The answer to POST /api/term stays open and carries
 * one JSON object per line, each with only what changed:
 *
 *   {"id":"..."}             first: the session, for POST /api/term/in
 *   "s":[cols,rows]          the size, first and after a change
 *   "r":[[y,ROW],...]        rows that changed
 *   "h":[ROW,...]            rows that left the screen at the top, oldest first
 *   "c":[x,y,visible]        the cursor
 *   "k":0|1                  cursor keys send their application codes
 *   "t":"TITLE"  "b":1       a new window title; the bell
 *   "x":STATUS               the shell ended (-1: not by itself); the last line
 *
 * ROW is [text, style, text, style, ...]; style = VA_* | fg << 9 | bg << 17.
 */
#include "dsomod.h"
#include "term.h"
#include "vt.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>

#define HISTORY   200            /* lines kept between two answers; the page has its own history */
#define QUIET_MS  8              /* no more output for this long: send */
#define FRAME_MS  40             /* output without a pause: send this often */
#ifndef TERM_IDLE_MS
#define TERM_IDLE_MS 150000      /* the page says it is still there every 25 s (a hidden one every minute) */
#endif

typedef struct { char *b; size_t n, cap; int bad; } out_t;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void add(out_t *o, const char *p, size_t n)
{
    if (o->n + n > o->cap) {
        size_t cap = o->cap ? o->cap : 4096;
        while (cap < o->n + n) cap *= 2;
        char *b = realloc(o->b, cap);
        if (!b) { o->bad = 1; return; }
        o->b = b; o->cap = cap;
    }
    memcpy(o->b + o->n, p, n);
    o->n += n;
}
static void adds(out_t *o, const char *s) { add(o, s, strlen(s)); }
static void addf(out_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void addf(out_t *o, const char *fmt, ...)
{
    char b[64];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) add(o, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}

static void add_char(out_t *o, unsigned c)        /* inside a JSON string */
{
    char u[4];
    if (c == '"' || c == '\\') { char e[2] = { '\\', (char)c }; add(o, e, 2); return; }
    add(o, u, (size_t)vt_utf8(u, c < 0x20 ? ' ' : c));
}

static unsigned style(const vtcell_t *c)
{
    return c->at | (c->at & VA_FG ? (unsigned)c->fg << 9 : 0) | (c->at & VA_BG ? (unsigned)c->bg << 17 : 0);
}

static void add_row(out_t *o, const vtcell_t *r, int w)
{
    while (w && (r[w - 1].ch == 0 || r[w - 1].ch == ' ') && !style(&r[w - 1])) w--;
    adds(o, "[");
    for (int i = 0; i < w; ) {
        unsigned s = style(&r[i]);
        adds(o, i ? ",\"" : "\"");
        for (; i < w && style(&r[i]) == s; i++) add_char(o, r[i].ch);
        addf(o, "\",%u", s);
    }
    adds(o, "]");
}

/* one line of the answer: what changed since the last one */
typedef struct { uint32_t hist; int x, y, show, app, sized; } sent_t;

static void frame(out_t *o, vt_t *v, sent_t *s)
{
    o->n = 0;
    adds(o, "{");
    if (!s->sized) addf(o, "\"s\":[%d,%d],", v->w, v->h);
    uint32_t k = v->htotal - s->hist;
    if (k) {
        if (k > (uint32_t)v->hlen) k = (uint32_t)v->hlen;
        adds(o, "\"h\":[");
        for (int i = -(int)k; i < 0; i++) { if (i != -(int)k) adds(o, ","); add_row(o, vt_row(v, i), v->w); }
        adds(o, "],");
        s->hist = v->htotal;
    }
    int any = 0;
    for (int y = 0; y < v->h; y++) {
        if (!v->dirty[y]) continue;
        adds(o, any ? "," : "\"r\":[");
        any = 1;
        addf(o, "[%d,", y);
        add_row(o, vt_row(v, y), v->w);
        adds(o, "]");
        v->dirty[y] = 0;
    }
    if (any) adds(o, "],");
    if (v->title_new) {
        adds(o, "\"t\":\"");
        const unsigned char *p = (const unsigned char *)v->title;
        for (; *p; p++) {
            if (*p < 0x20 || *p == 0x7f) continue;
            if (*p == '"' || *p == '\\') adds(o, "\\");
            add(o, (const char *)p, 1);
        }
        adds(o, "\",");
        v->title_new = 0;
    }
    if (v->bell) { adds(o, "\"b\":1,"); v->bell = 0; }
    if (!s->sized || s->app != v->appkeys) addf(o, "\"k\":%d,", s->app = v->appkeys);
    addf(o, "\"c\":[%d,%d,%d]}\n", v->x, v->y, v->show);
    s->sized = 1;
}

static int send_all(int fd, const char *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}

void term_web(int net, int ctl, int cols, int rows, const char *id)
{
    static vt_t v;
    static char q[65536], b[16385 + 1];           /* typed, not taken yet; one message or read */
    size_t qn = 0;
    out_t o = { 0 };
    sent_t s = { 0 };
    char err[160] = "";
    pid_t pid = 0;
    int pty = -1, one = 1, status = -1;
    struct timeval tv = { 20, 0 };                /* a browser that stopped reading */
    fcntl(net, F_SETFL, fcntl(net, F_GETFL) & ~O_NONBLOCK);
    setsockopt(net, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(net, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    addf(&o, "HTTP/1.1 200 OK\r\n");
    adds(&o, "Content-Type: application/x-ndjson; charset=utf-8\r\nCache-Control: no-store\r\n"
             "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n");
    addf(&o, "{\"id\":\"%.32s\"}\n", id);
    if (send_all(net, o.b, o.n)) _exit(1);
    if (vt_init(&v, cols, rows, HISTORY)) snprintf(err, sizeof err, "not enough memory");
    else pty = pty_spawn(v.w, v.h, "web", &pid, err, sizeof err);
    if (pty < 0) {
        if (v.w) { vt_write(&v, "No shell: ", 10); vt_write(&v, err, strlen(err)); frame(&o, &v, &s); }
        if (v.w) send_all(net, o.b, o.n);
        send_all(net, "{\"x\":-1}\n", 9);
        _exit(1);
    }
    fcntl(pty, F_SETFL, O_NONBLOCK);
    klog("web: terminal opened");

    long long heard = now_ms(), first = 1, last = 0;   /* first: when the oldest unsent output came */
    int ended = 0;
    while (!ended) {
        struct pollfd pf[3] = { { pty, (short)(POLLIN | (qn ? POLLOUT : 0)), 0 }, { net, POLLIN, 0 }, { ctl, POLLIN, 0 } };
        long long now = now_ms();
        int wait = TERM_IDLE_MS / 10;
        if (first) {                              /* something to send */
            long long due = last + QUIET_MS < first + FRAME_MS ? last + QUIET_MS : first + FRAME_MS;
            wait = due > now ? (int)(due - now) : 0;
        }
        int r = poll(pf, 3, wait);
        if (r < 0 && errno != EINTR) break;
        now = now_ms();
        if (r > 0 && pf[1].revents) {             /* the page is gone (it sends nothing here) */
            ssize_t k = read(net, b, sizeof b);
            if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) break;
        }
        if (r > 0 && pf[2].revents) {
            ssize_t k = recv(ctl, b, sizeof b - 1, MSG_DONTWAIT);
            if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) break;
            if (k > 0) {
                heard = now;
                b[k] = 0;
                if (b[0] == 'i') {
                    size_t n = (size_t)k - 1;
                    if (n > sizeof q - qn) n = sizeof q - qn;
                    memcpy(q + qn, b + 1, n);
                    qn += n;
                } else if (b[0] == 'r') {
                    int c = 0, l = 0;
                    if (sscanf(b + 1, "%d %d", &c, &l) == 2 && c > 0 && l > 0 && (c != v.w || l != v.h) && !vt_resize(&v, c, l)) {
                        pty_size(pty, v.w, v.h);
                        s.sized = 0;
                        if (!first) first = now;
                    }
                }
            }
        }
        if (qn) {
            ssize_t w = write(pty, q, qn);
            if (w > 0) { memmove(q, q + w, qn - (size_t)w); qn -= (size_t)w; }
        }
        if (r > 0 && pf[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t k = read(pty, b, sizeof b);
            if (k > 0) {
                vt_write(&v, b, (size_t)k);
                if (!first) first = now;
                last = now;
                if (v.nrep) { if (write(pty, v.rep, (size_t)v.nrep) < 0) {} v.nrep = 0; }
            } else if (k == 0 || (errno != EAGAIN && errno != EINTR)) ended = 1;
        }
        if (first && (ended || now >= last + QUIET_MS || now >= first + FRAME_MS)) {
            frame(&o, &v, &s);
            if (o.bad || send_all(net, o.b, o.n)) break;
            first = 0;
        }
        if (now - heard > TERM_IDLE_MS) break;
    }
    status = pty_end(pty, pid);
    if (!ended) status = -1;
    o.n = 0;
    addf(&o, "{\"x\":%d}\n", status);
    send_all(net, o.b, o.n);
    shutdown(net, SHUT_WR);
    klog("web: terminal closed");
    _exit(0);
}
