// SPDX-License-Identifier: GPL-2.0-or-later
/* psetup_test.c - a damaged setup file must change nothing (src/dsomod/psafe.c).
 * Built and run by "make test-safety"; works in the folder it is started in. */
#include <errno.h>
#include <sys/stat.h>
#include "../../src/dsomod/psafe.c"
void phook_report(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void phook_report_at(const char *a, const char *b, const char *c, uint32_t d, const char *e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
int pla_call_hook(uint32_t a, uint32_t b, void *c) { (void)a; (void)b; (void)c; return 0; }

static uint8_t B[8192];
static uint32_t N;
static int bad;

static void u32(uint32_t v) { for (int i = 0; i < 4; i++) B[N++] = (uint8_t)(v >> 8 * i); }
static void add(const char *name, const char *text, uint32_t size, int set)
{
    uint32_t len = (uint32_t)strlen(name) + 1;
    u32(len); memcpy(B + N, name, len); N += len;
    u32(size + (set ? 2 : 0));
    uint8_t *d = B + N;
    for (uint32_t i = 0; i < size; i++) B[N++] = (uint8_t)(text[i % strlen(text)] + i / 7);
    if (set) { uint16_t c = psetup_crc(d, size); B[N++] = (uint8_t)c; B[N++] = (uint8_t)(c >> 8); }
}
static void good(const char *text)
{
    N = 0;
    add("measure_helper.set", text, 104, 1);
    add("com.anolis.activity.sing_wnd.aslf", text, 8, 0);
    add("triger_helper.set", text, 616, 1);
    add("store_helper.set", text, 6, 1);
}
static int load(uint32_t n)
{
    FILE *f = fopen("x.pho", "wb");
    fwrite(B, 1, n, f); fclose(f);
    return unpack("x.pho");
}
static uint32_t sum(void)               /* all of etc/aslf */
{
    static const char *const F[] = { "measure_helper.set", "com.anolis.activity.sing_wnd.aslf", "triger_helper.set", "store_helper.set" };
    uint32_t h = 1;
    for (int i = 0; i < 4; i++) {
        char p[80]; snprintf(p, sizeof p, DIR_ASLF "%s", F[i]);
        FILE *f = fopen(p, "rb");
        int c;
        if (!f) { h = h * 31 + 7; continue; }
        while ((c = fgetc(f)) != EOF) h = h * 31 + (uint32_t)c;
        fclose(f);
    }
    return h;
}
static void is(const char *what, int ok) { printf("%-6s %s\n", ok ? "ok" : "WRONG", what); bad += !ok; }

int main(void)
{
    mkdir("etc", 0755); mkdir("etc/aslf", 0755);
    (void)!freopen("/dev/null", "w", stderr);
    dup2(open("/dev/null", O_WRONLY), 2);
    is("the checksum is phoenix's (0x29d6 for its measure_helper, here 0x31c3 for 123456789)", psetup_crc((const uint8_t *)"123456789", 9) == 0x31c3);
    good("first"); is("a whole file is loaded", !load(N));
    uint32_t a = sum();
    good("second");
    int ok = 1;
    for (uint32_t n = 0; n < N; n++) if (!load(n) || sum() != a) {
        /* cut exactly behind one of its files it is a shorter, whole one */
        uint32_t p = 0; int edge = 0;
        while (p < n) { p += 4 + psetup_u32(B + p); p += 4 + psetup_u32(B + p); edge = p == n; }
        if (!edge) ok = 0;
        good("first"); load(N); good("second");
    }
    is("cut short at any place: refused, nothing changed", ok);
    ok = 1;
    for (uint32_t i = 0; i < N; i++) {
        good("second"); B[i] ^= 0x10;
        int r = load(N);
        /* the one file without a checksum may take a change in its 8 bytes; a changed name is another name */
        if (r && sum() != a) ok = 0;
        good("first"); load(N);
        if (sum() != a) ok = 0;
    }
    is("one bit changed: a refused file changed nothing", ok);
    N = 0; u32(600); memset(B + N, 'a', 600); N += 600; u32(0); is("a name of 600 letters", load(N) && sum() == a);
    N = 0; add("../../etc_passwd", "x", 5, 0); is("a name that leaves the folder", load(N) && access("etc_passwd", F_OK));
    N = 0; add("a.set", "x", 5, 0); is("a .set without a checksum", load(N) != 0);
    N = 0; is("an empty file", load(0) && sum() == a);
    memset(B, 0, sizeof B); is("zeros", load(4096) && sum() == a);
    is("no such file", unpack("nothing.pho") == -1);
    good("second"); is("and a whole one again", !load(N) && sum() != a);
    is("nothing left beside them", system("ls etc/aslf | grep -q new") != 0);
    printf(bad ? "%d WRONG\n" : "setup files: all as they should be\n", bad);
    return bad != 0;
}
