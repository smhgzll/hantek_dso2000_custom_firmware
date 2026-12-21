/* cam_host.c - the camera's reader (cam.c) with a camera on this PC:
 *
 *   cam_host /dev/videoN [SECONDS] [LAST.jpg]
 *
 * asks for pictures as the scope does, decodes each into the LCD's 16 bits,
 * reads the controls, moves the brightness and puts it back.
 *   cc -O2 -D_GNU_SOURCE -Isrc/dsomod -o build/cam/cam_host tests/cam/cam_host.c src/dsomod/cam.c src/dsomod/mjpeg.c */
#include "dsomod.h"
#include "cam.h"
#include "mjpeg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* what cam.c takes from the rest of dsomod, as far as this test needs it */
int64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
int file_exists(const char *p) { FILE *f = fopen(p, "r"); if (f) fclose(f); return !!f; }
int read_file(const char *p, char *b, size_t n) { FILE *f = fopen(p, "r"); size_t k; if (!f) return -1; k = fread(b, 1, n - 1, f); b[k] = 0; fclose(f); return (int)k; }
int usb_mounted(void) { return 0; }

int main(int argc, char **argv)
{
    static uint16_t px[640 * 480];
    static const char *const N[] = { "brightness", "contrast", "color", "flicker" };
    cam_t c;
    char err[160] = "";
    if (argc < 2) return 2;
    double secs = argc > 2 ? atof(argv[2]) : 5;
    int64_t t0 = now_us(), dec = 0;
    if (cam_open(&c, argv[1], err, sizeof err)) { printf("%s\n", err); return 1; }
    printf("%d x %d, %.0f/s, %d buffers\n", c.w, c.h, c.rate, c.nbuf);
    for (int k = 0; k < CC_N; k++) if (c.ctl[k].have) printf("  %s: %d .. %d, default %d, now %d\n", N[k], c.ctl[k].lo, c.ctl[k].hi, c.ctl[k].def, cam_get(&c, k));
    int b0 = cam_get(&c, CC_BRIGHT);
    unsigned whole = 0, bad = 0;
    int64_t first = 0;
    while (now_us() - t0 < (int64_t)(secs * 1e6)) {
        const uint8_t *d;
        size_t n;
        int r = cam_next(&c, 50, &d, &n);
        if (r < 0) { puts("gone"); return 1; }
        if (!r) continue;
        if (!first) first = now_us();
        mj_view_t v = { .px = px, .stride = 1280, .bpp = 16, .swap = 1, .w = 640, .h = 480, .step = 1, .zoom = 1 };
        mj_info_t i;
        int64_t t = now_us();
        r = mj_decode(d, n, &v, &i);
        dec += now_us() - t;
        if (r || i.left > 8) { bad++; printf("  not whole: rc %d, %zu bytes, %d of %d, %d left\n", r, n, i.good, i.mcus, i.left); }
        else { whole++; if (argc > 3) { FILE *f = fopen(argv[3], "wb"); if (f) { fwrite(d, 1, n, f); fclose(f); } } }
        if (c.got == 20 && b0 >= 0) { cam_set(&c, CC_BRIGHT, 70); printf("  brightness 70 %%: %d\n", cam_get(&c, CC_BRIGHT)); }
        if (c.got == 30 && b0 >= 0) { cam_set(&c, CC_BRIGHT, b0); printf("  back: %d\n", cam_get(&c, CC_BRIGHT)); }
    }
    printf("%u pictures, %.1f a second, the first after %.2f s; %u whole, %u not, %u flagged, %u passed over; decoding %.2f ms\n", c.got,
           c.got / ((double)(now_us() - first) * 1e-6), (double)(first - t0) * 1e-6, whole, bad, c.flagged, c.passed, whole + bad ? (double)dec / 1e3 / (whole + bad) : 0);
    cam_close(&c);
    return !whole;
}
