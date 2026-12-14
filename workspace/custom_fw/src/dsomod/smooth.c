/* smooth.c - `dsomod smooth`: the settings of the channels' smoothing (the
 * items Smooth, Level and Spikes in the CH1 and CH2 menus). nograb.so in
 * phoenix does the work (psmooth.c, smooth.h) and reads the file about once
 * a second. docs/SMOOTHING.md.
 *
 *   dsomod smooth                                both channels' settings
 *   dsomod smooth 1|2 off|low|peak|edge [1-5]    the filter (and its level)
 *   dsomod smooth 1|2 level 1-5
 *   dsomod smooth 1|2 spikes off|low|medium|high
 */
#include <stdio.h>
#include <string.h>
#include "dsomod.h"
#include "instr.h"

#define SMOOTH_CONF "/etc/dsomod/smooth.conf"
#define NVAL 4
static const char *const METHOD[NVAL] = { "off", "low", "peak", "edge" };
static const char *const MSAY[NVAL] = { "off", "low-pass", "keeps peaks", "keeps edges" };
static const char *const SPIKES[NVAL] = { "off", "low", "medium", "high" };
static const char *const SSAY[NVAL] = { "left as they are", "1 sample wide removed", "up to 2 samples wide removed",
                                        "up to 3 samples wide removed" };

static int which(const char *const *v, const char *s)
{
    for (int i = 0; i < NVAL; i++) if (!strcmp(v[i], s)) return i;
    return -1;
}

static const char *key(int ch, const char *k)
{
    static char b[24];
    snprintf(b, sizeof b, "CH%d_%s", ch, k);
    return b;
}

static int at(conf_t *c, int ch, const char *k, const char *const *v)
{
    int i = which(v, conf_get(c, key(ch, k), "off"));
    return i < 0 ? 0 : i;
}

static void say(conf_t *c, int ch)
{
    int m = at(c, ch, "METHOD", METHOD);
    const char *l = conf_get(c, key(ch, "LEVEL"), "2");
    printf("CH%d smoothing: %s", ch, MSAY[m]);
    if (m) printf(", level %s", l);
    printf("; spikes: %s\n", SSAY[at(c, ch, "SPIKES", SPIKES)]);
}

static int usage(void)
{
    fputs("usage: dsomod smooth [1|2 off|low|peak|edge [1-5] | 1|2 level 1-5 | 1|2 spikes off|low|medium|high]\n", stderr);
    return 2;
}

static int level_ok(const char *s) { return s[0] >= '1' && s[0] <= '5' && !s[1]; }

int cmd_smooth(int argc, char **argv)
{
    conf_t c = { 0 };
    conf_load(&c, SMOOTH_CONF);
    if (argc < 2 || !strcmp(argv[1], "status")) { say(&c, 1); say(&c, 2); return 0; }
    int ch = !strcmp(argv[1], "1") ? 1 : !strcmp(argv[1], "2") ? 2 : 0;
    if (!ch) return usage();
    if (argc < 3) { say(&c, ch); return 0; }
    const char *what = argv[2], *v = argc > 3 ? argv[3] : NULL;
    int m = which(METHOD, what), spikes = !strcmp(what, "spikes"), level = !strcmp(what, "level");
    if (m >= 0) {
        if (v && !level_ok(v)) return usage();
        conf_set(&c, key(ch, "METHOD"), METHOD[m]);
        if (v) conf_set(&c, key(ch, "LEVEL"), v);
    } else if (level) {
        if (!v || !level_ok(v)) return usage();
        conf_set(&c, key(ch, "LEVEL"), v);
    } else if (spikes) {
        if (!v || which(SPIKES, v) < 0) return usage();
        conf_set(&c, key(ch, "SPIKES"), v);
    } else return usage();
    if (conf_save(&c, SMOOTH_CONF, "# dsomod: smoothing of the traces (CH1 and CH2 menus: Smooth, Level, "
                  "Spikes; docs/SMOOTHING.md)\n")) {
        puts("Smoothing: cannot save the setting");
        return 1;
    }
    /* one line for the menu's message */
    m = at(&c, ch, "METHOD", METHOD);
    if (spikes) printf("CH%d spikes: %s\n", ch, SSAY[which(SPIKES, v)]);
    else if (level && !m) printf("CH%d level %s (Smooth is off)\n", ch, v);
    else if (!m) printf("CH%d smoothing: off\n", ch);
    else printf("CH%d smoothing: %s, level %s\n", ch, MSAY[m], conf_get(&c, key(ch, "LEVEL"), "2"));
    return 0;
}
