/* web.c - the scope in a browser: live screen, front panel, display colours.
 *
 *   dsomod web [-p PORT] [-s SCPI_PORT] [-t HTTPS_PORT [-r]] [-x] [-P PIDFILE]
 *   dsomod web --cert [--new]
 *
 * Started by dsomod-net (mod 70-network) once the scope has an address, so it
 * only runs with the network kernel. One process, poll() loop, no threads;
 * SCPI requests (they wait for phoenix, up to seconds) are answered by a
 * child process that takes the connection over, so the screen keeps going.
 *
 * Screen: /dev/fb0 as run-length coded RGB565, only when it changed.
 * Keys:   written to the front panel's evdev node like the panel driver
 *         reports them (1 press / 0 release); phoenix, the dsomod menu and the
 *         hotkey watcher all read them from there. Knob detents are sent as a
 *         press + release. Queued keys wait for each other (KNOB_GAP_MS,
 *         KEY_GAP_MS); pkey.c in nograb.so keeps phoenix from losing any.
 * SCPI:   POST /api/scpi (c=COMMAND: the raw answer) and /api/scpi/batch
 *         (text, one command per line: JSON {"a":[answer|null,...]}) run
 *         commands in phoenix's own SCPI parser through nograb.so (pscpi.c,
 *         scpi.c), the same as over USB. Factory commands (PRIVate:..., the
 *         generator's DDS:CAL:...) are refused. GET /api/meas?m=M1,M2:
 *         automatic measurements at once (pscpi.c "#MEAS"); Mn = hex mask of
 *         the items wanted for CHn (bit = index in phoenix's ITEM? names),
 *         switched on in phoenix if needed. JSON {"state":S,"ch":[CH1, CH2,
 *         CH3, CH4, Math]}, each null or 32 values (null: not computed / no
 *         value). S 1 = values, 0 = measurements off, 2 = no frame yet or
 *         items just switched on, -1 = not this phoenix.
 * Wave:   GET /api/wave: the record in phoenix's memory as one binary answer
 *         ("DSOW", see api_wave and docs/WEB_API.md), whole or as a min/max
 *         overview; ?fmt=raw is phoenix's own Quick Fetch file. Read the way
 *         Quick Fetch reads it (wave.c), so it pauses the acquisition for a
 *         moment; reads are at least 500 ms apart. The Analyzer tab uses it.
 * Arb:    GET /api/arb (the slots, the shapes; ?slot=N a slot's samples;
 *         ?shape=/?expr= a wave made as the menu makes it) and POST /api/arb
 *         (a wave from the page's Arb tab into ARBn; arb.c writes it).
 * Logic:  GET /api/la (the FX2 analyzers, rates) and POST /api/la (one
 *         capture with la.c, sent as runs; the page's Logic tab).
 * Menu:   GET /api/menu (dsomod's and the plugins' items in phoenix's menus)
 *         and POST /api/menu (runs one), both in a child: the page's Screens.
 * Spectrum: GET /api/spec (spec_json: settings, keys, last results), POST
 *         /api/spec (key=KEY&value=VALUE: spec_post, in a child: it may start
 *         the job), GET /api/spec/trace (the job's trace file, "DSPT").
 * SDR:    GET /api/sdr, GET /api/sdr/audio?n=N, POST /api/sdr (the receiver,
 *         sdr_job.c).
 * DAB:    GET /api/dab, POST /api/dab (the digital radio stations, dab_job.c)
 * screen saver: GET /api/saver, POST /api/saver (saver.c)
 * TV:     GET /api/tv, GET /api/tv/audio?n=N, GET /api/tv/frame, POST /api/tv
 *         (the analog TV, tv_job.c)
 * Camera: GET /api/cam, GET /api/cam/picture, POST /api/cam (the USB camera's
 *         screen, cam_job.c).
 * Terminal: -x: POST /api/term (cols=C&rows=R) starts a root shell; its
 *         answer stays open and carries the screen (term_web.c, a child
 *         process; at most MAX_TERM). POST /api/term/in?id=ID sends what was
 *         typed (the body), &size=CxR the new size, nothing: still there.
 *         dsomod-net gives -x when SSH with a password is on (WEB_TERMINAL).
 * SCPI over TCP: port 5025 (-s, 0 = off), the raw socket protocol of LAN
 *         instruments (VISA "TCPIP::<ip>::5025::SOCKET"): commands end in
 *         '\n', every non-empty answer is sent back followed by '\n'. An
 *         optional password (scpi.c, :SYSTem:PASSword); factory commands are
 *         swapped for an undefined header (error -113 in :SYSTem:ERRor?, no
 *         answer). One child process per connection (at most 8), killed with
 *         the server.
 * HTTPS:  -t PORT (0 = off, the default): the same page and API over TLS
 *         (web_tls.c, BearSSL). Accepted here like port 80; the encryption
 *         runs in one TLS process, which gets each connection's socket and
 *         one end of a socket pair; the other end is the client here (with
 *         the browser's address). -r: requests on port 80 from other hosts
 *         are sent to https:// instead (301/308). dsomod web --cert shows the
 *         certificate's SHA-256 (--new: make a new self-signed one).
 * Access: NET_ALLOW (netacl.c): a connection from an address that is not
 *         on the list is closed right after accept(), on port 80, 5025 and
 *         the HTTPS port (before any TLS byte).
 * Auth:   HTTP Basic, user "admin", the password in /etc/dsomod/web_password
 *         (shown in the menu's Network screen; SSH user "admin" has the same
 *         one, see passwd.c). POSTs also need the header "X-DSO: 1", which a
 *         page on another site cannot send. While the password is still the
 *         default "admin", only the page, /api/status and POST /api/password
 *         (pw=NEW) answer: the page asks for a new password first. The file
 *         is read again when it changes (dsomod password, a USB import).
 */
#include "dsomod.h"
#include "phwl.h"
#include "dark.h"
#include "cam.h"
#include "clock.h"
#include "menud.h"
#include "spec_shm.h"
#include "term.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "web_html.h"                 /* WEB_HTML: web_index.html */
#include "web_aac.h"                  /* WEB_AAC: ../faad2/aac.wasm.gz */
#include "web_tls.h"

#define NET_STATUS        "/tmp/dsomod-net/status"
#define MAX_CLIENTS 8
#define MAX_KIDS    8                 /* SCPI children at once (they queue in pscpi) */
#define MAX_SCPI_TCP 8                /* port 5025 connections */
#define SCPI_TCP_LINE 4096
#define MAX_TERM 2                    /* Terminal tabs at once, each with a shell */
#define REQ_MAX     16384             /* a request, headers and body (an Arb slot: 11 KB) */
#define IDLE_MS     30000
#define KNOB_GAP_MS 60                /* between a knob's steps: phoenix gets them all (pkey.c) */
#define KEY_GAP_MS  120               /* after a key's release */
#define KEY_DOWN_MS 60

/* ------------------------------------------------------------ front panel */
/* names as in emu/suniv/README.md; evdev code = index + 1 */
static const char *const KEYS[] = {
    "menu", "f1", "f2", "f3", "f4", "f5", "page", "trigger", "save", "acquire",
    "display", "horizontal", "decode", "utility", "ch1", "ch2", "math", "measure",
    "auto", "single", "run", "force", "wavegen", "cursor", "key25", "help", "usb",
    "default",
    "ch1pos.push", "ch2pos.push", "hpos.push", "level.push", "multi.push",
    "ch1scale.push", "ch2scale.push", "tbase.push",
    "ch1pos+", "ch1pos-", "ch2pos+", "ch2pos-", "hpos+", "hpos-", "level+", "level-",
    "multi+", "multi-", "ch1scale+", "ch1scale-", "ch2scale+", "ch2scale-", "tbase+", "tbase-",
};
#define N_KEYS ((int)(sizeof KEYS / sizeof KEYS[0]))

int panel_key_code(const char *name)
{
    for (int i = 0; i < N_KEYS; i++) if (!strcmp(KEYS[i], name)) return i + 1;
    return -1;
}

typedef struct { long long due; uint16_t code; uint8_t value; } kev_t;
#define KQ 256
static kev_t g_kq[KQ];
static int g_kq_head, g_kq_n;
static long long g_kq_tail;           /* when the last queued event is sent */
static int g_kbd = -1;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int kbd_open(void)
{
    if (g_kbd >= 0) return g_kbd;
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300], name[64] = "";
        snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (!strcmp(name, PANEL_NAME)) { g_kbd = fd; break; }
        close(fd);
    }
    if (d) closedir(d);
    return g_kbd;
}

static void kbd_send(int code, int value)
{
    if (kbd_open() < 0) return;
    struct input_event ev[3];                  /* the mark: a display that is off stays off (dark.h) */
    memset(ev, 0, sizeof ev);
    ev[0].type = EV_SYN; ev[0].code = SYN_CONFIG; ev[0].value = DARK_MARK;
    ev[1].type = EV_KEY; ev[1].code = code; ev[1].value = value;
    ev[2].type = EV_SYN; ev[2].code = SYN_REPORT;
    if (write(g_kbd, ev, sizeof ev) < 0) { close(g_kbd); g_kbd = -1; }
}

static int kq_push(long long due, int code, int value)
{
    if (g_kq_n >= KQ) return -1;
    kev_t *k = &g_kq[(g_kq_head + g_kq_n++) % KQ];
    k->due = due; k->code = code; k->value = value;
    if (due > g_kq_tail) g_kq_tail = due;
    return 0;
}

/* queue n presses of a key (knobs: n detents); hold_ms keeps a button down */
static int key_queue(int code, int n, int hold_ms)
{
    int knob = code >= PANEL_KNOB_FIRST;
    long long t = now_ms();
    int gap = knob ? KNOB_GAP_MS : KEY_GAP_MS;
    if (g_kq_n && g_kq_tail + gap > t) t = g_kq_tail + gap;
    if (g_kq_n + 2 * n > KQ) return -1;
    for (int i = 0; i < n; i++) {
        kq_push(t, code, 1);
        kq_push(t + (hold_ms > 0 ? hold_ms : knob ? 20 : KEY_DOWN_MS), code, 0);
        t = g_kq_tail + gap;
    }
    return 0;
}

/* one press of a front panel key, now, from another process (seg.c);
 * 0 ok */
int panel_press(const char *name)
{
    int code = panel_key_code(name);
    if (code < 0 || kbd_open() < 0) return -1;
    kbd_send(code, 1);
    struct timespec t = { 0, KEY_DOWN_MS * 1000000L };
    nanosleep(&t, NULL);
    kbd_send(code, 0);
    return g_kbd >= 0 ? 0 : -1;
}

/* send what is due; returns ms until the next event (-1: none) */
static int kq_run(void)
{
    long long t = now_ms();
    while (g_kq_n && g_kq[g_kq_head].due <= t) {
        kbd_send(g_kq[g_kq_head].code, g_kq[g_kq_head].value);
        g_kq_head = (g_kq_head + 1) % KQ; g_kq_n--;
    }
    if (!g_kq_n) return -1;
    long long d = g_kq[g_kq_head].due - t;
    return d > 1000 ? 1000 : (int)d;
}

/* ----------------------------------------------------------------- screen */
static int g_fb = -1;
static uint8_t *g_fbmem;
static size_t g_fblen;
static uint8_t *g_rle;                /* worst case: 4 bytes per pixel + header */
static size_t g_rlecap;

/* phoenix's traces may lie in a layer of the display engine, not in the
 * framebuffer (phwl.c): a copy of its picture, for one look at the screen.
 * Packing the screen takes longer than phoenix needs until it draws into the
 * same picture again (3 pictures, 50 ms), so the copy is made first, and once
 * more when phoenix was faster. */
static hwl_info_t *g_lay;
static uint8_t *g_laypx;
static void layer_close(void)
{
    free(g_laypx); free(g_lay);
    g_laypx = NULL; g_lay = NULL;
}

/* 1 = a whole copy, 0 = phoenix drew into the picture meanwhile, -1 = no layer */
static int layer_copy(int fd, int mem)
{
    hwl_info_t *l = g_lay;
    if (pread(fd, l, sizeof *l, 0) != (ssize_t)sizeof *l || l->magic != HWL_MAGIC || !l->on || kill((pid_t)l->pid, 0) || l->x < 0 || l->y < 0 ||
        l->w <= 0 || l->h <= 0 || l->x + l->w > 800 || l->y + l->h > 480 || l->pitch < l->w || l->pitch > 1024 || l->nwin < 0 || l->nwin > 2) return -1;
    size_t n = (size_t)l->pitch * l->h;
    free(g_laypx);
    if (!(g_laypx = malloc(n))) return -1;
    void *p = mmap(NULL, n, PROT_READ, MAP_SHARED, mem, (off_t)l->phys);
    if (p == MAP_FAILED) return -1;
    for (int y = 0; y < l->h; y += 8)
        if (l->mask[y >> 3]) memcpy(g_laypx + y * l->pitch, (const uint8_t *)p + y * l->pitch, (size_t)(l->h - y < 8 ? l->h - y : 8) * l->pitch);
    munmap(p, n);
    uint32_t begun;
    return pread(fd, &begun, sizeof begun, offsetof(hwl_info_t, begun)) != (ssize_t)sizeof begun || begun - l->mine < l->pics;
}

static void layer_open(void)
{
    int fd = open(HWL_FILE, O_RDONLY | O_CLOEXEC), mem = fd < 0 ? -1 : open("/dev/mem", O_RDONLY | O_SYNC | O_CLOEXEC), r = -1;
    if (mem >= 0 && (g_lay = calloc(1, sizeof *g_lay)))
        for (int i = 0; i < 6 && (r = layer_copy(fd, mem)) == 0; i++) {}
    if (mem >= 0) close(mem);
    if (fd >= 0) close(fd);
    if (r < 0) layer_close();
}

static void layer_row(uint16_t *lcd, int y)
{
    static uint32_t row[1024 / 4];
    const hwl_info_t *l = g_lay;
    int ly = y - l->y;
    if (ly < 0 || ly >= l->h || !l->mask[ly >> 3]) return;
    memcpy(row, g_laypx + ly * l->pitch, (size_t)l->w);
    for (int k = 0; k < l->nwin; k++) {
        const int *q = l->win[k];
        int a = q[0] - l->x, b = a + q[2];
        if (y < q[1] || y >= q[1] + q[3]) continue;
        if (a < 0) a = 0;
        if (b > l->w) b = l->w;
        if (a < b) memset((uint8_t *)row + a, 0, (size_t)(b - a));
    }
    hwl_row(lcd + l->x, (const uint8_t *)row, l->w, l->pal);
}

/* "<w u16><h u16><hash u32>" then runs of "<count u16><RGB565 u16>", little endian */
static int screen_rle(uint32_t *hash_out, size_t *len_out)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (g_fb < 0) {
        g_fb = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
        if (g_fb < 0) return -1;
        if (ioctl(g_fb, FBIOGET_FSCREENINFO, &f) || ioctl(g_fb, FBIOGET_VSCREENINFO, &v)) goto fail;
        g_fblen = (size_t)f.line_length * v.yres_virtual;
        g_fbmem = mmap(NULL, g_fblen, PROT_READ, MAP_SHARED, g_fb, 0);
        if (g_fbmem == MAP_FAILED) { g_fbmem = NULL; goto fail; }
    }
    if (ioctl(g_fb, FBIOGET_FSCREENINFO, &f) || ioctl(g_fb, FBIOGET_VSCREENINFO, &v)) return -1;
    int w = v.xres, h = v.yres, bpp = v.bits_per_pixel, stride = f.line_length;
    if ((bpp != 16 && bpp != 32) || w <= 0 || h <= 0 || w > 2048 || h > 2048 ||
        (size_t)stride * (v.yoffset + h) > g_fblen) return -1;
    size_t need = 8 + (size_t)w * h * 4;
    if (need > g_rlecap) {
        free(g_rle); g_rle = malloc(need); g_rlecap = g_rle ? need : 0;
        if (!g_rle) return -1;
    }
    uint8_t *o = g_rle + 8;
    uint32_t hash = 2166136261u;
    /* send what the panel shows: it swaps red and blue (panel_rb_swap) */
    int sw = panel_rb_swap();
    if (bpp == 16 && w == 800 && h == 480) layer_open();
    uint16_t cur = 0; uint32_t run = 0;
    for (int y = 0; y < h; y++) {
        /* a copy of the row: the framebuffer may be uncached memory, which
         * memcpy reads in bursts */
        static union { uint32_t l[2048 + 4]; uint16_t s[4096 + 8]; } row;
        memcpy(&row, g_fbmem + (size_t)(v.yoffset + y) * stride + (size_t)v.xoffset * (bpp / 8),
               (size_t)w * (bpp / 8));
        if (g_laypx) layer_row(row.s, y);
        for (int x = 0; x < w; ) {
            uint16_t p;
            int x0 = x;
            if (bpp == 16) {
                p = row.s[x];
                row.s[w] = (uint16_t)~p;             /* ends the run */
                if (!(++x & 1) || row.s[x++] == p) {
                    for (uint32_t q = p | (uint32_t)p << 16; row.l[x / 2] == q; ) x += 2;
                    if (row.s[x] == p) x++;
                } else x--;
                if (sw) p = (uint16_t)((p & 0x1f) << 11 | (p & 0x07e0) | p >> 11);
            } else {                                 /* XRGB8888 little endian: B G R X */
                const uint32_t q = row.l[x];
                row.l[w] = ~q;                       /* ends the run */
                for (x++; !((row.l[x] ^ q) | (row.l[x + 1] ^ q)); x += 2) {}
                if (row.l[x] == q) x++;
                uint32_t hi = q >> (sw ? 0 : 16), lo = q >> (sw ? 16 : 0);
                p = (uint16_t)((hi & 0xf8) << 8 | (q >> 5 & 0x07e0) | (lo & 0xf8) >> 3);
            }
            for (uint32_t n = (uint32_t)(x - x0); n; ) {
                if (p == cur && run && run < 0xffff) {
                    uint32_t k = 0xffff - run < n ? 0xffff - run : n;
                    run += k; n -= k;
                    continue;
                }
                if (run) {
                    o[0] = run; o[1] = run >> 8; o[2] = cur; o[3] = cur >> 8; o += 4;
                    hash = (hash ^ (run << 16 | cur)) * 16777619u;
                }
                cur = p; run = 1; n--;
            }
        }
    }
    if (run) {
        o[0] = run; o[1] = run >> 8; o[2] = cur; o[3] = cur >> 8; o += 4;
        hash = (hash ^ (run << 16 | cur)) * 16777619u;
    }
    layer_close();
    g_rle[0] = w; g_rle[1] = w >> 8; g_rle[2] = h; g_rle[3] = h >> 8;
    for (int i = 0; i < 4; i++) g_rle[4 + i] = hash >> (8 * i);
    *hash_out = hash;
    *len_out = o - g_rle;
    return 0;
fail:
    close(g_fb); g_fb = -1;
    return -1;
}

/* -------------------------------------------- gzip (one fixed-Huffman block)
 * Greedy LZ77 with a one-entry hash table: about level 1 of zlib, which makes
 * the run-length frames 10..40 times smaller (8..15 KB a frame). */
static uint32_t g_crc[256];
static uint32_t crc32_buf(const uint8_t *p, size_t n)
{
    if (!g_crc[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            g_crc[i] = c;
        }
    uint32_t c = ~0u;
    while (n--) c = g_crc[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

typedef struct { uint8_t *o; size_t n; uint32_t bits; int nb; } bw_t;
static void bw_put(bw_t *b, uint32_t v, int n)              /* LSB first */
{
    b->bits |= v << b->nb; b->nb += n;
    while (b->nb >= 8) { b->o[b->n++] = (uint8_t)b->bits; b->bits >>= 8; b->nb -= 8; }
}
static void bw_code(bw_t *b, uint32_t code, int n)          /* Huffman codes: MSB first */
{
    uint32_t r = 0;
    for (int i = 0; i < n; i++) r = r << 1 | (code >> i & 1);
    bw_put(b, r, n);
}
static void put_sym(bw_t *b, int v)
{
    if (v < 144) bw_code(b, 0x30 + v, 8);
    else if (v < 256) bw_code(b, 0x190 + v - 144, 9);
    else if (v < 280) bw_code(b, v - 256, 7);
    else bw_code(b, 0xc0 + v - 280, 8);
}
static const uint16_t LBASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t LEXT[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t DBASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t DEXT[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
    9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

#define HBITS 14
static uint32_t g_head[1 << HBITS];
static uint32_t hash3(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16 | p[1] << 8 | p[2]) * 2654435761u >> (32 - HBITS);
}

/* out needs n * 9 / 8 + 64 bytes */
static size_t gzip_buf(const uint8_t *in, size_t n, uint8_t *out)
{
    static const uint8_t hdr[10] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3 };
    memcpy(out, hdr, sizeof hdr);
    bw_t b = { out, sizeof hdr, 0, 0 };
    bw_put(&b, 1, 1);                          /* last block */
    bw_put(&b, 1, 2);                          /* fixed Huffman codes */
    memset(g_head, 0xff, sizeof g_head);
    for (size_t i = 0; i < n; ) {
        size_t len = 0, dist = 0;
        if (i + 3 <= n) {
            uint32_t h = hash3(in + i), cand = g_head[h];
            g_head[h] = (uint32_t)i;
            if (cand != 0xffffffffu && i - cand <= 32768) {
                size_t max = n - i < 258 ? n - i : 258;
                while (len < max && in[i + len] == in[cand + len]) len++;
                if (len < 3) len = 0; else dist = i - cand;
            }
        }
        if (!len) { put_sym(&b, in[i++]); continue; }
        int l = 28, d = 29;
        while (LBASE[l] > len) l--;
        while (DBASE[d] > dist) d--;
        put_sym(&b, 257 + l);
        if (LEXT[l]) bw_put(&b, (uint32_t)(len - LBASE[l]), LEXT[l]);
        bw_code(&b, d, 5);
        if (DEXT[d]) bw_put(&b, (uint32_t)(dist - DBASE[d]), DEXT[d]);
        for (size_t k = i + 1; k < i + len && k < i + 4 && k + 3 <= n; k++) g_head[hash3(in + k)] = (uint32_t)k;
        i += len;
    }
    put_sym(&b, 256);
    if (b.nb) bw_put(&b, 0, 8 - b.nb);
    uint32_t crc = crc32_buf(in, n);
    for (int i = 0; i < 4; i++) out[b.n++] = (uint8_t)(crc >> (8 * i));
    for (int i = 0; i < 4; i++) out[b.n++] = (uint8_t)(n >> (8 * i));
    return b.n;
}

/* ----------------------------------------------------------------- clients */
typedef struct {
    int fd;
    uint32_t ip;
    char in[REQ_MAX + 1];
    int inlen;
    char *out;
    size_t outlen, outpos, outcap;
    int keep;
    int handed, slot;                 /* a child process answers: just close; which one of g_kid[] */
    int tls;                          /* came in over HTTPS (through the TLS process) */
    long long last;
    int paced;                        /* the receiver runs: a little at a time, */
    long long next;                   /* and the next bit not before this */
} client_t;

static client_t g_cl[MAX_CLIENTS];
static char g_password[64];
static int g_default;                 /* g_password is WEB_DEFAULT_PASSWORD */
static int g_ls = -1, g_sls = -1;     /* HTTP, SCPI TCP listeners */
static pid_t g_kid[MAX_KIDS];
static unsigned char g_kid_live[MAX_KIDS];  /* it sends until the page closes (DAB's sound) */
static pid_t g_tkid[MAX_SCPI_TCP];
static struct { pid_t pid; int ctl; char id[17]; } g_term[MAX_TERM];   /* term_web.c */
static int g_term_on;                 /* -x */
static int g_sport;                   /* SCPI TCP port listening, 0 = none */
static int g_tls_ls = -1, g_tls_ctl = -1;   /* HTTPS listener, the TLS process's hand-over socket */
static int g_tport, g_redirect;       /* HTTPS port (0 = off); -r: port 80 sends browsers there */
static pid_t g_tls_pid;
static long long g_tls_next;          /* when to start the TLS process again */
static void client_close(client_t *c);

static int out_put(client_t *c, const void *p, size_t n)
{
    if (c->outlen + n > c->outcap) {
        size_t cap = c->outcap ? c->outcap : 4096;
        while (cap < c->outlen + n) cap *= 2;
        char *b = realloc(c->out, cap);
        if (!b) return -1;
        c->out = b; c->outcap = cap;
    }
    memcpy(c->out + c->outlen, p, n);
    c->outlen += n;
    return 0;
}

static void out_printf(client_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out_printf(client_t *c, const char *fmt, ...)
{
    char b[1024];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    if (n > 0) out_put(c, b, n);
}

static void reply(client_t *c, int code, const char *status, const char *type,
                  const void *body, size_t len, const char *extra)
{
    out_printf(c, "HTTP/1.1 %d %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                  "X-Content-Type-Options: nosniff\r\n%s%s%s%s%s\r\n",
               code, status, len, type ? "Content-Type: " : "", type ? type : "",
               type ? "\r\n" : "", extra ? extra : "", c->keep ? "" : "Connection: close\r\n");
    if (len) out_put(c, body, len);
}

static void reply_text(client_t *c, int code, const char *status, const char *msg)
{
    reply(c, code, status, "text/plain; charset=utf-8", msg, strlen(msg), NULL);
}

/* JSON string body built in a growing buffer */
typedef struct { char *b; size_t n, cap; } sbuf_t;
static void sb_add(sbuf_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sb_add(sbuf_t *s, const char *fmt, ...)
{
    for (;;) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(s->b ? s->b + s->n : NULL, s->b ? s->cap - s->n : 0, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if (s->b && s->n + n < s->cap) { s->n += n; return; }
        size_t cap = s->cap ? s->cap * 2 : 1024;
        while (cap <= s->n + n) cap *= 2;
        char *b = realloc(s->b, cap);
        if (!b) return;
        s->b = b; s->cap = cap;
    }
}
static void sb_str(sbuf_t *s, const char *v)       /* JSON string literal */
{
    sb_add(s, "\"");
    for (const unsigned char *p = (const unsigned char *)v; *p; p++) {
        if (*p == '"' || *p == '\\') sb_add(s, "\\%c", *p);
        else if (*p < 0x20) sb_add(s, "\\u%04x", *p);
        else sb_add(s, "%c", *p);
    }
    sb_add(s, "\"");
}
static void reply_json(client_t *c, sbuf_t *s)
{
    reply(c, 200, "OK", "application/json", s->b ? s->b : "{}", s->b ? s->n : 2, NULL);
    free(s->b);
}

/* ------------------------------------------------------------------- auth */
static int b64val(int ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+' || ch == '-') return 62;     /* '-' '_': base64url (POST /api/arb) */
    if (ch == '/' || ch == '_') return 63;
    return -1;
}

static int b64dec(const char *s, char *out, int max)
{
    int n = 0, bits = 0; uint32_t acc = 0;
    /* the value ends at '=' padding or at the end of the header line (no
     * padding when "admin:PASSWORD" is a multiple of 3 bytes long) */
    for (; *s && *s != '=' && *s != '\r' && *s != '\n' && *s != ' '; s++) {
        int v = b64val((unsigned char)*s);
        if (v < 0) return -1;
        acc = acc << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; if (n >= max - 1) return -1; out[n++] = (char)(acc >> bits); }
    }
    out[n] = 0;
    return n;
}

static int auth_ok(const char *hdr)
{
    char dec[160];
    if (!hdr || strncasecmp(hdr, "Basic ", 6) || b64dec(hdr + 6, dec, sizeof dec) < 0) return 0;
    char *pw = strchr(dec, ':');
    if (!pw || !g_password[0]) return 0;
    *pw++ = 0;
    size_t a = strlen(pw), b = strlen(g_password);
    unsigned diff = (a != b) | (strcmp(dec, WEB_USER) != 0);
    for (size_t i = 0; i < b; i++) diff |= (unsigned char)g_password[i] ^ (unsigned char)(i < a ? pw[i] : 0);
    return !diff;
}

/* a few wrong passwords from one address: that address waits 30 s. The same
 * wrong one again (a browser tab left open after the password changed keeps
 * sending it) is not another guess and does not count. */
static struct { uint32_t ip, last; int fails; long long until; } g_fail[16];
static int fail_blocked(uint32_t ip)
{
    for (int i = 0; i < 16; i++)
        if (g_fail[i].ip == ip && g_fail[i].fails >= 5 && g_fail[i].until > now_ms()) return 1;
    return 0;
}
static uint32_t fnv(const char *p)
{
    uint32_t h = 2166136261u;
    while (*p && *p != '\r' && *p != '\n') h = (h ^ (unsigned char)*p++) * 16777619u;   /* one header line */
    return h;
}
static void fail_note(uint32_t ip, int ok, const char *cred)
{
    int slot = -1, old = 0;
    for (int i = 0; i < 16; i++) {
        if (g_fail[i].ip == ip) { slot = i; break; }
        if (g_fail[i].until < g_fail[old].until) old = i;
    }
    if (ok) { if (slot >= 0) g_fail[slot].fails = 0; return; }
    if (slot < 0) { slot = old; g_fail[slot].ip = ip; g_fail[slot].fails = 0; }
    if (g_fail[slot].until < now_ms()) { g_fail[slot].fails = 0; g_fail[slot].last = 0; }
    uint32_t h = fnv(cred);
    if (g_fail[slot].fails && g_fail[slot].last == h) { g_fail[slot].until = now_ms() + 30000; return; }
    g_fail[slot].last = h;
    g_fail[slot].fails++;
    g_fail[slot].until = now_ms() + 30000;
}

/* the password file, 600, written under another name and renamed */
static int password_write(const char *pw)
{
    mkdir(CONF_DIR, 0755);
    mode_t old = umask(077);
    int rc = -1;
    FILE *f = fopen(WEB_PASSWORD_FILE ".new", "w");
    if (f) {
        fprintf(f, "%s\n", pw);
        int bad = fflush(f) || fsync(fileno(f));
        if (fclose(f) == 0 && !bad) rc = rename(WEB_PASSWORD_FILE ".new", WEB_PASSWORD_FILE);
        if (rc) unlink(WEB_PASSWORD_FILE ".new");
        sync();
    }
    umask(old);
    return rc;
}

/* the password of the web page and of SSH user "admin": the file, or
 * WEB_DEFAULT_PASSWORD (then also written to the file) */
void web_password_get(char *out, size_t n)
{
    FILE *f = fopen(WEB_PASSWORD_FILE, "r");
    out[0] = 0;
    if (f) {
        if (fgets(out, (int)n, f)) out[strcspn(out, "\r\n")] = 0;
        fclose(f);
    }
    if (out[0]) return;
    snprintf(out, n, "%s", WEB_DEFAULT_PASSWORD);
    password_write(out);
}

int web_password_is_default(void)
{
    char pw[WEB_PASSWORD_MAX + 2];
    web_password_get(pw, sizeof pw);
    return !strcmp(pw, WEB_DEFAULT_PASSWORD);
}

/* NULL if pw can be the new password, else why not */
const char *web_password_check(const char *pw)
{
    size_t n = strlen(pw);
    if (n < WEB_PASSWORD_MIN || n > WEB_PASSWORD_MAX) return "the password needs 6 to 63 characters";
    for (const char *p = pw; *p; p++)
        if (*p < 0x20 || *p > 0x7e) return "only printable ASCII characters (no accents, no control characters)";
    if (!strcmp(pw, WEB_DEFAULT_PASSWORD)) return "not the default password";
    return NULL;
}

/* a new password for the web page and SSH user "admin" (passwd.c) */
int web_password_set(const char *pw)
{
    if (web_password_check(pw) || password_write(pw)) return -1;
    char *av[] = { "ssh-user", NULL };
    fflush(stdout);
    cmd_ssh_user(1, av);
    fflush(stdout);
    return 0;
}

/* (re)load g_password when the file is new or changed */
static void load_password(void)
{
    static struct stat seen;
    struct stat st;
    if (!stat(WEB_PASSWORD_FILE, &st) && g_password[0] && st.st_ino == seen.st_ino &&
        st.st_mtime == seen.st_mtime && st.st_size == seen.st_size) return;
    web_password_get(g_password, sizeof g_password);
    g_default = !strcmp(g_password, WEB_DEFAULT_PASSWORD);
    if (stat(WEB_PASSWORD_FILE, &st)) memset(&st, 0, sizeof st);
    seen = st;
}

/* ------------------------------------------------------------------ helpers */
static const char *hdr_get(const char *hdrs, const char *name)
{
    size_t n = strlen(name);
    for (const char *l = hdrs; l && *l; ) {
        if (!strncasecmp(l, name, n) && l[n] == ':') {
            const char *v = l + n + 1;
            while (*v == ' ') v++;
            return v;
        }
        l = strchr(l, '\n');
        if (l) l++;
    }
    return NULL;
}

/* value of k in "a=1&b=2" (url decoded into out) */
static int form_get(const char *q, const char *k, char *out, size_t max)
{
    size_t kl = strlen(k);
    for (const char *p = q; p && *p; ) {
        if (!strncmp(p, k, kl) && p[kl] == '=') {
            p += kl + 1;
            size_t n = 0;
            while (*p && *p != '&' && n < max - 1) {
                int ch = *p++;
                if (ch == '+') ch = ' ';
                else if (ch == '%' && p[0] && p[1]) {
                    char hx[3] = { p[0], p[1], 0 };
                    ch = (int)strtol(hx, NULL, 16); p += 2;
                }
                out[n++] = (char)ch;
            }
            out[n] = 0;
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}

static int proc_running(const char *comm)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char p[300], b[64] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fgets(b, sizeof b, f)) b[strcspn(b, "\n")] = 0;
        fclose(f);
        found = !strcmp(b, comm);
    }
    if (d) closedir(d);
    return found;
}

/* dsomod menu open: its screen replaces phoenix's */
static int menu_open(void)
{
    return !proc_running("phoenix");
}

/* --------------------------------------------------------------- handlers */
static void api_status(client_t *c)
{
    sbuf_t s = {0};
    char m[32] = "", ser[32] = "";
    sysinf_get("Model", m, sizeof m);
    sysinf_get("Serial", ser, sizeof ser);
    double up = 0;
    FILE *f = fopen("/proc/uptime", "r");
    if (f) { if (fscanf(f, "%lf", &up) != 1) up = 0; fclose(f); }
    sb_add(&s, "{\"version\":"); sb_str(&s, DSOMOD_VERSION);
    sb_add(&s, ",\"model\":"); sb_str(&s, m);
    if (g_default) {                   /* the default login gets no more than the page needs */
        sb_add(&s, ",\"default_password\":true}");
        reply_json(c, &s);
        return;
    }
    sb_add(&s, ",\"serial\":"); sb_str(&s, ser);
    sb_add(&s, ",\"default_password\":%s,\"terminal\":%s", g_default ? "true" : "false", g_term_on ? "true" : "false");
    sb_add(&s, ",\"features\":[");
    for (int i = 0, k = 0; i < g_nfeatures; i++)
        if (feature_on(g_features[i].name)) { sb_add(&s, k++ ? "," : ""); sb_str(&s, g_features[i].name); }
    sb_add(&s, "]");
    char allow[512];
    net_allow_text(allow, sizeof allow);
    sb_add(&s, ",\"net_allow\":"); sb_str(&s, allow);
    if (g_tls_ls >= 0) {
        sb_add(&s, ",\"https\":{\"port\":%d,\"redirect\":%s,\"cert\":", g_tport, g_redirect ? "true" : "false");
        sb_str(&s, tls_source());
        sb_add(&s, ",\"sha256\":"); sb_str(&s, tls_fingerprint());
        sb_add(&s, ",\"this\":%s}", c->tls ? "true" : "false");
    } else sb_add(&s, ",\"https\":null");
    sb_add(&s, ",\"display\":%s", dark_on() ? "false" : "true");
    sb_add(&s, ",\"uptime\":%ld,\"phoenix\":%s,\"scpi\":%s,\"scpi_port\":%d,\"net\":{", (long)up,
           proc_running("phoenix") ? "true" : "false", scpi_available() ? "true" : "false", g_sport);
    f = fopen(NET_STATUS, "r");
    char line[160]; int first = 1, neth = 0;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq || eq == line) continue;
        *eq = 0;
        char key[24];
        if (!strcmp(line, "ETH")) snprintf(key, sizeof key, "ETH%d", neth++);
        else snprintf(key, sizeof key, "%.23s", line);
        sb_add(&s, first ? "" : ","); first = 0;
        sb_str(&s, key); sb_add(&s, ":"); sb_str(&s, eq + 1);
    }
    if (f) fclose(f);
    sb_add(&s, "}}");
    reply_json(c, &s);
}

/* Acquire > Segments (seg.c; experimental feature SEGMENTS):
 *   GET /api/seg    {"capturing", "want", "count", "error", "segments":
 *                   [{"i", "t" (unix ms), "bytes", "min": [CH1, CH2],
 *                   "max": [CH1, CH2]}, ...]}; a segment's record is
 *                   GET /api/wave?seg=N
 *   POST /api/seg   n=N (2..1000) starts a capture (409 while one runs), n=0 ends it */
static void api_seg_get(client_t *c)
{
    conf_t st = {0};
    conf_load(&st, SEG_STATE);
    sbuf_t s = {0};
    sb_add(&s, "{\"capturing\":%s,\"want\":%ld,\"count\":%ld,\"error\":", seg_busy() ? "true" : "false",
           conf_int(&st, "WANT", 0), conf_int(&st, "COUNT", 0));
    sb_str(&s, conf_get(&st, "ERROR", ""));
    sb_add(&s, ",\"segments\":[");
    FILE *f = fopen(SEG_DIR "/index", "r");
    char line[256];
    int first = 1;
    while (f && fgets(line, sizeof line, f)) {
        int i;
        long long t;
        unsigned long bytes;
        double v[4];
        if (sscanf(line, "%d,%lld,%lu,%lf,%lf,%lf,%lf", &i, &t, &bytes, &v[0], &v[1], &v[2], &v[3]) != 7) continue;
        sb_add(&s, "%s{\"i\":%d,\"t\":%lld,\"bytes\":%lu,\"min\":[%.4g,%.4g],\"max\":[%.4g,%.4g]}",
               first ? "" : ",", i, t, bytes, v[0], v[2], v[1], v[3]);
        first = 0;
    }
    if (f) fclose(f);
    sb_add(&s, "]}");
    reply_json(c, &s);
}

static void api_seg_set(client_t *c, char *body)
{
    char v[16];
    long n = form_get(body, "n", v, sizeof v) ? atol(v) : -1;
    if (n != 0 && (n < 2 || n > 1000)) { reply_text(c, 400, "Bad Request", "n=0 or n=2..1000\n"); return; }
    if (n && seg_busy()) { reply_text(c, 409, "Conflict", "a capture runs: stop it first\n"); return; }
    fflush(stdout);
    int rc = seg_switch(v);
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":");
    sb_str(&s, rc ? "could not start: phoenix's SCPI hook is not running" : n ? "capturing" : "stopped");
    sb_add(&s, "}");
    if (rc) { reply_text(c, 503, "Unavailable", "phoenix's SCPI hook is not running\n"); free(s.b); return; }
    reply_json(c, &s);
}

/* the external module (ext.c, docs/EXT_MODULE.md; experimental feature EXT,
 * 403 while it is off):
 *   GET /api/ext    {"link", "shown", "hello", "error", "t" (unix ms of the
 *                   readings), "line" (READ?'s answer), "readings":
 *                   [{"name", "value", "unit"}]}; while the readings are shown
 *                   (Utility > Ext Module) from that job, else asked now
 *   POST /api/ext   c=COMMAND: one command of the protocol, {"answer"} (502
 *                   when the module does not answer); show=0|1: the readings
 *                   in the wave area off or on */
static void ext_json(sbuf_t *s, const char *line)
{
    ext_reading_t r[8];
    int n = ext_parse(line, r, 8);
    sb_add(s, ",\"line\":"); sb_str(s, line);
    sb_add(s, ",\"readings\":[");
    for (int i = 0; i < n; i++) {
        sb_add(s, "%s{\"name\":", i ? "," : ""); sb_str(s, r[i].name);
        sb_add(s, ",\"value\":"); sb_str(s, r[i].value);
        sb_add(s, ",\"unit\":"); sb_str(s, r[i].unit);
        sb_add(s, "}");
    }
    sb_add(s, "]");
}

static void api_ext_get(client_t *c, char *query)
{
    (void)query;
    char link[96], ans[256] = "", err[160] = "", hello[160] = "";
    long long t = 0;
    ext_link(link, sizeof link);
    int shown = ext_busy();
    if (shown) {
        conf_t st = {0};
        conf_load(&st, EXT_STATE);
        snprintf(hello, sizeof hello, "%s", conf_get(&st, "HELLO", ""));
        snprintf(err, sizeof err, "%s", conf_get(&st, "ERROR", ""));
        char b[320];
        if (!err[0] && read_file(EXT_READ, b, sizeof b) > 0) {
            char *nl = strchr(b, '\n');
            if (nl) {
                *nl = 0;
                t = atoll(b);
                snprintf(ans, sizeof ans, "%.*s", (int)strcspn(nl + 1, "\n"), nl + 1);
            }
        }
    } else if (!ext_ask("HELLO?", hello, sizeof hello, err, sizeof err)) {
        if (strncmp(hello, "DSOMOD-EXT ", 11)) snprintf(err, sizeof err, "not a dsomod module: %.100s", hello);
        else if (ext_ask("READ?", ans, sizeof ans, err, sizeof err)) ans[0] = 0;
        else if (!strncmp(ans, "ERR", 3)) { snprintf(err, sizeof err, "%.150s", ans); ans[0] = 0; }
        else t = (long long)time(NULL) * 1000;
    }
    sbuf_t s = {0};
    sb_add(&s, "{\"link\":"); sb_str(&s, link);
    sb_add(&s, ",\"shown\":%s,\"hello\":", shown ? "true" : "false"); sb_str(&s, hello);
    sb_add(&s, ",\"error\":"); sb_str(&s, err);
    sb_add(&s, ",\"t\":%lld", t);
    ext_json(&s, ans);
    sb_add(&s, "}");
    reply_json(c, &s);
}

static void api_ext_set(client_t *c, char *body)
{
    char cmd[208], v[8], ans[256], err[160];
    if (form_get(body, "show", v, sizeof v)) {
        if (strcmp(v, "0") && strcmp(v, "1")) { reply_text(c, 400, "Bad Request", "show=0|1\n"); return; }
        fflush(stdout);
        int rc = ext_switch(v);
        if (rc) { reply_text(c, 503, "Unavailable", "cannot start the job\n"); return; }
        sbuf_t s = {0};
        sb_add(&s, "{\"msg\":"); sb_str(&s, v[0] == '1' ? "readings shown" : "readings off"); sb_add(&s, "}");
        reply_json(c, &s);
        return;
    }
    if (!form_get(body, "c", cmd, sizeof cmd) || !cmd[0]) { reply_text(c, 400, "Bad Request", "c=COMMAND or show=0|1\n"); return; }
    if (ext_ask(cmd, ans, sizeof ans, err, sizeof err)) {
        char m[200];
        snprintf(m, sizeof m, "%.190s\n", err);
        reply_text(c, 502, "Bad Gateway", m);
        return;
    }
    sbuf_t s = {0};
    sb_add(&s, "{\"answer\":"); sb_str(&s, ans); sb_add(&s, "}");
    reply_json(c, &s);
}

/* plugins (plugin.c, docs/PLUGINS.md; experimental feature PLUGINS, 403
 * while it is off):
 *   GET /api/plugins            {"plugins": [{name, version, title, description,
 *                               author, dsomod, requires, events, problem, on,
 *                               parts}], "events", "measuring"}
 *   POST /api/plugins?up=OFF    a piece of a plugin archive (the body, binary)
 *                               at byte OFF of the upload (0 starts a new one)
 *   POST /api/plugins           install=1[&enable=1]: install the upload;
 *                               name=NAME&on=0|1; remove=NAME
 *   GET /plugins/NAME/PATH      the file www/PATH of a plugin that is on */
static void api_plugins_get(client_t *c)
{
    char *j = plugin_json();
    if (!j) { reply_text(c, 503, "Unavailable", "out of memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static int write_all(int fd, const void *p, size_t n);
static void api_plugins_upload(client_t *c, const char *query, const char *body, int blen)
{
    char v[24];
    long off = form_get(query, "up", v, sizeof v) && v[0] && v[strspn(v, "0123456789")] == 0 ? atol(v) : -1;
    struct stat st;
    long have = stat(PLUGIN_UPLOAD, &st) ? 0 : (long)st.st_size;
    if (off < 0 || off != (off ? have : 0) || off + blen > (8L << 20)) {
        reply_text(c, 400, "Bad Request", "up=OFFSET: the size so far (0 for a new upload), 8 MB at most\n");
        return;
    }
    mkdir("/tmp/dsomod-plugin", 0755);
    int fd = open(PLUGIN_UPLOAD, O_WRONLY | O_CREAT | O_CLOEXEC | (off ? O_APPEND : O_TRUNC), 0600);
    int ok = fd >= 0 && (!blen || write_all(fd, body, (size_t)blen) == 0);
    if (fd >= 0 && close(fd)) ok = 0;
    if (!ok) { reply_text(c, 503, "Unavailable", "cannot write the upload\n"); return; }
    char m[64];
    snprintf(m, sizeof m, "{\"size\":%ld}", off + blen);
    reply(c, 200, "OK", "application/json", m, strlen(m), NULL);
}

static void api_plugins_set(client_t *c, char *body)
{
    char name[40], v[8], msg[256];
    int rc;
    if (form_get(body, "install", v, sizeof v)) {
        char e[8];
        rc = plugin_install(PLUGIN_UPLOAD, form_get(body, "enable", e, sizeof e) && e[0] == '1', msg, sizeof msg);
        unlink(PLUGIN_UPLOAD);
    } else if (form_get(body, "remove", name, sizeof name)) rc = plugin_remove(name, msg, sizeof msg);
    else if (form_get(body, "name", name, sizeof name) && form_get(body, "on", v, sizeof v) && (!strcmp(v, "0") || !strcmp(v, "1")))
        rc = plugin_enable(name, v[0] == '1', msg, sizeof msg);
    else { reply_text(c, 400, "Bad Request", "install=1, remove=NAME or name=NAME&on=0|1\n"); return; }
    if (rc) { char m[264]; snprintf(m, sizeof m, "%s\n", msg); reply_text(c, 409, "Conflict", m); return; }
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":"); sb_str(&s, msg); sb_add(&s, "}");
    reply_json(c, &s);
}

static void plugin_file(client_t *c, const char *path)
{
    char name[32], file[320];
    const char *p = path + 9, *sl = strchr(p, '/');        /* "/plugins/" */
    if (!sl || sl - p >= (long)sizeof name) { reply_text(c, 404, "Not Found", "not found\n"); return; }
    memcpy(name, p, (size_t)(sl - p));
    name[sl - p] = 0;
    if (plugin_web_file(name, sl + 1, file, sizeof file)) { reply_text(c, 404, "Not Found", "not found (a plugin that is on, its www/ folder)\n"); return; }
    int fd = open(file, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || st.st_size > (1L << 20)) { if (fd >= 0) close(fd); reply_text(c, 413, "Too Large", "1 MB at most\n"); return; }
    char *b = malloc((size_t)st.st_size + 1);
    size_t got = 0;
    while (b && got < (size_t)st.st_size) { ssize_t r = read(fd, b + got, (size_t)st.st_size - got); if (r <= 0) break; got += (size_t)r; }
    close(fd);
    if (!b || got != (size_t)st.st_size) { free(b); reply_text(c, 503, "Unavailable", "cannot read it\n"); return; }
    static const char *const T[][2] = {
        { ".js", "text/javascript; charset=utf-8" }, { ".css", "text/css; charset=utf-8" },
        { ".html", "text/html; charset=utf-8" }, { ".json", "application/json" }, { ".svg", "image/svg+xml" },
        { ".png", "image/png" }, { ".txt", "text/plain; charset=utf-8" }, { ".csv", "text/csv; charset=utf-8" } };
    const char *type = "application/octet-stream", *dot = strrchr(file, '.');
    for (size_t i = 0; dot && i < sizeof T / sizeof *T; i++) if (!strcasecmp(dot, T[i][0])) type = T[i][1];
    reply(c, 200, "OK", type, b, got, NULL);
    free(b);
}

/* experimental features (features.c, docs/EXPERIMENTAL.md):
 *   GET /api/features    {"features": [{name, title, where, on}, ...]}
 *   POST /api/features   name=NAME&on=0|1; menu items follow at phoenix's
 *                        next start (POST /api/restart) */
static void api_features_get(client_t *c)
{
    sbuf_t s = {0};
    sb_add(&s, "{\"features\":[");
    for (int i = 0; i < g_nfeatures; i++) {
        sb_add(&s, "%s{\"name\":", i ? "," : ""); sb_str(&s, g_features[i].name);
        sb_add(&s, ",\"title\":"); sb_str(&s, g_features[i].title);
        sb_add(&s, ",\"where\":"); sb_str(&s, g_features[i].where);
        sb_add(&s, ",\"on\":%s}", feature_on(g_features[i].name) ? "true" : "false");
    }
    sb_add(&s, "]}");
    reply_json(c, &s);
}

static void api_features_set(client_t *c, char *body)
{
    char n[24], v[8];
    if (!form_get(body, "name", n, sizeof n) || !form_get(body, "on", v, sizeof v) || (strcmp(v, "0") && strcmp(v, "1"))) {
        reply_text(c, 400, "Bad Request", "name=NAME&on=0|1\n");
        return;
    }
    const feature_t *f = feature_find(n);
    if (!f) { reply_text(c, 400, "Bad Request", "no such feature (GET /api/features lists them)\n"); return; }
    if (feature_set(f->name, v[0] == '1')) { reply_text(c, 503, "Unavailable", "cannot write " FEATURES_CONF "\n"); return; }
    char m[160];
    snprintf(m, sizeof m, "%s %s. The scope's menus change when phoenix starts again.", f->title, v[0] == '1' ? "on" : "off");
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":"); sb_str(&s, m); sb_add(&s, "}");
    reply_json(c, &s);
}

/* the scope's clock (clock.c, docs/CLOCK.md):
 *   GET /api/clock    {"ms": local time as if UTC, "set", "tz", "zone", "source",
 *                      "net": {"on", "state", "server", "last"}, "rtc": {"chip", "state"}}
 *   POST tz=ZONE | ms=UTC_MS[&tz=ZONE] | ntp=0|1 | sync=1  -> {"msg"}
 * The POST runs in a child: writing an RTC module takes up to a second. */
static void api_clock_get(client_t *c)
{
    char tz[80], posix[80], zone[16];
    conf_t st, nc, ns;
    memset(&st, 0, sizeof st); memset(&nc, 0, sizeof nc); memset(&ns, 0, sizeof ns);
    conf_load(&st, CLOCK_STATE);
    int have = !conf_load(&nc, CONF_DIR "/network.conf");
    conf_load(&ns, "/tmp/dsomod-net/status");
    if (clock_tz_posix(clock_tz_get(tz, sizeof tz) ? tz : "", posix, sizeof posix)) snprintf(posix, sizeof posix, "UTC0");
    struct timeval tv;
    gettimeofday(&tv, NULL);
    clock_zone_text(clock_gmtoff(posix, clock_utc(posix, tv.tv_sec)), zone, sizeof zone);
    char last[160] = "";
    FILE *f = fopen("/tmp/dsomod-net/ntp", "r");
    if (f) { if (fgets(last, sizeof last, f)) last[strcspn(last, "\n")] = 0; fclose(f); }
    sbuf_t s = {0};
    sb_add(&s, "{\"ms\":%lld,\"set\":%s,\"tz\":", (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000, tv.tv_sec >= CLOCK_MIN ? "true" : "false");
    sb_str(&s, tz);
    sb_add(&s, ",\"zone\":"); sb_str(&s, zone);
    sb_add(&s, ",\"source\":"); sb_str(&s, conf_get(&st, "SOURCE", ""));
    sb_add(&s, ",\"net\":{\"on\":%s,\"state\":", have && strcmp(conf_get(&nc, "NTP", "1"), "0") ? "true" : "false");
    sb_str(&s, conf_get(&ns, "STATE", ""));
    sb_add(&s, ",\"server\":"); sb_str(&s, conf_get(&nc, "NTP_SERVER", ""));
    sb_add(&s, ",\"last\":"); sb_str(&s, last);
    sb_add(&s, "},\"rtc\":{\"chip\":"); sb_str(&s, conf_get(&st, "RTC", "none"));
    sb_add(&s, ",\"state\":"); sb_str(&s, conf_get(&st, "RTC_STATE", ""));
    sb_add(&s, "}}");
    reply_json(c, &s);
}

/* run a command, its output in out; its exit code, -1: not run */
static int run_out(const char *const argv[], char *out, size_t n)
{
    int p[2], st = -1;
    out[0] = 0;
    if (pipe(p)) return -1;
    pid_t k = fork();
    if (k == 0) {
        dup2(p[1], 1); dup2(p[1], 2);
        for (int fd = 3; fd < 256; fd++) close(fd);        /* it may start a job that stays: not with this connection */
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(p[1]);
    size_t got = 0;
    ssize_t r;
    char sink[128];
    while (k > 0 && (r = got + 1 < n ? read(p[0], out + got, n - 1 - got) : read(p[0], sink, sizeof sink)) > 0)
        if (got + 1 < n) got += (size_t)r;
    close(p[0]);
    out[got] = 0;
    if (k < 0 || waitpid(k, &st, 0) != k) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* only the first line of it */
static int run_line(const char *const argv[], char *out, size_t n)
{
    int rc = run_out(argv, out, n);
    out[strcspn(out, "\n")] = 0;
    return rc;
}

static void api_clock_set(client_t *c, char *body)
{
    char tz[80] = "", ms[24], v[4], msg[200];
    int rc, zoned = form_get(body, "tz", tz, sizeof tz);
    if (form_get(body, "ms", ms, sizeof ms)) {
        char *e;
        long long t = strtoll(ms, &e, 10);
        rc = *e ? (snprintf(msg, sizeof msg, "ms is not a number"), 1) : clock_hand(t, zoned ? tz : NULL, msg, sizeof msg);
    } else if (zoned) rc = clock_tz_set(tz, msg, sizeof msg);
    else if (form_get(body, "ntp", v, sizeof v) && (!strcmp(v, "0") || !strcmp(v, "1"))) {
        const char *const a[] = { "/usr/sbin/dsomod-net", "ntp", v, NULL };
        rc = run_line(a, msg, sizeof msg);
        if (rc < 0 || !msg[0]) snprintf(msg, sizeof msg, "the network mod did not answer");
    } else if (form_get(body, "sync", v, sizeof v)) {
        const char *const a[] = { "/usr/bin/dsomod", "native", "time-sync", NULL };
        rc = run_line(a, msg, sizeof msg);
    } else { reply_text(c, 400, "Bad Request", "tz=ZONE, ms=UTC_MS[&tz=ZONE], ntp=0|1 or sync=1\n"); return; }
    if (rc) { strncat(msg, "\n", sizeof msg - strlen(msg) - 1); reply_text(c, 409, "Conflict", msg); return; }
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":"); sb_str(&s, msg); sb_add(&s, "}");
    reply_json(c, &s);
}

/* dsomod's and the plugins' items in phoenix's menus (menud.h), for the
 * page's Screens: the same files, commands and choices as on the scope.
 *   GET /api/menu                        {"items": [{"menu", "text", "type", "feature", "off",
 *                                         "units", "unit"}]}
 *   POST menu=MENU&text=TEXT[&u=CHOICE]  runs the item -> {"msg", "unit"}; 409: it refused
 * Both run in a child, so the static data here starts empty each time. */
static sbuf_t g_mjs;
static int g_mn;

static void menu_log(const char *fmt, ...) { (void)fmt; }          /* menuext.c logs the same files */

static void menu_json(const struct ext_item *it)
{
    if (it->type == T_MENU) return;
    sb_add(&g_mjs, "%s{\"menu\":", g_mn++ ? "," : ""); sb_str(&g_mjs, it->menu);
    sb_add(&g_mjs, ",\"text\":"); sb_str(&g_mjs, it->text);
    sb_add(&g_mjs, ",\"src\":"); sb_str(&g_mjs, it->src);
    sb_add(&g_mjs, ",\"type\":\"%s\"", it->type == T_CHOOSE ? "choose" : "button");
    if (it->feature[0]) { sb_add(&g_mjs, ",\"feature\":"); sb_str(&g_mjs, it->feature); sb_add(&g_mjs, ",\"off\":%s", it->off ? "true" : "false"); }
    if (it->type == T_CHOOSE) {
        sb_add(&g_mjs, ",\"units\":[");
        for (int u = 0; u < it->nunits; u++) { if (u) sb_add(&g_mjs, ","); sb_str(&g_mjs, it->units[u]); }
        sb_add(&g_mjs, "],\"unit\":%d", md_unit(it));
    }
    sb_add(&g_mjs, "}");
}

static void api_menu_get(client_t *c, char *query)
{
    (void)query;
    sb_add(&g_mjs, "{\"items\":[");
    md_load(menu_json, menu_log);
    sb_add(&g_mjs, "]}");
    reply_json(c, &g_mjs);
}

static struct { const char *menu, *text; int u, done, rc, unit; char feature[24], msg[500]; } g_mr;

static void menu_run(const struct ext_item *it)
{
    if (g_mr.done == 1 || it->type == T_MENU || strcmp(it->menu, g_mr.menu) || strcmp(it->text, g_mr.text)) return;
    if (it->off) { g_mr.done = 2; snprintf(g_mr.feature, sizeof g_mr.feature, "%s", it->feature); return; }
    if (it->type == T_CHOOSE && (g_mr.u < 0 || g_mr.u >= it->nunits)) { g_mr.done = 3; return; }
    char line[256], val[24], *argv[MAX_ARGS + 1];
    snprintf(val, sizeof val, "%s", it->type == T_CHOOSE ? md_value(it, g_mr.u) : "");
    g_mr.done = 1;
    if (!md_argv(it, val, line, argv)) { g_mr.rc = -1; return; }
    g_mr.rc = run_out((const char *const *)argv, g_mr.msg, sizeof g_mr.msg);
    g_mr.unit = it->type == T_CHOOSE ? md_unit(it) : -1;
}

static void api_menu_run(client_t *c, char *body)
{
    char menu[48], text[32], u[8] = "-1";
    if (!form_get(body, "menu", menu, sizeof menu) || !form_get(body, "text", text, sizeof text)) {
        reply_text(c, 400, "Bad Request", "menu=MENU&text=TEXT[&u=CHOICE] (GET /api/menu lists them)\n");
        return;
    }
    form_get(body, "u", u, sizeof u);
    g_mr.menu = menu; g_mr.text = text; g_mr.u = atoi(u);
    alarm(30);                                  /* an item that hangs: the connection closes */
    md_load(menu_run, menu_log);
    if (!g_mr.done) { reply_text(c, 404, "Not Found", "no such item (GET /api/menu lists them)\n"); return; }
    if (g_mr.done == 2) {
        char m[96];
        snprintf(m, sizeof m, "the experimental feature %s is off\n", g_mr.feature);
        reply_text(c, 409, "Conflict", m);
        return;
    }
    if (g_mr.done == 3) { reply_text(c, 400, "Bad Request", "u=CHOICE: 0 is the item's first choice\n"); return; }
    size_t n = strlen(g_mr.msg);
    while (n && g_mr.msg[n - 1] == '\n') g_mr.msg[--n] = 0;
    if (g_mr.rc) {
        char m[540];
        snprintf(m, sizeof m, "%s\n", n ? g_mr.msg : "the command failed");
        reply_text(c, 409, "Conflict", m);
        return;
    }
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":"); sb_str(&s, g_mr.msg); sb_add(&s, ",\"unit\":%d}", g_mr.unit);
    reply_json(c, &s);
}

/* POST pw=NEW: the login of the web page and of SSH user "admin". The
 * browser then asks for the new one (its next request gets a 401). */
static void api_password(client_t *c, const char *body)
{
    char pw[128];
    if (!form_get(body, "pw", pw, sizeof pw)) { reply_text(c, 400, "Bad Request", "pw= missing\n"); return; }
    const char *why = web_password_check(pw);
    char m[160];
    if (why) { snprintf(m, sizeof m, "%s\n", why); reply_text(c, 400, "Bad Request", m); }
    else if (web_password_set(pw)) reply_text(c, 500, "Internal Server Error", "could not write the password file\n");
    else {
        load_password();
        klog("web: password changed");
        reply_text(c, 200, "OK", "password changed\n");
    }
    memset(pw, 0, sizeof pw);
}

static void api_colors_get(client_t *c)
{
    conf_t cf = {0};
    conf_load(&cf, COLORS_CONF);
    sbuf_t s = {0};
    sb_add(&s, "{\"slots\":[");
    for (int i = 0; i < N_COLOR_SLOTS; i++) {
        const color_slot_t *cs = &COLOR_SLOTS[i];
        uint32_t v;
        int set = colors_get(&cf, i, &v);
        sb_add(&s, "%s{\"key\":", i ? "," : ""); sb_str(&s, cs->key);
        sb_add(&s, ",\"label\":"); sb_str(&s, cs->label);
        sb_add(&s, ",\"stock\":\"%06x\",\"value\":", cs->stock);
        if (set) sb_add(&s, "\"%06x\"", v); else sb_add(&s, "null");
        sb_add(&s, ",\"choices\":[");
        for (int k = 0; k < cs->n; k++) {
            sb_add(&s, "%s[", k ? "," : ""); sb_str(&s, cs->choices[k].name);
            sb_add(&s, ",\"%06x\"]", cs->choices[k].rgb);
        }
        sb_add(&s, "]}");
    }
    sb_add(&s, "]}");
    reply_json(c, &s);
}

static void api_colors_set(client_t *c, const char *body)
{
    conf_t cf = {0};
    conf_load(&cf, COLORS_CONF);
    for (int i = 0; i < N_COLOR_SLOTS; i++) {
        char v[16];
        if (!form_get(body, COLOR_SLOTS[i].key, v, sizeof v)) continue;
        const char *p = v[0] == '#' ? v + 1 : v;
        if (!strcmp(p, "stock")) p = "";
        if (*p && (strlen(p) != 6 || strspn(p, "0123456789abcdefABCDEF") != 6)) {
            reply_text(c, 400, "Bad Request", "colour must be RRGGBB or stock\n");
            return;
        }
        char low[8]; size_t k = 0;
        for (; p[k] && k < 6; k++) low[k] = (char)(p[k] >= 'A' && p[k] <= 'F' ? p[k] + 32 : p[k]);
        low[k] = 0;
        conf_set(&cf, COLOR_SLOTS[i].key, low);
    }
    if (colors_save(&cf)) { reply_text(c, 500, "Error", "cannot write " COLORS_CONF "\n"); return; }
    reply_text(c, 200, "OK", "saved\n");
}

static void api_restart(client_t *c)
{
    if (menu_open()) {
        reply_text(c, 409, "Conflict", "phoenix is not running (dsomod menu open?)\n");
        return;
    }
    phoenix_stop();
    signal(SIGPIPE, SIG_DFL);                  /* phoenix must not inherit SIG_IGN */
    phoenix_start();
    signal(SIGPIPE, SIG_IGN);
    reply_text(c, 200, "OK", "phoenix restarted\n");
}

/* the scope's display, on every screen (dark.h) */
static void api_display_get(client_t *c)
{
    sbuf_t s = {0};
    sb_add(&s, "{\"on\":%s}", dark_on() ? "false" : "true");
    reply_json(c, &s);
}

static void api_display_set(client_t *c, const char *body)
{
    char v[8];
    if (!form_get(body, "on", v, sizeof v) || (strcmp(v, "0") && strcmp(v, "1"))) { reply_text(c, 400, "Bad Request", "on=0 or on=1\n"); return; }
    if (dark_set(*v == '0')) { reply_text(c, 503, "Unavailable", "the display does not take the command\n"); return; }
    api_display_get(c);
}

static void api_key(client_t *c, const char *body)
{
    char k[32], v[16];
    if (!form_get(body, "k", k, sizeof k)) { reply_text(c, 400, "Bad Request", "k=?\n"); return; }
    size_t kl = strlen(k);
    if (kl && k[kl - 1] == ' ') k[kl - 1] = '+';    /* "k=tbase+" unencoded (curl -d) */
    int code = panel_key_code(k);
    if (code < 0) { reply_text(c, 400, "Bad Request", "unknown key\n"); return; }
    int n = form_get(body, "n", v, sizeof v) ? atoi(v) : 1;
    int hold = form_get(body, "hold", v, sizeof v) ? atoi(v) : 0;
    if (n < 1) n = 1;
    if (n > 20) n = 20;
    if (hold < 0 || hold > 6000 || code >= PANEL_KNOB_FIRST) hold = 0;
    if (kbd_open() < 0) { reply_text(c, 503, "Unavailable", "no front panel input device\n"); return; }
    if (key_queue(code, n, hold)) { reply_text(c, 503, "Busy", "key queue full\n"); return; }
    reply_text(c, 200, "OK", "ok\n");
}

/* factory commands: serial number, model, EEPROM, calibration data */
static int scpi_factory(const char *cmd, size_t n)
{
    char up[SCPI_TCP_LINE + 1];
    size_t i = 0;
    for (; i < n && cmd[i] && i < sizeof up - 1; i++) up[i] = (char)toupper((unsigned char)cmd[i]);
    up[i] = 0;
    return strstr(up, "PRIV") || strstr(up, "DDS:CAL") || strstr(up, "CLEA:EE") || i < n;
}

/* the web page: factory commands, or longer than 255 characters */
static int scpi_refused(const char *cmd)
{
    size_t n = strlen(cmd);
    return n > 255 || scpi_factory(cmd, n);
}

static void api_scpi(client_t *c, char *body)
{
    char cmd[256];
    if (!form_get(body, "c", cmd, sizeof cmd) || !cmd[0]) { reply_text(c, 400, "Bad Request", "c=COMMAND\n"); return; }
    if (scpi_refused(cmd)) { reply_text(c, 403, "Forbidden", "factory command (or longer than 255 characters): not from the web page\n"); return; }
    long long t0 = now_ms();
    char *ans; size_t n;
    int rc = scpi_call(cmd, strlen(cmd), &ans, &n, 10000);
    if (rc) {
        char m[200]; snprintf(m, sizeof m, "%s\n", scpi_strerror(rc));
        reply_text(c, rc == SCPI_NOSOCK ? 503 : 504, rc == SCPI_NOSOCK ? "Unavailable" : "Timeout", m);
        return;
    }
    char extra[48]; snprintf(extra, sizeof extra, "X-SCPI-Ms: %lld\r\n", now_ms() - t0);
    reply(c, 200, "OK", "application/octet-stream", ans ? ans : "", n, extra);
    free(ans);
}

/* several queries for the settings / measurement panels */
static void api_scpi_batch(client_t *c, char *body)
{
    sbuf_t s = {0};
    sb_add(&s, "{\"a\":[");
    int n = 0;
    for (char *l = body, *e; l && *l && n < 48; l = e ? e + 1 : NULL, n++) {
        e = strchr(l, '\n');
        if (e) *e = 0;
        size_t len = strcspn(l, "\r");
        l[len] = 0;
        if (n) sb_add(&s, ",");
        char *ans = NULL; size_t an = 0;
        int rc = !len || scpi_refused(l) ? SCPI_FAIL : scpi_call(l, len, &ans, &an, 8000);
        if (rc == SCPI_NOSOCK) {
            free(s.b);
            reply_text(c, 503, "Unavailable", "SCPI not available\n");
            return;
        }
        if (rc) { sb_add(&s, "null"); continue; }
        if (an > 400) an = 400;                     /* panel values, not waveforms */
        while (an && (ans[an - 1] == '\n' || ans[an - 1] == '\r')) an--;
        if (ans) ans[an] = 0;
        sb_str(&s, ans ? ans : "");
        free(ans);
    }
    sb_add(&s, "]}");
    reply_json(c, &s);
}

/* all automatic measurements (pscpi.c "#MEAS") */
#define MEAS_CH    5
#define MEAS_ITEMS 32
static void api_meas(client_t *c, char *query)
{
    char m[64] = "", cmd[80];
    if (query) form_get(query, "m", m, sizeof m);
    for (char *p = m; *p; p++) if (*p == ',') *p = ' '; else if (!isxdigit((unsigned char)*p)) *p = 0;
    int cl = snprintf(cmd, sizeof cmd, "#MEAS %s", m);
    char *ans; size_t n;
    int rc = scpi_call(cmd, (size_t)cl, &ans, &n, 10000);   /* (may wait behind a batch) */
    if (rc) {
        reply_text(c, rc == SCPI_NOSOCK ? 503 : 504, rc == SCPI_NOSOCK ? "Unavailable" : "Timeout",
                   rc == SCPI_NOSOCK ? "SCPI not available\n" : "no answer\n");
        return;
    }
    const uint8_t *a = (const uint8_t *)ans;
    int st = n ? a[0] : -1;
    if (st == 1 && n < 1 + MEAS_CH * (1 + 4 + 8 * MEAS_ITEMS)) st = -1;
    sbuf_t s = {0};
    sb_add(&s, "{\"state\":%d,\"ch\":[", st);
    for (int ch = 0; st == 1 && ch < MEAS_CH; ch++) {
        const uint8_t *p = a + 1 + ch * (1 + 4 + 8 * MEAS_ITEMS);
        uint32_t mask = p[1] | p[2] << 8 | p[3] << 16 | (uint32_t)p[4] << 24;
        if (ch) sb_add(&s, ",");
        if (!p[0] || !mask) { sb_add(&s, "null"); continue; }
        sb_add(&s, "[");
        for (int i = 0; i < MEAS_ITEMS; i++) {
            double v;
            memcpy(&v, p + 5 + 8 * i, 8);
            if (!(mask >> i & 1) || v != v || v > 1e30 || v < -1e30)    /* not computed, NaN, "no value" */
                sb_add(&s, "%snull", i ? "," : "");
            else sb_add(&s, "%s%.6g", i ? "," : "", v);
        }
        sb_add(&s, "]");
    }
    sb_add(&s, "]}");
    free(ans);
    reply_json(c, &s);
}

/* in a child: keep only the connection fd */
static void child_setup(int keep)
{
    signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    prctl(PR_SET_PDEATHSIG, SIGTERM);          /* the server is gone: so are we */
    if (g_ls >= 0) close(g_ls);
    if (g_sls >= 0) close(g_sls);
    if (g_tls_ls >= 0) close(g_tls_ls);
    if (g_tls_ctl >= 0) close(g_tls_ctl);
    for (int i = 0; i < MAX_CLIENTS; i++) if (g_cl[i].fd >= 0 && g_cl[i].fd != keep) close(g_cl[i].fd);
    if (g_kbd >= 0) { close(g_kbd); g_kbd = -1; }
}

/* fn(c, body) answers from a child process, which takes the connection over;
 * the parent only closes it (c->handed). */
static void in_child(client_t *c, void (*fn)(client_t *, char *), char *body)
{
    int slot = -1;
    for (int i = 0; i < MAX_KIDS; i++) if (!g_kid[i]) { slot = i; break; }
    if (slot < 0) { reply_text(c, 503, "Busy", "too many SCPI requests at once\n"); return; }
    c->keep = 0;                                /* the child closes it after the answer */
    pid_t p = fork();
    if (p < 0) { reply_text(c, 503, "Busy", "fork failed\n"); return; }
    if (p) { g_kid[slot] = p; g_kid_live[slot] = 0; c->handed = 1; c->slot = slot; return; }
    child_setup(c->fd);
    fn(c, body);
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) & ~O_NONBLOCK);
    struct timeval tv = { 10, 0 };
    setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    for (size_t off = 0; off < c->outlen; ) {
        ssize_t w = write(c->fd, c->out + off, c->outlen - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
    _exit(0);
}

/* the web page's Terminal tab */
static void api_term_open(client_t *c, char *body)
{
    if (!g_term_on) {
        reply_text(c, 403, "Forbidden", "the terminal is off: it follows SSH with a password, or WEB_TERMINAL=1 in dsomod_wifi.txt\n");
        return;
    }
    char v[16] = "";
    int cols = 80, rows = 24, slot = -1, sv[2];
    if (form_get(body, "cols", v, sizeof v)) cols = atoi(v);
    if (form_get(body, "rows", v, sizeof v)) rows = atoi(v);
    for (int i = 0; i < MAX_TERM; i++) if (!g_term[i].pid) { slot = i; break; }
    if (slot < 0) { reply_text(c, 409, "Conflict", "two terminals are open already: close one of them\n"); return; }
    unsigned char r[8];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC), ok = fd >= 0 && read(fd, r, sizeof r) == (ssize_t)sizeof r;
    if (fd >= 0) close(fd);
    if (!ok || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv)) { reply_text(c, 503, "Unavailable", "no socket pair\n"); return; }
    char id[17];
    for (int i = 0; i < 8; i++) snprintf(id + 2 * i, 3, "%02x", r[i]);
    pid_t p = fork();
    if (p < 0) { close(sv[0]); close(sv[1]); reply_text(c, 503, "Busy", "fork failed\n"); return; }
    if (p == 0) {
        child_setup(c->fd);
        close(sv[0]);
        for (int i = 0; i < MAX_TERM; i++) if (g_term[i].pid) close(g_term[i].ctl);
        prctl(PR_SET_NAME, "dsomod-term");
        term_web(c->fd, sv[1], cols, rows, id);
    }
    close(sv[1]);
    g_term[slot].pid = p; g_term[slot].ctl = sv[0];
    memcpy(g_term[slot].id, id, sizeof id);
    c->handed = 1;                              /* the child answers, for as long as the terminal is open */
}

static void api_term_in(client_t *c, const char *query, const char *body, int blen)
{
    char id[32] = "", size[16] = "", m[REQ_MAX + 1];
    int slot = -1, n, w = 0, h = 0;
    if (query) { form_get(query, "id", id, sizeof id); form_get(query, "size", size, sizeof size); }
    for (int i = 0; i < MAX_TERM; i++) if (g_term[i].pid && !strcmp(g_term[i].id, id)) slot = i;
    if (slot < 0) { reply_text(c, 410, "Gone", "this terminal is closed\n"); return; }
    if (size[0]) {
        if (sscanf(size, "%dx%d", &w, &h) != 2) { reply_text(c, 400, "Bad Request", "size: COLSxROWS\n"); return; }
        n = snprintf(m, sizeof m, "r%d %d", w, h);
        if (send(g_term[slot].ctl, m, (size_t)n, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) blen = -1;
    }
    if (blen >= 0 && (blen > 0 || !size[0])) {
        m[0] = blen ? 'i' : 'p';
        if (blen) memcpy(m + 1, body, (size_t)blen);
        if (send(g_term[slot].ctl, m, (size_t)blen + 1, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) blen = -1;
    }
    if (blen < 0) reply_text(c, 503, "Busy", "the terminal does not take input now: send it again\n");
    else reply_text(c, 200, "OK", "ok\n");
}

static void kids_reap(void)
{
    pid_t p;
    while ((p = waitpid(-1, NULL, WNOHANG)) > 0) {
        for (int i = 0; i < MAX_TERM; i++) if (g_term[i].pid == p) { close(g_term[i].ctl); g_term[i].pid = 0; }
        for (int i = 0; i < MAX_KIDS; i++) if (g_kid[i] == p) g_kid[i] = 0;
        for (int i = 0; i < MAX_SCPI_TCP; i++) if (g_tkid[i] == p) g_tkid[i] = 0;
        if (p == g_tls_pid) {
            fprintf(stderr, "web: https: the TLS process ended; again in 2 s\n");
            g_tls_pid = 0;
            if (g_tls_ctl >= 0) { close(g_tls_ctl); g_tls_ctl = -1; }
            g_tls_next = now_ms() + 2000;
        }
    }
}

/* the TLS process (web_tls.c): one for all HTTPS connections */
static void tls_spawn(void)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv)) { g_tls_next = now_ms() + 2000; return; }
    pid_t p = fork();
    if (p == 0) {
        child_setup(-1);
        close(sv[0]);
        prctl(PR_SET_NAME, "dsomod-tls");
        tls_worker(sv[1]);
        _exit(0);
    }
    close(sv[1]);
    if (p < 0) { close(sv[0]); g_tls_next = now_ms() + 2000; return; }
    fcntl(sv[0], F_SETFL, O_NONBLOCK);
    g_tls_pid = p; g_tls_ctl = sv[0];
}

/* ------------------------------------------------------------ SCPI over TCP */
static int write_all(int fd, const void *p, size_t n)
{
    const char *b = p;
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; return -1; }
        b += w; n -= (size_t)w;
    }
    return 0;
}

/* one command line; -1: close the connection */
static int scpi_tcp_one(int fd, const char *cmd, size_t len)
{
    static const char REFUSED[] = ":DSOMOD:FACTory:REFused";   /* -113 Undefined header */
    char *ans; size_t n;
    int own = scpi_net_filter(cmd, len, &ans, &n);  /* the password (scpi.c) */
    if (own) { int bad = n && write_all(fd, ans, n); free(ans); return bad ? -1 : 0; }
    if (scpi_factory(cmd, len)) { cmd = REFUSED; len = sizeof REFUSED - 1; }
    int rc = scpi_call(cmd, len, &ans, &n, 30000);
    if (rc == SCPI_NOSOCK) return -1;          /* phoenix not running (dsomod menu?) */
    if (rc) return 0;                          /* no answer in time: the client times out */
    if (n && ans[n - 1] != '\n') ans[n++] = '\n';  /* scpi_call leaves room for its NUL */
    int bad = n && write_all(fd, ans, n);
    free(ans);
    return bad ? -1 : 0;
}

static void scpi_tcp_session(int fd)
{
    int one = 1, idle = 60, intvl = 20, cnt = 3;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);      /* peer gone: end */
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    static char buf[SCPI_TCP_LINE + 1];
    size_t have = 0;
    int skip = 0;                              /* in a line that was too long */
    for (;;) {
        ssize_t r = read(fd, buf + have, SCPI_TCP_LINE - have);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return;
        have += (size_t)r;
        char *p = buf, *e;
        while ((e = memchr(p, '\n', (size_t)(buf + have - p)))) {
            size_t len = (size_t)(e - p);
            while (len && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
            while (len && (*p == ' ' || *p == '\t')) { p++; len--; }
            if (!skip && len && scpi_tcp_one(fd, p, len)) return;
            skip = 0;
            p = e + 1;
        }
        have -= (size_t)(p - buf);
        memmove(buf, p, have);
        if (have == SCPI_TCP_LINE) { have = 0; skip = 1; }   /* no command is that long: drop it */
    }
}

static void scpi_tcp_accept(void)
{
    struct sockaddr_in ca; socklen_t cl = sizeof ca;
    int fd = accept(g_sls, (struct sockaddr *)&ca, &cl);
    if (fd < 0) return;
    if (!net_allow_ok(ca.sin_addr.s_addr)) { close(fd); return; }      /* NET_ALLOW (netacl.c) */
    int slot = -1;
    for (int i = 0; i < MAX_SCPI_TCP; i++) if (!g_tkid[i]) { slot = i; break; }
    pid_t p = slot < 0 ? -1 : fork();
    if (p == 0) {
        child_setup(fd);
        scpi_net_begin(ca.sin_addr.s_addr);   /* the password (scpi.c) */
        scpi_tcp_session(fd);
        _exit(0);
    }
    if (p > 0) g_tkid[slot] = p;
    else fprintf(stderr, "web: SCPI connection refused (%s)\n", slot < 0 ? "8 open already" : "fork failed");
    close(fd);
}

static int scpi_tcp_listen(int port)
{
    int ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;
    if (ls < 0) return -1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = INADDR_ANY };
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 4)) {
        fprintf(stderr, "web: SCPI port %d: %s (web page only)\n", port, strerror(errno));
        close(ls);
        return -1;
    }
    fcntl(ls, F_SETFL, O_NONBLOCK);
    fprintf(stderr, "web: SCPI on TCP port %d\n", port);
    return ls;
}

static void api_screen(client_t *c, const char *query, const char *hdrs)
{
    static uint8_t *gz;
    static size_t gzcap;
    uint32_t h; size_t len;
    char since[16] = "";
    if (query) form_get(query, "h", since, sizeof since);
    /* A screen saver is another picture at every look, of a megabyte: sent as fast as the page asks, they took all of the
     * processor, and a WiFi adapter that stopped to send within two minutes. So one in three seconds */
    static int64_t saver_us;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t t = now.tv_sec * 1000000LL + now.tv_nsec / 1000;
    if (since[0] && t - saver_us < 3000000 && saver_on()) { reply(c, 204, "No Content", NULL, NULL, 0, NULL); return; }
    saver_us = t;
    if (screen_rle(&h, &len)) { reply_text(c, 503, "Unavailable", "no framebuffer\n"); return; }
    char hx[16]; snprintf(hx, sizeof hx, "%08x", h);
    if (!strcmp(hx, since)) { reply(c, 204, "No Content", NULL, NULL, 0, NULL); return; }
    const char *ae = hdr_get(hdrs, "Accept-Encoding");
    if (ae && strstr(ae, "gzip")) {
        size_t need = len * 9 / 8 + 64;
        if (need > gzcap) { free(gz); gz = malloc(need); gzcap = gz ? need : 0; }
        if (gz) {
            size_t n = gzip_buf(g_rle, len, gz);
            reply(c, 200, "OK", "application/octet-stream", gz, n, "Content-Encoding: gzip\r\n");
            return;
        }
    }
    reply(c, 200, "OK", "application/octet-stream", g_rle, len, NULL);
}

/* ------------------------------------------------------------- waveforms
 * GET /api/wave: the record phoenix holds, read as Quick Fetch reads it
 * (wave.c), in a child process. A record read pauses phoenix's acquisition
 * and holds its UI for the moment, so the page's reads are at least
 * WAVE_GAP_MS apart (whoever asks).
 *   fmt=raw   phoenix's own data: the 128-byte header, then the samples
 *             (the file Quick Save writes; workspace/tools/dsomod_wave.py)
 *   default   "DSOW": a 64-byte header, then each channel that is on (CH1
 *             first): count samples (int8), or m min/max pairs when the
 *             window [a, b) has more than max samples. pts = m (16..65536,
 *             default 2000), max (default 2 * pts). docs/WEB_API.md */
#define WAVE_GAP_MS   500
#define WEB_WAVE_TIME "/tmp/dsomod-web-wave"     /* lock + time of the last read */
#define DSOW_HDR      64

static int wave_turn(void)
{
    int fd = open(WEB_WAVE_TIME, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    while (flock(fd, LOCK_EX) && errno == EINTR) {}
    char b[24] = "";
    ssize_t r = pread(fd, b, sizeof b - 1, 0);
    long long last = r > 0 ? atoll(b) : 0, d = now_ms() - last;
    if (last > 0 && d >= 0 && d < WAVE_GAP_MS) usleep((useconds_t)(WAVE_GAP_MS - d) * 1000);
    return fd;
}

static void wave_done(int fd)
{
    if (fd < 0) return;
    char b[24];
    int n = snprintf(b, sizeof b, "%lld\n", now_ms());
    if (ftruncate(fd, 0) || pwrite(fd, b, (size_t)n, 0) < 0) {}
    close(fd);
}

typedef struct { int fd, started; } rawsink_t;
static int put_http(void *ctx, const void *p, size_t n)
{
    rawsink_t *s = ctx;
    if (p) return write_all(s->fd, p, n);
    char h[320];
    int k = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nContent-Type: application/octet-stream\r\n"
                     "Content-Disposition: attachment; filename=\"dsomod_wave.bin\"\r\nCache-Control: no-store\r\n"
                     "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n", n);
    s->started = 1;
    return write_all(s->fd, h, (size_t)k);
}

static void le16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

/* a segment of Acquire > Segments (seg.c): phoenix's record file */
static int read_seg(long i, char **buf, size_t *len)
{
    char p[64];
    snprintf(p, sizeof p, SEG_DIR "/%03ld.bin", i);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (n <= 0 || n > (64L << 20) || fseek(f, 0, SEEK_SET) || !(*buf = malloc((size_t)n))) { fclose(f); return -1; }
    if (fread(*buf, 1, (size_t)n, f) != (size_t)n) { free(*buf); fclose(f); return -1; }
    fclose(f);
    *len = (size_t)n;
    return 0;
}

static void api_wave(client_t *c, char *query)
{
    char v[24];
    long pts = 2000, max = -1, a = 0, b = -1, seg = 0;
    int raw = 0;
    if (query) {
        if (form_get(query, "seg", v, sizeof v)) seg = atol(v);
        if (form_get(query, "pts", v, sizeof v)) pts = atol(v);
        if (form_get(query, "max", v, sizeof v)) max = atol(v);
        if (form_get(query, "a", v, sizeof v)) a = atol(v);
        if (form_get(query, "b", v, sizeof v)) b = atol(v);
        if (form_get(query, "fmt", v, sizeof v)) {
            if (!strcmp(v, "raw")) raw = 1;
            else if (strcmp(v, "bin")) { reply_text(c, 400, "Bad Request", "fmt=bin or fmt=raw\n"); return; }
        }
    }
    if (pts < 16) pts = 16;
    if (pts > 65536) pts = 65536;
    if (max < 0) max = 2 * pts;
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) & ~O_NONBLOCK);
    struct timeval tv = { 20, 0 };
    setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char err[160];
    size_t total;
    long long t0 = now_ms();
    char *buf;
    size_t len;
    int rc = 0;
    if (seg) {                                 /* a kept segment: phoenix is not asked */
        if (read_seg(seg, &buf, &len)) { reply_text(c, 404, "Not Found", "no such segment (GET /api/seg lists them)\n"); return; }
        if (raw) {
            rawsink_t s = { c->fd, 0 };
            if (!put_http(&s, NULL, len)) put_http(&s, buf, len);
            free(buf);
            return;
        }
        goto parse;
    }
    int lk = wave_turn();
    if (raw) {
        rawsink_t s = { c->fd, 0 };
        int rc = wave_fetch(put_http, &s, &total, err, sizeof err);
        wave_done(lk);
        if (rc && !s.started) { char m[200]; snprintf(m, sizeof m, "%s\n", err); reply_text(c, 503, "Unavailable", m); }
        return;                                /* a short body tells the client it failed */
    }
    rc = wave_fetch_mem(&buf, &len, err, sizeof err);
    wave_done(lk);
parse:;
    wave_hdr_t w;
    if (rc || wave_parse(buf, len, &w, err, sizeof err)) {
        if (!rc) free(buf);
        char m[200]; snprintf(m, sizeof m, "%s\n", err);
        reply_text(c, 503, "Unavailable", m);
        return;
    }
    long long ms = now_ms() - t0;
    size_t n = w.n, wa = a < 0 ? 0 : (size_t)a, wb = b < 0 || (size_t)b > n ? n : (size_t)b;
    if (wa >= wb) { free(buf); reply_text(c, 416, "Range Not Satisfiable", "empty window (a, b)\n"); return; }
    size_t count = wb - wa, m = count;
    int dec = count > (size_t)max;
    if (dec) m = (size_t)pts < count ? (size_t)pts : count;
    uint8_t h[DSOW_HDR] = { 'D', 'S', 'O', 'W' };
    le16(h + 4, 1); le16(h + 6, DSOW_HDR);
    le32(h + 8, (uint32_t)n); le32(h + 12, (uint32_t)wa); le32(h + 16, (uint32_t)count); le32(h + 20, (uint32_t)m);
    le32(h + 24, (uint32_t)dec);
    memcpy(h + 28, &w.fs, 8); memcpy(h + 36, &w.tdiv, 8);
    for (int ch = 0; ch < 2; ch++) {
        float f = (float)w.vdiv[ch];
        memcpy(h + 44 + 4 * ch, &f, 4);
        le16(h + 52 + 2 * ch, (unsigned)(uint16_t)w.off[ch]);
    }
    h[56] = (uint8_t)(w.on[0] | w.on[1] << 1);
    h[57] = (uint8_t)w.run;                   /* phoenix's header bytes 29, 30, as sent */
    h[58] = (uint8_t)w.trig;
    size_t body = DSOW_HDR + (size_t)w.non * (dec ? 2 * m : m);
    char hd[256];
    int k = snprintf(hd, sizeof hd, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nContent-Type: application/octet-stream\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Wave-Ms: %lld\r\nConnection: close\r\n\r\n",
                     body, ms);
    int bad = write_all(c->fd, hd, (size_t)k) || write_all(c->fd, h, sizeof h);
    static int8_t o[4096];
    for (int ch = 0; ch < 2 && !bad; ch++) {
        if (!w.on[ch]) continue;
        size_t q = 0;
        for (size_t j = 0; j < m && !bad; j++) {
            if (!dec) o[q++] = wave_at(&w, ch, wa + j);
            else {
                size_t s = wa + (size_t)((uint64_t)j * count / m), e = wa + (size_t)((uint64_t)(j + 1) * count / m);
                int8_t lo = 127, hi = -128;
                for (size_t i = s; i < e; i++) { int8_t x = wave_at(&w, ch, i); if (x < lo) lo = x; if (x > hi) hi = x; }
                o[q++] = lo; o[q++] = hi;
            }
            if (q >= sizeof o - 1) { bad = write_all(c->fd, o, q); q = 0; }
        }
        if (q && !bad) bad = write_all(c->fd, o, q);
    }
    free(buf);
}

/* ------------------------------------------------------------------- arb
 * The generator's ARB1..ARB4 slots (D models; arb.c, docs/AWG.md). A slot
 * is 8192 bytes: 4096 u16 little endian, u = 0..4095, 2048 = 0 V.
 *   GET  /api/arb               JSON: the slots, Arb Slot's value, the shapes
 *   GET  /api/arb?slot=N        the slot's bytes (404: no file)
 *   GET  /api/arb?shape=KEY     a built-in shape, or ?expr=FORMULA [&raw=1]
 *                               a formula of x, made as the menu and "dsomod
 *                               arb write" make them; nothing is written
 *   POST /api/arb               slot=N&name=TEXT&d=BYTES (base64url): into
 *                               the slot, in a child (SCPI, a few seconds);
 *                               409 while the menu or the console writes */
#define ARB_BYTES 8192

static int slot_param(const char *s)
{
    return s[0] >= '1' && s[0] <= '4' && !s[1] ? s[0] - '0' : 0;
}

static void api_arb_get(client_t *c, const char *query)
{
    static uint8_t b[ARB_BYTES];
    char v[400], err[200];
    if (query && form_get(query, "slot", v, sizeof v)) {
        int n = slot_param(v);
        if (!n) { reply_text(c, 400, "Bad Request", "slot=1..4\n"); return; }
        int r = arb_slot_get(n, b, NULL, 0, NULL);
        if (r) {
            reply_text(c, 404, "Not Found", r > 0 ? "the slot has no file (never written)\n"
                                                  : "the slot's file is not in phoenix's format\n");
            return;
        }
        reply(c, 200, "OK", "application/octet-stream", b, sizeof b, NULL);
        return;
    }
    int shape = query && form_get(query, "shape", v, sizeof v);
    if (shape || (query && form_get(query, "expr", v, sizeof v))) {
        char r[8] = "";
        if (query) form_get(query, "raw", r, sizeof r);
        int clipped = 0;
        if (arb_render(shape ? v : NULL, shape ? NULL : v, r[0] == '1', b, &clipped, err, sizeof err)) {
            char m[220]; snprintf(m, sizeof m, "%s\n", err);
            reply_text(c, 422, "Unprocessable Entity", m);
            return;
        }
        char x[40]; snprintf(x, sizeof x, "X-Clipped: %d\r\n", clipped);
        reply(c, 200, "OK", "application/octet-stream", b, sizeof b, x);
        return;
    }
    sbuf_t s = {0};
    sb_add(&s, "{\"menu\":%d,\"busy\":%s,\"slots\":[", arb_menu_slot(), arb_busy() ? "true" : "false");
    for (int n = 1; n <= 4; n++) {
        char d[96]; int mine = 0;
        int r = arb_slot_get(n, NULL, d, sizeof d, &mine);
        sb_add(&s, "%s{\"state\":\"%s\",\"mine\":%s,\"desc\":", n > 1 ? "," : "",
               r == 0 ? "ok" : r > 0 ? "none" : "bad", mine ? "true" : "false");
        sb_str(&s, d);
        sb_add(&s, "}");
    }
    sb_add(&s, "],\"shapes\":[");
    const char *k, *nm, *w;
    for (int i = 0; arb_shape_at(i, &k, &nm, &w); i++) {
        sb_add(&s, "%s{\"key\":", i ? "," : ""); sb_str(&s, k);
        sb_add(&s, ",\"name\":"); sb_str(&s, nm);
        sb_add(&s, ",\"what\":"); sb_str(&s, w);
        sb_add(&s, "}");
    }
    sb_add(&s, "]}");
    reply_json(c, &s);
}

static void api_arb_put(client_t *c, char *body)
{
    static char d[ARB_BYTES / 3 * 4 + 16];
    static uint8_t b[ARB_BYTES + 2];
    char v[8], name[80], msg[200];
    int slot = form_get(body, "slot", v, sizeof v) ? slot_param(v) : 0;
    if (!slot) { reply_text(c, 400, "Bad Request", "slot=1..4\n"); return; }
    if (!form_get(body, "name", name, sizeof name)) name[0] = 0;
    if (!form_get(body, "d", d, sizeof d) || b64dec(d, (char *)b, sizeof b) != ARB_BYTES) {
        reply_text(c, 400, "Bad Request", "d: the slot's 8192 bytes, base64url\n");
        return;
    }
    int rc = arb_put(slot, b, name, msg, sizeof msg);
    if (rc) {
        char m[220]; snprintf(m, sizeof m, "%s\n", msg);
        if (rc == 1) reply_text(c, 409, "Conflict", m);
        else if (rc == 2) reply_text(c, 400, "Bad Request", m);
        else reply_text(c, 503, "Unavailable", m);
        return;
    }
    sbuf_t s = {0};
    sb_add(&s, "{\"msg\":"); sb_str(&s, msg); sb_add(&s, "}");
    reply_json(c, &s);
}

/* -------------------------------------------------------- logic analyzer
 * The analyzer on the front USB port (la.c, docs/LOGIC_ANALYZER.md).
 *   GET  /api/la   JSON: the analyzers plugged in, the rates the first one
 *                  can do (the others have fewer than an FX2), "hint" (none
 *                  is there, but a device that could be one), the
 *                  largest capture (half the free memory), busy (a capture
 *                  or the analyzer's screen holds it)
 *   POST /api/la   rate=HZ&n=SAMPLES&trig=T&pre=PCT&wait=S: one capture, in
 *                  a child. "DSOL": a 32-byte header, then the samples as
 *                  runs (u8 value, LEB128 length). Closing the connection
 *                  cancels the wait for the trigger. docs/WEB_API.md */
#define DSOL_HDR 32

static void api_la_get(client_t *c)
{
    la_dev_t d[8];
    int n = la_find(d, 8);
    sbuf_t s = {0};
    sb_add(&s, "{\"busy\":%s,\"max\":%d,\"rates\":[", la_busy() ? "true" : "false", la_max_samples());
    for (int i = 0, k = 0; i < la_nrates; i++)
        if (la_rate_fits(n > 0 ? d[0].kind : LA_FX2, la_rates[i])) sb_add(&s, "%s%u", k++ ? "," : "", (unsigned)la_rates[i]);
    sb_add(&s, "],\"devices\":[");
    for (int i = 0; i < n; i++) {
        sb_add(&s, "%s{\"port\":", i ? "," : ""); sb_str(&s, d[i].port);
        sb_add(&s, ",\"name\":"); sb_str(&s, d[i].name ? d[i].name : "");
        sb_add(&s, ",\"id\":\"%04x:%04x\",\"speed\":%d,\"fw\":%s,\"kingst\":%s,\"kind\":\"%s\"}", d[i].vid, d[i].pid, d[i].speed,
               d[i].lafw ? "true" : "false", d[i].kind == LA_KINGST ? "true" : "false",
               d[i].kind == LA_KINGST ? "kingst" : d[i].kind == LA_SLOGIC ? "slogic" : "fx2");
    }
    sb_add(&s, "]");
    const char *h = n ? NULL : la_hint();
    if (h) { sb_add(&s, ",\"hint\":"); sb_str(&s, h); }
    sb_add(&s, "}");
    reply_json(c, &s);
}

/* la_capture's progress: the page closed the connection (Stop) */
static int la_gone(void *ctx, int phase, uint64_t got)
{
    (void)phase; (void)got;
    char b;
    ssize_t r = recv(*(int *)ctx, &b, 1, MSG_PEEK | MSG_DONTWAIT);
    return r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);
}

static size_t leb128(uint8_t *o, uint32_t v)
{
    size_t k = 0;
    do { o[k] = v & 0x7f; v >>= 7; if (v) o[k] |= 0x80; k++; } while (v);
    return k;
}

static void api_la_capture(client_t *c, char *body)
{
    char v[40];
    la_cfg_t cfg = { .rate = 1000000, .samples = 1000000, .pre_pct = 10, .timeout_s = 10 };
    if (form_get(body, "rate", v, sizeof v)) cfg.rate = (uint32_t)strtoul(v, NULL, 10);
    if (form_get(body, "n", v, sizeof v)) cfg.samples = (uint32_t)strtoul(v, NULL, 10);
    if (form_get(body, "pre", v, sizeof v)) cfg.pre_pct = atoi(v);
    if (form_get(body, "wait", v, sizeof v)) cfg.timeout_s = atoi(v);
    int max = la_max_samples();
    const char *bad = NULL;
    if (form_get(body, "trig", v, sizeof v) && v[0] && la_parse_trigger(v, &cfg.trig))
        bad = "trig: conditions such as 0r or 2f,3=1 (r rise, f fall, e edge, =0 / =1 level)\n";
    else if (!la_rate_ok(cfg.rate)) bad = "rate: one of GET /api/la's rates\n";
    else if (cfg.samples < 16 || cfg.samples > (uint32_t)max) bad = "n: 16 up to GET /api/la's max (half the free memory)\n";
    else if (cfg.pre_pct < 0 || cfg.pre_pct > 90) bad = "pre: 0..90 %\n";
    else if (cfg.timeout_s < 1 || cfg.timeout_s > 60) bad = "wait: 1..60 s\n";
    if (bad) { reply_text(c, 400, "Bad Request", bad); return; }
    if (la_lock() < 0) {
        reply_text(c, 409, "Conflict", "the analyzer is in use (a capture, or its screen on the scope)\n");
        return;
    }
    uint8_t *buf = malloc(cfg.samples);
    if (!buf) { la_unlock(); reply_text(c, 503, "Unavailable", "out of memory\n"); return; }
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) & ~O_NONBLOCK);
    struct timeval tv = { 20, 0 };
    setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    la_res_t r;
    char err[200] = "";
    int fd = c->fd;
    long long t0 = now_ms();
    int rc = la_capture_again(&cfg, buf, &r, la_gone, &fd, err, sizeof err);
    la_unlock();                                    /* the samples are in buf */
    int partial = rc && r.stopped && r.n > 0;
    if (rc && !partial) {
        free(buf);
        if (la_gone(&fd, 0, 0)) return;                     /* the page went away */
        char m[220]; snprintf(m, sizeof m, "%s\n", err);
        reply_text(c, rc == 1 ? 504 : 503, rc == 1 ? "No Trigger" : "Unavailable", m);
        return;
    }
    uint32_t runs = 0;
    size_t len = 0;
    uint8_t t[8];
    for (uint32_t i = 0, j; i < r.n; i = j) {
        for (j = i + 1; j < r.n && buf[j] == buf[i]; j++) ;
        runs++;
        len += 1 + leb128(t, j - i);
    }
    uint8_t h[DSOL_HDR] = { 'D', 'S', 'O', 'L' };
    le16(h + 4, 1); le16(h + 6, DSOL_HDR);
    le32(h + 8, r.n); le32(h + 12, r.rate ? r.rate : cfg.rate); le32(h + 16, r.triggered ? r.trig : 0xffffffffu);
    le32(h + 20, (uint32_t)(r.triggered | (r.high_speed ? 2 : 0) | (partial ? 4 : 0)));
    le32(h + 24, runs); le32(h + 28, (uint32_t)(r.read_rate + 0.5));
    for (char *p = r.dev; *p; p++) if ((unsigned char)*p < 0x20 || *p == 0x7f) *p = ' ';
    for (char *p = err; *p; p++) if ((unsigned char)*p < 0x20 || *p == 0x7f) *p = ' ';
    char hd[700];
    int k = snprintf(hd, sizeof hd, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nContent-Type: application/octet-stream\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-LA-Device: %s\r\n"
                     "X-LA-Ms: %lld\r\nX-LA-Stream-Ms: %lld\r\n%s%s%sConnection: close\r\n\r\n",
                     DSOL_HDR + len, r.dev, now_ms() - t0, (long long)(r.secs_read * 1000 + 0.5),
                     partial ? "X-LA-Note: " : "", partial ? err : "", partial ? "\r\n" : "");
    if (k < 0 || k >= (int)sizeof hd || write_all(c->fd, hd, (size_t)k) || write_all(c->fd, h, sizeof h)) { free(buf); return; }
    static uint8_t o[65536];
    size_t q = 0;
    int fail = 0;
    for (uint32_t i = 0, j; i < r.n && !fail; i = j) {
        for (j = i + 1; j < r.n && buf[j] == buf[i]; j++) ;
        o[q++] = buf[i];
        q += leb128(o + q, j - i);
        if (q > sizeof o - 16) { fail = write_all(c->fd, o, q); q = 0; }
    }
    if (q && !fail) write_all(c->fd, o, q);
    free(buf);
}

/* -r: a request on port 80 goes to the same place on https:// (308 keeps a
 * POST a POST); the host as the browser named it, without its port */
static void redirect_https(client_t *c, const char *method, const char *path, const char *query, const char *hdrs)
{
    char host[96] = "", loc[300], extra[400];
    const char *h = hdr_get(hdrs, "Host");
    size_t n = 0;
    if (h && *h == '[') {                              /* [v6]:port */
        while (h[n] && h[n] != ']' && n < sizeof host - 2) n++;
        if (h[n] == ']') n++;
    } else while (h && h[n] && h[n] != ':' && h[n] != '\r' && h[n] != '\n' && n < sizeof host - 1) n++;
    if (h) memcpy(host, h, n);
    host[n] = 0;
    for (size_t i = 0; i < n; i++)
        if (!(isalnum((unsigned char)host[i]) || strchr(".-[]:", host[i]))) { host[0] = 0; break; }
    if (!host[0]) {                                    /* no usable Host: this socket's address */
        struct sockaddr_in a; socklen_t al = sizeof a;
        if (getsockname(c->fd, (struct sockaddr *)&a, &al) || !inet_ntop(AF_INET, &a.sin_addr, host, sizeof host))
            snprintf(host, sizeof host, "dsomod.local");
    }
    char port[8] = "";
    if (g_tport != 443) snprintf(port, sizeof port, ":%d", g_tport);
    snprintf(loc, sizeof loc, "https://%s%s%.150s%s%.100s", host, port, path, query ? "?" : "", query ? query : "");
    for (char *q = loc; *q; q++) if (*q == '\r' || *q == '\n') *q = 0;
    snprintf(extra, sizeof extra, "Location: %s\r\n", loc);
    int get = !strcmp(method, "GET") || !strcmp(method, "HEAD");
    const char *m = "this scope answers on https:// only\n";
    reply(c, get ? 301 : 308, get ? "Moved Permanently" : "Permanent Redirect", "text/plain", m, strlen(m), extra);
}

/* ---------------------------------------------- the spectrum analyzer (spec*.c) */
#define SPEC_TRACE_FILE "/tmp/dsomod-spec.trace"      /* SPEC_TRACE in spec.h */
static void spec_answer(client_t *c, int code, const char *status, int ok, const char *err)
{
    sbuf_t s = {0};
    sb_add(&s, "{\"ok\":%s", ok ? "true" : "false");
    if (err) { sb_add(&s, ",\"error\":"); sb_str(&s, err); }
    sb_add(&s, "}");
    reply(c, code, status, "application/json", s.b ? s.b : "{}", s.b ? s.n : 2, NULL);
    free(s.b);
}

static void api_spec_get(client_t *c)
{
    char *j = spec_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static void api_spec_post(client_t *c, char *body)          /* in a child */
{
    char key[64], val[256], msg[128] = "";
    if (!feature_on("SPECTRUM")) { spec_answer(c, 409, "Conflict", 0, "the SPECTRUM feature is off"); return; }
    if (!form_get(body, "key", key, sizeof key) || !key[0]) {
        spec_answer(c, 400, "Bad Request", 0, "key=KEY&value=VALUE");
        return;
    }
    if (!form_get(body, "value", val, sizeof val)) val[0] = 0;
    int r = spec_post(key, val, msg, sizeof msg);
    if (!r) spec_answer(c, 200, "OK", 1, NULL);
    else if (r == -3) spec_answer(c, 409, "Conflict", 0, msg[0] ? msg : "cannot do that now");
    else spec_answer(c, 400, "Bad Request", 0, msg[0] ? msg : "bad key or value");
}

/* the job rewrites it once a second (renamed into place): one read is enough.
 * The file stays in /tmp when the job ends: only served while it runs */
static void api_spec_trace(client_t *c)
{
    if (!spec_busy()) { reply_text(c, 404, "Not Found", "no trace (the spectrum job is off)\n"); return; }
    int fd = open(SPEC_TRACE_FILE, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) { reply_text(c, 404, "Not Found", "no trace yet\n"); return; }
    if (fstat(fd, &st) || st.st_size < 64 || st.st_size > 1 << 20) {
        close(fd);
        reply_text(c, 404, "Not Found", "no trace\n");
        return;
    }
    char *b = malloc((size_t)st.st_size);
    ssize_t n = b ? read(fd, b, (size_t)st.st_size) : -1;
    close(fd);
    if (n < 64) { free(b); reply_text(c, 404, "Not Found", "no trace\n"); return; }
    reply(c, 200, "OK", "application/octet-stream", b, (size_t)n, NULL);
    free(b);
}

/* ------------------------------------------------------------- receiver
 * GET  /api/sdr          JSON: what it hears (sdr_json); ?listen=1: the page
 *                        plays the sound (the scope's screen shows WEB)
 * GET  /api/sdr/audio?n=N   piece N of the sound, a WAV file (the last eight are kept)
 * POST /api/sdr          name=NAME&value=VALUE as in "dsomod sdr set", "do",
 *                        or name=open&value=1|0, rtl: with an RTL-SDR stick */
static void api_sdr_get(client_t *c, const char *query)
{
    if (query && strstr(query, "listen=1")) {
        int fd = open("/tmp/dsomod-sdr.web", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) { if (write(fd, "1", 1)) {} close(fd); }
    }
    char *j = sdr_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static void api_sdr_audio(client_t *c, const char *query)
{
    const char *q = query ? strstr(query, "n=") : NULL;
    char path[48];
    struct stat st;
    snprintf(path, sizeof path, "/tmp/dsomod-sdr-%lu.wav", q ? strtoul(q + 2, NULL, 10) % 8 : 0);
    int fd = q && sdr_busy() ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0 || fstat(fd, &st) || st.st_size < 44 || st.st_size > 1 << 20) {
        if (fd >= 0) close(fd);
        reply_text(c, 404, "Not Found", "no such piece\n");
        return;
    }
    char *b = malloc((size_t)st.st_size);
    ssize_t n = b ? read(fd, b, (size_t)st.st_size) : -1;
    close(fd);
    if (n < 44) reply_text(c, 404, "Not Found", "no such piece\n"); else reply(c, 200, "OK", "audio/wav", b, (size_t)n, NULL);
    free(b);
}

static void api_sdr_post(client_t *c, char *body)           /* in a child */
{
    char name[16], val[32], msg[128] = "";
    if (!form_get(body, "name", name, sizeof name) || !form_get(body, "value", val, sizeof val) || !name[0] || !val[0]) {
        reply_text(c, 400, "Bad Request", "name=NAME&value=VALUE\n");
        return;
    }
    if (!strcmp(name, "open")) {
        if (val[0] == '0') sdr_close();
        else if (!scpi_available() || sdr_start(!strcmp(val, "rtl"))) { reply_text(c, 409, "Conflict", "SDR: phoenix's SCPI hook is not running\n"); return; }
        reply_text(c, 200, "OK", "ok\n");
        return;
    }
    if (sdr_tell(name, val, msg, sizeof msg - 1)) { strcat(msg, "\n"); reply_text(c, 400, "Bad Request", msg); }
    else reply_text(c, 200, "OK", "ok\n");
}

/* ------------------------------------------------------------------ DAB
 * GET  /api/dab          JSON: the blocks and their stations (dab_json)
 * GET  /api/dab/audio?n=N   piece N of the station's sound (the last 16 are
 *                        kept): N, four bytes, the highest first; then AAC
 *                        units, each with four bytes in front: its
 *                        length (two, 0: it did not come right), how it is
 *                        coded, how many there are in a superframe (120 ms)
 * GET  /api/dab/audio    without n: all of them as they come, until the page
 *                        closes it: a letter and a length (three bytes),
 *                        then S: what plays, as "play" in /api/dab, or
 *                        null; or A: a piece as above
 * GET  /aac.wasm         the page's decoder for them (../faad2)
 * POST /api/dab          name=NAME&value=VALUE as in "dsomod dab set", or
 *                        name=open&value=1|0 */
static unsigned char *dab_sound_piece(unsigned long n, size_t *len)       /* malloc'd; NULL: it is not there */
{
    char path[48];
    struct stat st;
    snprintf(path, sizeof path, "/tmp/dsomod-dab-%lu.aac", n % 16);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    unsigned char *b = NULL, h[4];
    if (fd < 0) return NULL;
    if (read(fd, h, 4) == 4 && n == ((unsigned long)h[0] << 24 | (unsigned long)h[1] << 16 | (unsigned long)h[2] << 8 | h[3])     /* (its number is in front) */
        && !fstat(fd, &st) && st.st_size > 7 && st.st_size < 1 << 17 && (b = malloc((size_t)st.st_size + 4))) {
        memcpy(b + 4, h, 4);                    /* (room for a letter and a length in front) */
        if (read(fd, b + 8, (size_t)st.st_size - 4) != (ssize_t)st.st_size - 4) { free(b); b = NULL; }
        *len = (size_t)st.st_size;
    }
    close(fd);
    if (b && utimensat(AT_FDCWD, DAB_EAR, NULL, 0) && (fd = open(DAB_EAR, O_WRONLY | O_CREAT | O_CLOEXEC, 0600)) >= 0) close(fd);      /* somebody listens (dab_job.c) */
    return b;
}

/* "play" out of DAB's status: its text ({...}), its number and its newest piece. 0: nothing plays */
static size_t dab_plays(char *out, size_t max, unsigned long *run, unsigned long *piece)
{
    char *j = dab_json(), *p = j ? strstr(j, "\"play\":{") : NULL, *q;
    size_t n = 0;
    if (p) {
        int str = 0;
        for (q = p += 7; *q; q++) {
            if (*q == '\\' && q[1]) q++;
            else if (*q == '"') str = !str;
            else if (*q == '}' && !str) { n = (size_t)(q + 1 - p); break; }
        }
        if (n >= max) n = 0;
        if (n) {
            memcpy(out, p, n); out[n] = 0;
            q = strstr(out, "\"run\":"); *run = q ? strtoul(q + 6, NULL, 10) : 0;
            q = strstr(out, "\"piece\":"); *piece = q ? strtoul(q + 8, NULL, 10) : 0;
        }
    }
    free(j);
    return n;
}

/* What the radio and the cable send is heard by the antenna (measured on a real scope: five times as many errors with a page that asked for
 * each piece). So all goes in one connection, and only between two of the records that the station is read with: those are at cut_due */
static void between(const spec_shm_t *s)
{
    for (int i = 0; s && i < 40; i++) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        uint32_t per = (uint32_t)(s->dreq.per / (s->dreq.ncut > 0 ? s->dreq.ncut : 1)), len = (uint32_t)s->dreq.len_us + 300;
        int32_t d = (int32_t)((uint32_t)((int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000) - s->cut_due);
        if (d > 500000 || d < -500000 || per < 12000 || len > per / 2) return;      /* none are taken */
        uint32_t at = (uint32_t)(d + (int32_t)per * 50) % per;
        if (at >= len && at < per / 2) return;
        usleep(1000);
    }
}

static int dab_send(client_t *c, const spec_shm_t *s, unsigned char *b, char kind, size_t n)      /* b: four bytes more in front */
{
    b[0] = (unsigned char)kind; b[1] = (unsigned char)(n >> 16); b[2] = (unsigned char)(n >> 8); b[3] = (unsigned char)n;
    between(s);
    return write_all(c->fd, b, n + 4);
}

static void api_dab_live(client_t *c, char *query)      /* in a child */
{
    static const char H[] = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
    static unsigned char st[600];
    unsigned long run = 0, was = ~0ul, piece = 0, got = 0;
    int fd = open(SPEC_SHM, O_RDONLY | O_CLOEXEC), one = 1, told = 1 << 20;
    const spec_shm_t *s = fd >= 0 ? mmap(NULL, sizeof *s, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    struct stat is;
    struct timeval tv = { 10, 0 };
    (void)query;
    if (s == MAP_FAILED || fstat(fd, &is) || is.st_size < (off_t)sizeof *s || s->version != SPEC_VERSION) s = NULL;
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) & ~O_NONBLOCK);
    setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(c->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setpriority(PRIO_PROCESS, 0, -10);                  /* little to do, but in time: the player beside it needs most of the processor */
    if (write_all(c->fd, H, sizeof H - 1)) return;
    for (int k = 0; !la_gone(&c->fd, 0, 0); k++) {
        if (k % 8 == 0) {                               /* three times a second: what plays */
            size_t n = dab_plays((char *)st + 4, sizeof st - 4, &run, &piece);
            if (!n) { run = 0; memcpy(st + 4, "null", n = 4); if (!dab_busy()) { dab_send(c, s, st, 'S', n); return; } }
            told += 8;
            if (run != was || told > 48) {              /* another station, or two seconds later */
                if (run != was) got = piece ? piece - 1 : 0;
                was = run; told = 0;
                if (dab_send(c, s, st, 'S', n)) return;
            }
            if (piece > got + 12) got = piece - 1;
        }
        size_t n = 0;
        unsigned char *b = run ? dab_sound_piece(got + 1, &n) : NULL;
        if (!b) { usleep(40000); continue; }
        int bad = dab_send(c, s, b, 'A', n);
        free(b);
        if (bad) return;
        got++;
    }
}

static void api_dab_audio(client_t *c, const char *query)
{
    const char *q = query ? strstr(query, "n=") : NULL;
    if (!q) {
        int live = 0;
        for (int i = 0; i < MAX_KIDS; i++) live += g_kid[i] && g_kid_live[i];
        if (!dab_busy()) { reply_text(c, 409, "Conflict", "DAB is not open\n"); return; }
        if (live >= 3) { reply_text(c, 503, "Busy", "three pages listen already\n"); return; }
        in_child(c, api_dab_live, NULL);
        if (c->handed) g_kid_live[c->slot] = 1;
        return;
    }
    size_t n;
    unsigned char *b = dab_busy() ? dab_sound_piece(strtoul(q + 2, NULL, 10), &n) : NULL;
    if (!b) reply_text(c, 404, "Not Found", "no such piece\n");
    else reply(c, 200, "OK", "application/octet-stream", b + 4, n, NULL);
    free(b);
}

/* GET  /api/saver   JSON: the settings, whether it is on, the last weather (saver_json)
 * POST /api/saver   name=NAME&value=VALUE as in "dsomod saver set", show=1|0, or
 *                   city=NAME (empty: none; asks the internet, up to half a minute) */
static void measures(void)              /* somebody measures over the web: no screen saver now */
{
    static time_t last;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (last && t.tv_sec - last < 5) return;
    last = t.tv_sec;
    int fd = open(WEB_MEASURES, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    dprintf(fd, "%ld\n", (long)t.tv_sec);
    close(fd);
}
static void api_saver_get(client_t *c)
{
    char *j = saver_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}
static void api_saver_post(client_t *c, char *body)         /* in a child */
{
    char name[16], val[80] = "", msg[160] = "";
    if (!form_get(body, "name", name, sizeof name) || !name[0]) { reply_text(c, 400, "Bad Request", "name=NAME&value=VALUE\n"); return; }
    form_get(body, "value", val, sizeof val);
    int r = saver_set(name, val, msg, sizeof msg - 2);
    if (!msg[0]) snprintf(msg, sizeof msg, "%s", r ? "Screen saver: phoenix's hooks are not running" : "ok");
    strcat(msg, "\n");
    reply_text(c, r ? 400 : 200, r ? "Bad Request" : "OK", msg);
}
static void api_dab_get(client_t *c)
{
    char *j = dab_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static void api_dab_post(client_t *c, char *body)           /* in a child */
{
    char name[16], val[32], msg[128] = "";
    if (!form_get(body, "name", name, sizeof name) || !form_get(body, "value", val, sizeof val) || !name[0] || !val[0]) {
        reply_text(c, 400, "Bad Request", "name=NAME&value=VALUE\n");
        return;
    }
    if (!strcmp(name, "open")) {
        if (val[0] == '0') dab_close();
        else if (!scpi_available() || dab_start()) { reply_text(c, 409, "Conflict", "DAB: phoenix's SCPI hook is not running\n"); return; }
        reply_text(c, 200, "OK", "ok\n");
        return;
    }
    if (dab_tell(name, val, msg, sizeof msg - 1)) { strcat(msg, "\n"); reply_text(c, 400, "Bad Request", msg); }
    else reply_text(c, 200, "OK", "ok\n");
}

/* ------------------------------------------------------------------- TV
 * GET  /api/tv           JSON: what it receives (tv_json); ?live=1: the page
 *                        plays its sound and shows its picture (the job makes
 *                        them only then)
 * GET  /api/tv/audio?n=N piece N of the sound, a WAV file (the last eight are kept)
 * GET  /api/tv/frame     the picture, a BMP of 600 x 576 (composite video: 486, 288, 243; 16 bits), once a second
 * POST /api/tv           name=NAME&value=VALUE as in "dsomod tv set", or
 *                        name=open&value=1|0 */
static void api_tv_get(client_t *c, const char *query)
{
    if (query && strstr(query, "live=1")) {
        int fd = open("/tmp/dsomod-tv.web", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) { if (write(fd, "1", 1)) {} close(fd); }
    }
    char *j = tv_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static void api_tv_file(client_t *c, const char *path, const char *type, off_t least)
{
    struct stat st;
    int fd = tv_busy() ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0 || fstat(fd, &st) || st.st_size < least || st.st_size > 1 << 20) {
        if (fd >= 0) close(fd);
        reply_text(c, 404, "Not Found", "not there\n");
        return;
    }
    char *b = malloc((size_t)st.st_size);
    ssize_t n = b ? read(fd, b, (size_t)st.st_size) : -1;
    close(fd);
    if (n < least) reply_text(c, 404, "Not Found", "not there\n"); else reply(c, 200, "OK", type, b, (size_t)n, NULL);
    free(b);
}

static void api_tv_audio(client_t *c, const char *query)
{
    const char *q = query ? strstr(query, "n=") : NULL;
    char path[48];
    snprintf(path, sizeof path, "/tmp/dsomod-tv-%lu.wav", q ? strtoul(q + 2, NULL, 10) % 8 : 0);
    if (!q) { reply_text(c, 404, "Not Found", "n=N\n"); return; }
    api_tv_file(c, path, "audio/wav", 44);
}

static void api_tv_post(client_t *c, char *body)            /* in a child */
{
    char name[16], val[32], msg[128] = "";
    if (!form_get(body, "name", name, sizeof name) || !form_get(body, "value", val, sizeof val) || !name[0] || !val[0]) {
        reply_text(c, 400, "Bad Request", "name=NAME&value=VALUE\n");
        return;
    }
    if (!strcmp(name, "open")) {
        if (val[0] == '0') tv_close();
        else if (!scpi_available() || tv_start()) { reply_text(c, 409, "Conflict", "TV: phoenix's SCPI hook is not running\n"); return; }
        reply_text(c, 200, "OK", "ok\n");
        return;
    }
    if (tv_tell(name, val, msg, sizeof msg - 1)) { strcat(msg, "\n"); reply_text(c, 400, "Bad Request", msg); }
    else reply_text(c, 200, "OK", "ok\n");
}

/* --------------------------------------------------------------- camera
 * GET  /api/cam          JSON: the camera's screen, the pictures saved in the scope (cam_json)
 * GET  /api/cam/picture  the camera's last picture (JPEG); ?n=cam_001.jpg: a saved one
 * POST /api/cam          do=open|close|freeze|live|save|zoom1|zoom2|zoom4|turn */
static void api_cam_get(client_t *c)
{
    char *j = cam_json();
    if (!j) { reply_text(c, 500, "Internal Server Error", "no memory\n"); return; }
    reply(c, 200, "OK", "application/json", j, strlen(j), NULL);
    free(j);
}

static void api_cam_picture(client_t *c, const char *query)
{
    size_t n = 0;
    char name[24] = "";
    if (query && !strncmp(query, "n=", 2)) { snprintf(name, sizeof name, "%.23s", query + 2); name[strcspn(name, "&")] = 0; }
    uint8_t *d = cam_file(name[0] ? name : NULL, &n);
    if (!d) { reply_text(c, 404, "Not Found", "no such picture\n"); return; }
    reply(c, 200, "OK", "image/jpeg", d, n, NULL);
    free(d);
}

static void api_cam_post(client_t *c, char *body)           /* in a child */
{
    char what[16], msg[128] = "";
    if (!form_get(body, "do", what, sizeof what)) { reply_text(c, 400, "Bad Request", "do=open, close, freeze, live, save, zoom1, zoom2, zoom4 or turn\n"); return; }
    if (!strcmp(what, "open")) {
        int fd = cam_busy() ? -2 : open(CAM_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd == -1) { reply_text(c, 500, "Internal Server Error", "cannot open it\n"); return; }
        if (fd >= 0) close(fd);
    } else if (cam_tell(what, msg, sizeof msg - 1)) { strcat(msg, "\n"); reply_text(c, 409, "Conflict", msg); return; }
    reply_text(c, 200, "OK", "ok\n");
}

/* one complete request in c->in (headers end at hend, body follows) */
static void handle(client_t *c, char *hend, int blen)
{
    char *body = hend + 4;
    body[blen] = 0;
    *hend = 0;
    char *sp1 = strchr(c->in, ' '), *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
    char *eol = strchr(c->in, '\n');
    if (!sp1 || !sp2 || (eol && sp2 > eol)) { reply_text(c, 400, "Bad Request", "bad request\n"); c->keep = 0; return; }
    *sp1 = 0; *sp2 = 0;
    const char *method = c->in;
    char *path = sp1 + 1, *query = strchr(path, '?');
    if (query) *query++ = 0;
    const char *hdrs = eol ? eol + 1 : "";
    const char *conn = hdr_get(hdrs, "Connection");
    c->keep = !(conn && !strncasecmp(conn, "close", 5)) && strstr(sp2 + 1, "HTTP/1.1");

    if (g_redirect && g_tls_ls >= 0 && !c->tls && (ntohl(c->ip) >> 24) != 127) {
        redirect_https(c, method, path, query, hdrs);  /* before the login: no password in clear */
        return;
    }
    if (fail_blocked(c->ip)) { reply_text(c, 429, "Too Many Requests", "wait 30 s\n"); c->keep = 0; return; }
    load_password();
    const char *cred = hdr_get(hdrs, "Authorization");
    int ok = auth_ok(cred);
    if (cred) fail_note(c->ip, ok, cred);
    if (!ok) {
        const char *m = "password needed (dsomod menu: Network)\n";
        reply(c, 401, "Unauthorized", "text/plain", m, strlen(m),
              "WWW-Authenticate: Basic realm=\"dsomod scope\", charset=\"UTF-8\"\r\n");
        return;
    }
    int get = !strcmp(method, "GET"), post = !strcmp(method, "POST");
    if (post) {
        const char *x = hdr_get(hdrs, "X-DSO");
        if (!x || *x != '1') { reply_text(c, 403, "Forbidden", "missing X-DSO header\n"); return; }
    }
    /* the default password: nothing but the page's "set a new password" */
    if (g_default && !(get && (!strcmp(path, "/") || !strcmp(path, "/api/status"))) &&
        !(post && !strcmp(path, "/api/password"))) {
        reply_text(c, 403, "Forbidden", "set a new password first (the default one is still in use)\n");
        return;
    }
    if (get && !strcmp(path, "/")) {
        static uint8_t *gz;                    /* the page, compressed once */
        static size_t gzn;
        const char *ae = hdr_get(hdrs, "Accept-Encoding");
        if (!gz && (gz = malloc((sizeof WEB_HTML) * 9 / 8 + 64)))
            gzn = gzip_buf((const uint8_t *)WEB_HTML, sizeof WEB_HTML - 1, gz);
        if (gz && ae && strstr(ae, "gzip"))
            reply(c, 200, "OK", "text/html; charset=utf-8", gz, gzn, "Content-Encoding: gzip\r\n");
        else
            reply(c, 200, "OK", "text/html; charset=utf-8", WEB_HTML, sizeof WEB_HTML - 1, NULL);
    }
    else if (get && !strcmp(path, "/api/screen")) api_screen(c, query, hdrs);
    else if (get && !strcmp(path, "/api/status")) api_status(c);
    else if (get && !strcmp(path, "/api/colors")) api_colors_get(c);
    else if (post && !strcmp(path, "/api/colors")) api_colors_set(c, body);
    else if (post && !strcmp(path, "/api/key")) api_key(c, body);
    else if (get && !strcmp(path, "/api/display")) api_display_get(c);
    else if (post && !strcmp(path, "/api/display")) api_display_set(c, body);
    else if (post && !strcmp(path, "/api/restart")) api_restart(c);
    else if (post && !strcmp(path, "/api/term")) api_term_open(c, body);
    else if (post && !strcmp(path, "/api/term/in")) api_term_in(c, query, body, blen);
    else if (post && !strcmp(path, "/api/password")) api_password(c, body);
    else if (post && !strcmp(path, "/api/scpi")) in_child(c, api_scpi, body);
    else if (post && !strcmp(path, "/api/scpi/batch")) in_child(c, api_scpi_batch, body);
    else if (get && !strcmp(path, "/api/meas")) { measures(); in_child(c, api_meas, query); }
    else if (get && !strcmp(path, "/api/wave")) { measures(); in_child(c, api_wave, query); }
    else if (get && !strcmp(path, "/api/arb")) api_arb_get(c, query);
    else if (post && !strcmp(path, "/api/arb")) in_child(c, api_arb_put, body);
    else if (get && !strcmp(path, "/api/la")) api_la_get(c);
    else if (get && !strcmp(path, "/api/features")) api_features_get(c);
    else if (post && !strcmp(path, "/api/features")) api_features_set(c, body);
    else if (get && !strcmp(path, "/api/menu")) in_child(c, api_menu_get, query);
    else if (post && !strcmp(path, "/api/menu")) in_child(c, api_menu_run, body);
    else if (get && !strcmp(path, "/api/clock")) api_clock_get(c);
    else if (post && !strcmp(path, "/api/clock")) in_child(c, api_clock_set, body);
    else if (get && !strcmp(path, "/api/seg")) api_seg_get(c);
    else if (get && !strcmp(path, "/api/spec")) api_spec_get(c);
    else if (post && !strcmp(path, "/api/spec")) in_child(c, api_spec_post, body);
    else if (get && !strcmp(path, "/api/spec/trace")) api_spec_trace(c);
    else if (get && !strcmp(path, "/api/sdr")) api_sdr_get(c, query);
    else if (get && !strcmp(path, "/api/sdr/audio")) api_sdr_audio(c, query);
    else if (post && !strcmp(path, "/api/sdr")) in_child(c, api_sdr_post, body);
    else if (get && !strcmp(path, "/api/dab")) api_dab_get(c);
    else if (get && !strcmp(path, "/api/saver")) api_saver_get(c);
    else if (post && !strcmp(path, "/api/saver")) in_child(c, api_saver_post, body);
    else if (get && !strcmp(path, "/aac.wasm")) reply(c, 200, "OK", "application/wasm", WEB_AAC, sizeof WEB_AAC, "Content-Encoding: gzip\r\n");
    else if (get && !strcmp(path, "/api/dab/audio")) api_dab_audio(c, query);
    else if (post && !strcmp(path, "/api/dab")) in_child(c, api_dab_post, body);
    else if (get && !strcmp(path, "/api/tv")) api_tv_get(c, query);
    else if (get && !strcmp(path, "/api/tv/audio")) api_tv_audio(c, query);
    else if (get && !strcmp(path, "/api/tv/frame")) api_tv_file(c, "/tmp/dsomod-tv.bmp", "image/bmp", 66);
    else if (post && !strcmp(path, "/api/tv")) in_child(c, api_tv_post, body);
    else if (get && !strcmp(path, "/api/cam")) api_cam_get(c);
    else if (get && !strcmp(path, "/api/cam/picture")) api_cam_picture(c, query);
    else if (post && !strcmp(path, "/api/cam")) in_child(c, api_cam_post, body);
    else if (post && !strcmp(path, "/api/seg")) in_child(c, api_seg_set, body);
    else if ((get || post) && !strcmp(path, "/api/ext") && !feature_on("EXT"))
        reply_text(c, 403, "Forbidden", "the experimental feature EXT is off (dsomod feature on EXT)\n");
    else if (get && !strcmp(path, "/api/ext")) in_child(c, api_ext_get, query);
    else if (post && !strcmp(path, "/api/ext")) in_child(c, api_ext_set, body);
    else if (post && !strcmp(path, "/api/la")) in_child(c, api_la_capture, body);
    else if ((get || post) && (!strcmp(path, "/api/plugins") || !strncmp(path, "/plugins/", 9)) && !feature_on("PLUGINS"))
        reply_text(c, 403, "Forbidden", "the experimental feature PLUGINS is off (dsomod feature on PLUGINS)\n");
    else if (get && !strcmp(path, "/api/plugins")) api_plugins_get(c);
    else if (post && !strcmp(path, "/api/plugins") && query && strstr(query, "up=")) api_plugins_upload(c, query, body, blen);
    else if (post && !strcmp(path, "/api/plugins")) in_child(c, api_plugins_set, body);
    else if (get && !strncmp(path, "/plugins/", 9)) plugin_file(c, path);
    else if (get || post) reply_text(c, 404, "Not Found", "not found\n");
    else { reply_text(c, 405, "Method Not Allowed", "GET or POST\n"); c->keep = 0; }
}

/* returns 1 when a whole request was handled */
static int try_request(client_t *c)
{
    c->in[c->inlen] = 0;
    char *hend = strstr(c->in, "\r\n\r\n");
    if (!hend) {
        if (c->inlen >= REQ_MAX) { reply_text(c, 431, "Too Large", "headers too large\n"); c->keep = 0; return 1; }
        return 0;
    }
    char save = hend[0]; hend[0] = 0;
    const char *cl = hdr_get(strchr(c->in, '\n') ? strchr(c->in, '\n') + 1 : "", "Content-Length");
    hend[0] = save;
    long blen = cl ? strtol(cl, NULL, 10) : 0;
    int hlen = (int)(hend - c->in) + 4;
    if (blen < 0 || hlen + blen > REQ_MAX) { reply_text(c, 413, "Too Large", "body too large\n"); c->keep = 0; return 1; }
    if (c->inlen < hlen + blen) return 0;
    int extra = c->inlen - hlen - (int)blen;
    char rest[REQ_MAX + 1];
    if (extra > 0) memcpy(rest, c->in + hlen + blen, extra);   /* pipelined next request */
    c->paced = sdr_busy();
    c->next = 0;
    handle(c, hend, (int)blen);
    if (c->handed) { client_close(c); return 1; }  /* a child answers this one */
    if (extra > 0) memcpy(c->in, rest, extra);
    c->inlen = extra > 0 ? extra : 0;
    return 1;
}

static void client_close(client_t *c)
{
    if (c->fd >= 0) close(c->fd);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}

/* While the receiver streams without gaps, the FPGA's small memory has to be emptied every few ms. A piece of its sound
 * in one go is some 60 packets, and the kernel makes them one after the other in an interrupt: up to 10 ms on a real
 * scope in which no program runs, and the sound had a gap. So answers go out three packets at a time then */
#define PACE_BYTES 4344
#define PACE_MS    8

static volatile sig_atomic_t g_stop;
static void on_term(int s) { g_stop = s; }
static void on_chld(int s) { (void)s; }         /* wakes poll(): reap at once */
static void on_crash(int s)
{
    static const char m[] = "web: crashed (signal ";
    char b[sizeof m + 8];
    memcpy(b, m, sizeof m - 1);
    int n = sizeof m - 1;
    if (s >= 10) b[n++] = '0' + s / 10;
    b[n++] = '0' + s % 10; b[n++] = ')'; b[n++] = '\n';
    if (write(2, b, n) < 0) {}
    _exit(128 + s);
}

int cmd_web(int argc, char **argv)
{
    int port = 80, sport = 5025, tport = 0, redir = 0, cert = 0, renew = 0;
    const char *pidfile = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) sport = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) tport = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-r")) redir = 1;
        else if (!strcmp(argv[i], "-x")) g_term_on = 1;
        else if (!strcmp(argv[i], "--cert")) cert = 1;
        else if (!strcmp(argv[i], "--new")) renew = 1;
        else if (!strcmp(argv[i], "-P") && i + 1 < argc) pidfile = argv[++i];
        else {
            fprintf(stderr, "usage: dsomod web [-p PORT] [-s SCPI_PORT, 0 = off] [-t HTTPS_PORT, 0 = off [-r]] [-x] [-P PIDFILE]\n"
                            "                  (-x: with the Terminal tab, a root shell)\n"
                            "       dsomod web --cert [--new]   the HTTPS certificate (--new: make a new self-signed one)\n");
            return 2;
        }
    }
    if (cert) return tls_cert_cmd(renew);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGHUP, on_term);
    signal(SIGCHLD, on_chld);
    signal(SIGSEGV, on_crash);
    signal(SIGBUS, on_crash);
    signal(SIGILL, on_crash);
    signal(SIGABRT, on_crash);
    load_password();
    if (!g_password[0]) return 1;

    int ls = g_ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = INADDR_ANY };
    if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 8)) {
        fprintf(stderr, "web: port %d: %s\n", port, strerror(errno));
        return 1;
    }
    fcntl(ls, F_SETFL, O_NONBLOCK);
    if (sport > 0 && sport < 65536 && sport != port && (g_sls = scpi_tcp_listen(sport)) >= 0) g_sport = sport;
    if (tport > 0 && tport < 65536 && tport != port && tport != g_sport) {
        char err[200];
        if (tls_setup(err, sizeof err)) fprintf(stderr, "web: https: %s (no HTTPS)\n", err);
        else if ((g_tls_ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0)) >= 0) {
            struct sockaddr_in ta = { .sin_family = AF_INET, .sin_port = htons(tport), .sin_addr.s_addr = INADDR_ANY };
            setsockopt(g_tls_ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
            if (bind(g_tls_ls, (struct sockaddr *)&ta, sizeof ta) || listen(g_tls_ls, 8)) {
                fprintf(stderr, "web: https: port %d: %s\n", tport, strerror(errno));
                close(g_tls_ls); g_tls_ls = -1;
            } else {
                fcntl(g_tls_ls, F_SETFL, O_NONBLOCK);
                g_tport = tport; g_redirect = redir;
                fprintf(stderr, "web: https on port %d%s, %s certificate, SHA-256 %s\n", tport,
                        redir ? " (port 80 sends there)" : "", tls_source(), tls_fingerprint());
                tls_spawn();
            }
        }
    }
    if (pidfile) { FILE *f = fopen(pidfile, "w"); if (f) { fprintf(f, "%d\n", (int)getpid()); fclose(f); } }
    fprintf(stderr, "web: listening on port %d\n", port);
    plugin_event("network-up", NULL);           /* the scope has an address */
    for (int i = 0; i < MAX_CLIENTS; i++) { memset(&g_cl[i], 0, sizeof g_cl[i]); g_cl[i].fd = -1; }

    while (!g_stop) {
        if (g_tls_ls >= 0 && !g_tls_pid && now_ms() >= g_tls_next) tls_spawn();
        struct pollfd pf[MAX_CLIENTS + 3];
        int map[MAX_CLIENTS + 3], n = 0, soon = 1000;
        long long now = 0;
        pf[n].fd = ls; pf[n].events = POLLIN; map[n++] = -1;
        if (g_sls >= 0) { pf[n].fd = g_sls; pf[n].events = POLLIN; map[n++] = -2; }
        if (g_tls_ls >= 0) { pf[n].fd = g_tls_ls; pf[n].events = POLLIN; map[n++] = -3; }
        for (int i = 0; i < MAX_CLIENTS; i++) {
            client_t *c = &g_cl[i];
            if (c->fd < 0) continue;
            pf[n].fd = c->fd;
            pf[n].events = c->outpos < c->outlen ? POLLOUT : POLLIN;
            if (c->paced && c->outpos < c->outlen) {
                long long left = c->next - (now ? now : (now = now_ms()));
                if (left > 0) { pf[n].events = 0; if (left < soon) soon = (int)left; }
            }
            map[n++] = i;
        }
        int kt = kq_run();
        int to = kt >= 0 ? kt : 1000;
        if (to > soon) to = soon;
        int pr = poll(pf, n, to), perr = errno;
        kids_reap();                                /* (sets errno) */
        if (pr < 0) {
            if (perr == EINTR) continue;            /* SIGCHLD: revents not set */
            errno = perr;
            fprintf(stderr, "web: poll: %s\n", strerror(errno));
            break;
        }
        long long t = now_ms();
        for (int k = 0; k < n; k++) {
            if (map[k] == -2) { if (pf[k].revents & POLLIN) scpi_tcp_accept(); continue; }
            if (map[k] < 0) {
                if (!(pf[k].revents & POLLIN)) continue;
                int tls = map[k] == -3;
                struct sockaddr_in ca; socklen_t cl = sizeof ca;
                int fd = accept(tls ? g_tls_ls : ls, (struct sockaddr *)&ca, &cl);
                if (fd < 0) continue;
                if (!net_allow_ok(ca.sin_addr.s_addr)) { close(fd); continue; }   /* NET_ALLOW (netacl.c) */
                if (tls) {                            /* the TLS process encrypts; this end is plain */
                    int sv[2];
                    if (g_tls_ctl < 0 || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv)) { close(fd); continue; }
                    int bad = tls_hand(g_tls_ctl, fd, sv[1]);
                    close(fd); close(sv[1]);
                    if (bad) { close(sv[0]); continue; }
                    fd = sv[0];
                }
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) if (g_cl[i].fd < 0) { slot = i; break; }
                if (slot < 0) {                       /* full: drop the idlest */
                    slot = 0;
                    for (int i = 1; i < MAX_CLIENTS; i++) if (g_cl[i].last < g_cl[slot].last) slot = i;
                    client_close(&g_cl[slot]);
                }
                fcntl(fd, F_SETFL, O_NONBLOCK);
                fcntl(fd, F_SETFD, FD_CLOEXEC);
                g_cl[slot].fd = fd; g_cl[slot].ip = ca.sin_addr.s_addr; g_cl[slot].last = t;
                g_cl[slot].tls = tls;
                continue;
            }
            client_t *c = &g_cl[map[k]];
            if (pf[k].revents & (POLLERR | POLLHUP | POLLNVAL) && !(pf[k].revents & POLLIN)) { client_close(c); continue; }
            if (pf[k].revents & POLLOUT) {
                size_t left = c->outlen - c->outpos;
                if (c->paced && left > PACE_BYTES) left = PACE_BYTES;
                ssize_t w = write(c->fd, c->out + c->outpos, left);
                if (w < 0 && errno != EAGAIN) { client_close(c); continue; }
                if (c->paced) c->next = now_ms() + PACE_MS;
                if (w > 0) { c->outpos += w; c->last = t; }
                if (c->outpos >= c->outlen) {
                    c->outpos = c->outlen = 0;
                    if (!c->keep) { client_close(c); continue; }
                    if (c->inlen) try_request(c);     /* pipelined */
                }
            } else if (pf[k].revents & POLLIN) {
                ssize_t r = read(c->fd, c->in + c->inlen, REQ_MAX - c->inlen);
                if (r <= 0) { if (r == 0 || errno != EAGAIN) client_close(c); continue; }
                c->inlen += r; c->last = t;
                try_request(c);
            }
        }
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (g_cl[i].fd >= 0 && t - g_cl[i].last > IDLE_MS) client_close(&g_cl[i]);
    }
    if (g_stop) fprintf(stderr, "web: stopped (signal %d)\n", (int)g_stop);
    for (int i = 0; i < MAX_CLIENTS; i++) if (g_cl[i].fd >= 0) client_close(&g_cl[i]);
    for (int i = 0; i < MAX_SCPI_TCP; i++) if (g_tkid[i]) kill(g_tkid[i], SIGTERM);
    if (g_tls_pid) kill(g_tls_pid, SIGTERM);
    if (g_sls >= 0) close(g_sls);
    if (g_tls_ls >= 0) close(g_tls_ls);
    close(ls);
    if (pidfile) unlink(pidfile);
    return 0;
}
