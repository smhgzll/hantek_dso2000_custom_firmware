/* Display colours for phoenix: /etc/dsomod/colors.conf, applied by
 * nograb.so when phoenix starts (traces, grid, background, and the channel
 * pictures: label boxes, position / trigger markers; see phook.c).
 *
 *   dsomod colors                     show
 *   dsomod colors set KEY RRGGBB|stock  KEY: CH1 CH2 MATH GRID BG
 *   dsomod colors reset               back to phoenix's colours
 * Changes show after phoenix restarts (the menu does that on exit). */
#include "dsomod.h"
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const named_color_t TRACE[] = {
    { "Yellow", 0xffff00 }, { "Gold", 0xffc800 }, { "Orange", 0xff8000 }, { "Red", 0xff3030 },
    { "Pink", 0xff60b0 }, { "Magenta", 0xff00ff }, { "Violet", 0xb060ff }, { "Blue", 0x4080ff },
    { "Sky", 0x40c0ff }, { "Cyan", 0x00ffff }, { "Teal", 0x00d0a0 }, { "Green", 0x00ff00 },
    { "Lime", 0xa0ff40 }, { "White", 0xffffff }, { "Gray", 0xa0a0a0 },
};
static const named_color_t GRID[] = {
    { "Dark gray", 0x404040 }, { "Gray", 0x707070 }, { "Light gray", 0xa0a0a0 },
    { "White", 0xd0d0d0 }, { "Blue", 0x3060c0 }, { "Navy", 0x203060 },
    { "Green", 0x206030 }, { "Brown", 0x604020 },
};
static const named_color_t BG[] = {
    { "Charcoal", 0x181818 }, { "Slate", 0x101820 }, { "Navy", 0x000c24 },
    { "Dark green", 0x001408 }, { "Dark brown", 0x1c1008 }, { "Dark red", 0x200808 },
};
#define N(a) ((int)(sizeof a / sizeof a[0]))

/* stock: what phoenix 20250418 shows on the scope's panel (grid: libanolis
 * default, measured). Colours here and in colors.conf are panel colours;
 * phook.c swaps red and blue for the framebuffer (see panel_rb_swap). */
const color_slot_t COLOR_SLOTS[] = {
    { "CH1",  "CH1 trace",  0xffff00, TRACE, N(TRACE) },
    { "CH2",  "CH2 trace",  0x00ff00, TRACE, N(TRACE) },
    { "MATH", "Math trace", 0xff00ff, TRACE, N(TRACE) },
    { "GRID", "Grid",       0x808080, GRID,  N(GRID) },
    { "BG",   "Background", 0x000000, BG,    N(BG) },
};
const int N_COLOR_SLOTS = N(COLOR_SLOTS);

int colors_get(const conf_t *c, int slot, uint32_t *rgb)
{
    const char *v = conf_get(c, COLOR_SLOTS[slot].key, "");
    if (*v == '#') v++;
    char *end;
    unsigned long x = strtoul(v, &end, 16);
    if (strlen(v) != 6 || *end) { *rgb = COLOR_SLOTS[slot].stock; return 0; }
    *rgb = (uint32_t)x;
    return 1;
}

int colors_save(const conf_t *c)
{
    conf_t out = {0};
    for (int i = 0; i < N_COLOR_SLOTS; i++) {
        uint32_t v;
        if (colors_get(c, i, &v)) {
            char b[8]; snprintf(b, sizeof b, "%06x", v);
            conf_set(&out, COLOR_SLOTS[i].key, b);
        }
    }
    mkdir(CONF_DIR, 0755);
    return conf_save(&out, COLORS_CONF,
                     "# dsomod display colours (RRGGBB; missing = phoenix's own).\n"
                     "# Edited by the dsomod menu / 'dsomod colors'; phoenix reads it at start.\n");
}

static int slot_by_key(const char *k)
{
    for (int i = 0; i < N_COLOR_SLOTS; i++) if (!strcasecmp(k, COLOR_SLOTS[i].key)) return i;
    return -1;
}

const char *colors_name(int slot, uint32_t rgb, int set, char *buf, size_t n)
{
    if (!set) return "stock";
    const color_slot_t *s = &COLOR_SLOTS[slot];
    for (int i = 0; i < s->n; i++) if (s->choices[i].rgb == rgb) return s->choices[i].name;
    snprintf(buf, n, "#%06x", rgb);
    return buf;
}

int cmd_colors(int argc, char **argv)
{
    conf_t c = {0};
    conf_load(&c, COLORS_CONF);
    if (argc >= 2 && !strcmp(argv[1], "reset")) {
        conf_t none = {0};
        if (colors_save(&none)) { perror(COLORS_CONF); return 1; }
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "set")) {
        int s = slot_by_key(argv[2]);
        if (s < 0) { fprintf(stderr, "unknown key %s (CH1 CH2 MATH GRID BG)\n", argv[2]); return 2; }
        const char *v = argv[3];
        if (!strcasecmp(v, "stock")) v = "";
        else if (*v == '#') v++;
        if (*v && (strlen(v) != 6 || strspn(v, "0123456789abcdefABCDEF") != 6)) {
            fprintf(stderr, "colour must be RRGGBB or stock\n"); return 2;
        }
        conf_set(&c, COLOR_SLOTS[s].key, v);
        if (colors_save(&c)) { perror(COLORS_CONF); return 1; }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "show")) {
        fprintf(stderr, "usage: dsomod colors [show | set KEY RRGGBB|stock | reset]\n");
        return 2;
    }
    for (int i = 0; i < N_COLOR_SLOTS; i++) {
        uint32_t v; char b[16];
        int set = colors_get(&c, i, &v);
        printf("%-5s %06x %s\n", COLOR_SLOTS[i].key, v, colors_name(i, v, set, b, sizeof b));
    }
    return 0;
}
