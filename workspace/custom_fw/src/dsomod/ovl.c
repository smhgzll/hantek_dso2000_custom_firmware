/* ovl.c - dsomod's side of the overlay in phoenix's wave area.
 *
 * The overlay is a shared file (overlay.h) that nograb.so in phoenix
 * (povl.c) draws into the wave area every frame. Each panel has one writer:
 * the measurement logger (logger.c), a graph (the Bode plot, bode.c),
 * "dsomod overlay" for scripts, the harmonics (harm.c), or the preview
 * of an arbitrary waveform (arb.c).
 *
 *   dsomod overlay text [-c tl|tr|bl|br|tc] [-t SECONDS] LINE...
 *                               lines in a box at a corner (default top
 *                               left, 600 s); "#RRGGBB " at the start of a
 *                               line sets its colour (default: the text
 *                               colour, the theme's with a theme)
 *   dsomod overlay clear [all]  remove the text (all: every panel)
 *   dsomod overlay show         what the panels hold
 *   dsomod overlay selftest     a text box and a graph for 20 s, to check
 *                               that the overlay reaches the screen
 */
#include "dsomod.h"
#include "overlay.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint32_t ovl_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec;
}

ovl_t *ovl_map(void)
{
    int fd = open(OVL_PATH, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || (st.st_size < (off_t)sizeof(ovl_t) && ftruncate(fd, sizeof(ovl_t)))) {
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(ovl_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    ovl_t *o = p;
    if (o->magic != OVL_MAGIC || o->size != sizeof(ovl_t)) {
        o->magic = 0;
        __sync_synchronize();
        memset(o, 0, sizeof *o);
        o->size = sizeof(ovl_t);
        __sync_synchronize();
        o->magic = OVL_MAGIC;
    }
    return o;
}

ovl_panel_t *ovl_begin(ovl_t *o, int k)
{
    ovl_panel_t *p = &o->panel[k];
    if (!(p->seq & 1)) p->seq++;
    __sync_synchronize();
    return p;
}

void ovl_end(ovl_t *o, int k)
{
    ovl_panel_t *p = &o->panel[k];
    p->alive = ovl_now();
    __sync_synchronize();
    if (p->seq & 1) p->seq++;
}

void ovl_stamp(ovl_t *o, int k) { o->panel[k].alive = ovl_now(); }

void ovl_hide(ovl_t *o, int k)
{
    ovl_panel_t *p = ovl_begin(o, k);
    p->show = 0;
    ovl_end(o, k);
}

void ovl_line(ovl_panel_t *p, int i, uint32_t rgb, const char *fmt, ...)
{
    if (i < 0 || i >= OVL_LINES) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->line[i].text, OVL_COLS, fmt, ap);
    va_end(ap);
    p->line[i].rgb = rgb;
    if (p->nlines < i + 1) p->nlines = (uint8_t)(i + 1);
}

/* a colour by its role (overlay.h): tagged, with the colour the overlay
 * always had for it; nograb.so gives it the theme's colour */
uint32_t ovl_col_or(int role, uint32_t stock)
{
    if (role < 0 || role >= OC_N) return stock & 0xffffffu;
    return (uint32_t)(role + 1) << 24 | (stock & 0xffffffu);
}

uint32_t ovl_col(int role)
{
    static const uint32_t OLD[OC_N] = {
        [OC_TEXT] = 0xd8dee9, [OC_TEXT2] = 0xb8c4d0, [OC_DIM] = 0x7b8794, [OC_AXIS] = 0x9aa5b1,
        [OC_OK] = 0x7fd17f, [OC_ERR] = 0xff5a5a, [OC_WARN] = 0xf2c230, [OC_BOX] = 0x0c1218,
        [OC_FRAME] = 0x7b8794, [OC_GRID] = 0x39424e, [OC_S1] = 0x39c5cf, [OC_S2] = 0xf2a03d,
        [OC_S3] = 0x7fd17f, [OC_TITLE] = 0xd8dee9,
    };
    return role >= 0 && role < OC_N ? ovl_col_or(role, OLD[role]) : 0xd8dee9;
}

/* ------------------------------------------------------------- command */
static int corner_of(const char *s)
{
    if (!strcmp(s, "tl")) return OVL_TL;
    if (!strcmp(s, "tr")) return OVL_TR;
    if (!strcmp(s, "bl")) return OVL_BL;
    if (!strcmp(s, "br")) return OVL_BR;
    if (!strcmp(s, "tc")) return OVL_TC;
    return -1;
}

static void show(const ovl_t *o)
{
    uint32_t now = ovl_now();
    static const char *const names[OVL_PANELS] = { "measure", "graph", "user", "harmonics", "arb", "segments", "ext", "plugins" };
    for (int k = 0; k < OVL_PANELS; k++) {
        const ovl_panel_t *p = &o->panel[k];
        int live = p->show && (int32_t)(now - p->alive) <= p->ttl;
        printf("%s: %s", names[k], live ? "shown" : p->show ? "expired" : "off");
        if (p->show) printf(" (stamped %u s ago, ttl %u s)", (unsigned)(now - p->alive), p->ttl);
        printf(", %u line(s), %u series\n", p->nlines, p->nseries);
        for (int i = 0; i < p->nlines && i < OVL_LINES; i++) printf("  %.*s\n", OVL_COLS, p->line[i].text);
    }
}

static int selftest(ovl_t *o)
{
    ovl_panel_t *p = ovl_begin(o, OVL_P_USER);
    memset(p, 0, sizeof *p);
    p->seq = 1;
    ovl_line(p, 0, ovl_col_or(OC_TITLE, 0xf2c230), "dsomod overlay selftest");
    ovl_line(p, 1, ovl_col(OC_TEXT), "text: top right, dimmed box");
    p->corner = OVL_TR; p->box = OVL_BOX_DIM; p->ttl = 20; p->show = 1;
    p->style = OVL_ST_TITLE | OVL_ST_PROP;
    ovl_end(o, OVL_P_USER);

    p = ovl_begin(o, OVL_P_GRAPH);
    memset(p, 0, sizeof *p);
    p->seq = 1;
    ovl_line(p, 0, ovl_col(OC_TITLE), "graph: sine and ramp");
    p->style = OVL_ST_TITLE | OVL_ST_PROP;
    p->x = 50; p->y = 450; p->w = 450; p->h = 500;
    p->box = OVL_BOX_SOLID; p->box_rgb = ovl_col_or(OC_BOX, 0x101820); p->frame_rgb = ovl_col(OC_FRAME);
    p->grid_rgb = ovl_col(OC_GRID); p->grid_x = 10; p->grid_y = 4;
    p->series[0].rgb = ovl_col(OC_S1); p->series[1].rgb = ovl_col_or(OC_S2, 0xff6ec7);
    double c = 1, sn = 0;                      /* sine by rotation: no libm */
    const double ca = 0.998026728428272, sa = 0.0627905195293134;   /* 2 pi / 100 */
    for (int i = 0; i < 200; i++) {
        p->series[0].x[i] = p->series[1].x[i] = (uint16_t)(i * 65535 / 199);
        p->series[0].y[i] = (uint16_t)(32767 - 30000 * sn);
        double c2 = c * ca - sn * sa;
        sn = sn * ca + c * sa;
        c = c2;
        p->series[1].y[i] = (uint16_t)(65535 - i * 65535 / 199);
    }
    p->series[0].n = p->series[1].n = 200;
    p->nseries = 2;
    p->label[0].x = 0; p->label[0].y = 0; p->label[0].rgb = ovl_col(OC_DIM);
    snprintf(p->label[0].text, sizeof p->label[0].text, "+1");
    p->label[1].x = 0; p->label[1].y = 65535; p->label[1].rgb = ovl_col(OC_DIM);
    snprintf(p->label[1].text, sizeof p->label[1].text, "-1");
    p->nlabels = 2;
    p->ttl = 20; p->show = 1;
    ovl_end(o, OVL_P_GRAPH);
    puts("selftest: a text box at the top right and a graph at the bottom left, for 20 s");
    return 0;
}

int cmd_overlay(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "show";
    ovl_t *o = ovl_map();
    if (!o) { fprintf(stderr, "%s: %s\n", OVL_PATH, strerror(errno)); return 1; }
    if (!strcmp(sub, "show")) { show(o); return 0; }
    if (!strcmp(sub, "selftest")) return selftest(o);
    if (!strcmp(sub, "clear")) {
        int all = argc > 2 && !strcmp(argv[2], "all");
        for (int k = 0; k < OVL_PANELS; k++) if (all || k == OVL_P_USER) ovl_hide(o, k);
        return 0;
    }
    if (!strcmp(sub, "text")) {
        int corner = OVL_TL, ttl = 600, i = 2;
        for (; i + 1 < argc && argv[i][0] == '-' && argv[i][1]; i += 2) {
            if (!strcmp(argv[i], "-c") && (corner = corner_of(argv[i + 1])) >= 0) continue;
            if (!strcmp(argv[i], "-t") && (ttl = atoi(argv[i + 1])) > 0 && ttl <= 65535) continue;
            fprintf(stderr, "overlay text: bad option %s %s\n", argv[i], argv[i + 1]);
            return 2;
        }
        ovl_panel_t *p = ovl_begin(o, OVL_P_USER);
        uint32_t seq = p->seq;
        memset(p, 0, sizeof *p);
        p->seq = seq;
        for (int n = 0; i < argc && n < OVL_LINES; i++, n++) {
            const char *t = argv[i];
            uint32_t rgb = ovl_col(OC_TEXT);
            if (t[0] == '#' && strlen(t) >= 8 && t[7] == ' ') { rgb = (uint32_t)strtoul(t + 1, NULL, 16); t += 8; }
            ovl_line(p, n, rgb, "%s", t);
        }
        p->corner = (uint8_t)corner; p->box = OVL_BOX_DIM; p->ttl = (uint16_t)ttl;
        p->show = p->nlines > 0;
        ovl_end(o, OVL_P_USER);
        return 0;
    }
    fprintf(stderr, "usage: dsomod overlay text [-c tl|tr|bl|br|tc] [-t SECONDS] LINE... | clear [all] | show | selftest\n");
    return 2;
}
