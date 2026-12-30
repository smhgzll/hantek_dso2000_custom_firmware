/* fftset.c - `dsomod fft`: the average of phoenix's FFT (Math menu, FFT) and
 * which arithmetic Math uses. nograb.so in phoenix does the work (pmath.c) and
 * reads the file about once a second. docs/PHOENIX_HOOKS.md, "Math and the FFT".
 *
 *   dsomod fft                          the settings, and what Math takes now
 *   dsomod fft average off|2|4|...|128  frames in the average
 *   dsomod fft math integer|phoenix     phoenix's own floating point, to compare
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dsomod.h"
#include "instr.h"

#define FFT_CONF "/etc/dsomod/fft.conf"
#define STATS    "/tmp/dsomod-math.stats"

static int usage(void)
{
    fputs("usage: dsomod fft [average off|2|4|8|16|32|64|128 | math integer|phoenix]\n", stderr);
    return 2;
}

static int average(const char *s)                       /* 1 (off) .. 128, 0: not one of them */
{
    if (!strcmp(s, "off") || !strcmp(s, "1")) return 1;
    int v = atoi(s);
    char b[8];
    snprintf(b, sizeof b, "%d", v);
    return v >= 2 && v <= 128 && !(v & (v - 1)) && !strcmp(b, s) ? v : 0;
}

int cmd_fft(int argc, char **argv)
{
    conf_t c = { 0 };
    conf_load(&c, FFT_CONF);
    if (argc < 2 || !strcmp(argv[1], "status")) {
        int v = average(conf_get(&c, "AVERAGE", "off"));
        if (v < 2) puts("FFT average: off");
        else printf("FFT average: %d frames\n", v);
        printf("Math: %s\n", !strcmp(conf_get(&c, "MATH", "integer"), "phoenix") ? "phoenix's own floating point" : "integers");
        char b[200];
        FILE *f = fopen(STATS, "r");
        if (f && fgets(b, sizeof b, f)) printf("Last seconds with Math on: %s", b);
        if (f) fclose(f);
        return 0;
    }
    if (argc != 3) return usage();
    int avg = !strcmp(argv[1], "average"), v = avg ? average(argv[2]) : 0;
    if (avg && v) conf_set(&c, "AVERAGE", v < 2 ? "off" : argv[2]);
    else if (!strcmp(argv[1], "math") && (!strcmp(argv[2], "integer") || !strcmp(argv[2], "phoenix"))) conf_set(&c, "MATH", argv[2]);
    else return usage();
    if (conf_save(&c, FFT_CONF, "# dsomod: the FFT of the Math menu (dsomod fft; docs/FIXES.md)\n")) {
        puts("FFT: cannot save the setting");
        return 1;
    }
    if (!avg) printf("Math: %s\n", argv[2]);
    else if (v < 2) puts("FFT average: off");
    else printf("FFT average: %d frames\n", v);
    return 0;
}
