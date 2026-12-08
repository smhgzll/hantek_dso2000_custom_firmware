/* ext_proto.cpp - the dsomod external module protocol (ext_proto.h) */
#include "ext_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* "n" or "n,a" or "n,a,b": up to 3 decimal numbers (b may have a fraction);
 * returns how many, -1 on anything else */
static int args(const char *s, long *a, int max, double *last)
{
    int k = 0;
    while (*s == ' ') s++;
    if (!*s) return 0;
    for (;;) {
        char *e;
        if (k == max) return -1;
        if (k == max - 1 && last) {
            *last = strtod(s, &e);
            a[k] = (long)*last;
        } else {
            a[k] = strtol(s, &e, 10);
        }
        if (e == s) return -1;
        k++;
        s = e;
        while (*s == ' ') s++;
        if (!*s) return k;
        if (*s != ',') return -1;
        s++;
    }
}

static bool pin_ok(const ExtHal *h, long p) { return p >= 0 && p < h->npins; }

void ext_handle(const char *line, char *out, size_t n, const ExtHal *h)
{
    char cmd[EXT_LINE_MAX + 1];
    size_t len = strlen(line);
    while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) len--;
    if (len > EXT_LINE_MAX) { snprintf(out, n, "ERR line too long"); return; }
    memcpy(cmd, line, len);
    cmd[len] = 0;
    const char *sp = strchr(cmd, ' ');
    size_t wl = sp ? (size_t)(sp - cmd) : len;
    const char *rest = sp ? sp + 1 : "";
    long a[3] = { 0, 0, 0 };
    double last = 0;
#define IS(w) (wl == strlen(w) && !strncmp(cmd, w, wl))

    if (IS("HELLO?")) { snprintf(out, n, "DSOMOD-EXT %d %s %s", EXT_PROTO_VERSION, h->board, h->version); return; }
    if (IS("CAPS?")) {
        snprintf(out, n, "%s%s%s%s%s", h->read ? "READ," : "", h->gpio_out && h->gpio_in ? "GPIO," : "",
                 h->pwm ? "PWM," : "", h->freq ? "FREQ," : "", h->pulse ? "PULSE," : "");
        size_t l = strlen(out);
        if (l && out[l - 1] == ',') out[l - 1] = 0;
        return;
    }
    if (IS("READ?")) {
        ExtReading r[8];
        int k = h->read ? h->read(r, 8) : 0;
        size_t o = 0;
        out[0] = 0;
        for (int i = 0; i < k && o + 1 < n; i++) {
            int w = snprintf(out + o, n - o, "%s%s=%.*f%s%s", i ? ";" : "", r[i].name, r[i].decimals, (double)r[i].value,
                             r[i].unit[0] ? " " : "", r[i].unit);
            if (w < 0 || (size_t)w >= n - o) { out[o] = 0; break; }
            o += (size_t)w;
        }
        return;
    }
    if (IS("GPIO")) {
        if (!h->gpio_out) { snprintf(out, n, "ERR no GPIO"); return; }
        if (args(rest, a, 2, NULL) != 2 || !pin_ok(h, a[0]) || (a[1] != 0 && a[1] != 1)) { snprintf(out, n, "ERR GPIO pin,0|1 (pins 0..%d)", h->npins - 1); return; }
        h->gpio_out((int)a[0], (int)a[1]);
        snprintf(out, n, "OK");
        return;
    }
    if (IS("GPIO?")) {
        if (!h->gpio_in) { snprintf(out, n, "ERR no GPIO"); return; }
        if (args(rest, a, 1, NULL) != 1 || !pin_ok(h, a[0])) { snprintf(out, n, "ERR GPIO? pin (pins 0..%d)", h->npins - 1); return; }
        snprintf(out, n, "%d", h->gpio_in((int)a[0]) ? 1 : 0);
        return;
    }
    if (IS("PWM")) {
        if (!h->pwm) { snprintf(out, n, "ERR no PWM"); return; }
        if (args(rest, a, 3, &last) != 3 || !pin_ok(h, a[0]) || a[1] < 0 || a[1] > 40000000L || last < 0 || last > 100) {
            snprintf(out, n, "ERR PWM pin,hz,duty (hz 0..40000000, duty 0..100)");
            return;
        }
        snprintf(out, n, h->pwm((int)a[0], (uint32_t)a[1], (float)last) ? "OK" : "ERR this pin or frequency cannot");
        return;
    }
    if (IS("FREQ?")) {
        if (!h->freq) { snprintf(out, n, "ERR no FREQ"); return; }
        if (args(rest, a, 1, NULL) != 1 || !pin_ok(h, a[0])) { snprintf(out, n, "ERR FREQ? pin (pins 0..%d)", h->npins - 1); return; }
        snprintf(out, n, "%lu", (unsigned long)h->freq((int)a[0]));
        return;
    }
    if (IS("PULSE")) {
        if (!h->pulse) { snprintf(out, n, "ERR no PULSE"); return; }
        if (args(rest, a, 2, NULL) != 2 || !pin_ok(h, a[0]) || a[1] < 1 || a[1] > 1000000L) { snprintf(out, n, "ERR PULSE pin,us (us 1..1000000)"); return; }
        h->pulse((int)a[0], (uint32_t)a[1]);
        snprintf(out, n, "OK");
        return;
    }
    snprintf(out, n, "ERR unknown command");
#undef IS
}
