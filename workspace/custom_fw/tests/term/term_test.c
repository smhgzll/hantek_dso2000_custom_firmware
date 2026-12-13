/* make test-term: the terminal engine (vt.c), the keyboard layouts
 * (kbmap.c), and the shell and the web session on a real pseudo terminal
 * (pty.c, term_web.c). Host only.
 *   term_test            the checks
 *   term_test grid W H   the screen after what comes on stdin (vt_compare.py) */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <linux/input-event-codes.h>
#include "../../src/dsomod/vt.c"
#include "../../src/dsomod/kbmap.c"
#include "../../src/dsomod/term.h"

static int bad;
static void ok(int c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("%s ", c ? "ok  " : "FAIL");
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
    if (!c) bad++;
}

/* what hw.c gives the program */
void klog(const char *fmt, ...) { (void)fmt; }
void oom_adj(int v) { (void)v; }

static char *line(const vt_t *v, int y)
{
    static char b[8][VT_MAXC * 3 + 1];
    static int k;
    char *o = b[k = (k + 1) % 8], *e = o;
    const vtcell_t *r = vt_row(v, y);
    if (!r) return "(none)";
    for (int x = 0; x < v->w; x++) { e += vt_utf8(e, r[x].ch ? r[x].ch : ' '); }
    *e = 0;
    while (e > o && e[-1] == ' ') *--e = 0;
    return o;
}
static void w(vt_t *v, const char *s) { vt_write(v, s, strlen(s)); }
static void is(const vt_t *v, int y, const char *want, const char *what)
{
    char *got = line(v, y);
    ok(!strcmp(got, want), "%s: row %d \"%s\"%s%s%s", what, y, got, strcmp(got, want) ? ", not \"" : "", strcmp(got, want) ? want : "", strcmp(got, want) ? "\"" : "");
}
static void at_is(const vt_t *v, int x, int y, const char *what)
{
    ok(v->x == x && v->y == y, "%s: cursor %d,%d%s", what, v->x, v->y, v->x == x && v->y == y ? "" : " WRONG");
}

static void engine(void)
{
    vt_t v;
    ok(!vt_init(&v, 20, 5, 10), "a terminal of 20 x 5 with 10 lines of history");
    w(&v, "hello\r\nworld");
    is(&v, 0, "hello", "two lines"); is(&v, 1, "world", "two lines"); at_is(&v, 5, 1, "two lines");

    w(&v, "\033c12345678901234567890"); at_is(&v, 19, 0, "a full line waits at its end");
    w(&v, "x"); at_is(&v, 1, 1, "the next character wraps"); is(&v, 1, "x", "wrapped");
    w(&v, "\033c12345678901234567890\r\nx"); is(&v, 1, "x", "a full line and CR LF: no empty line");

    w(&v, "\033cA\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG");
    is(&v, 0, "C", "scrolled"); is(&v, 4, "G", "scrolled"); is(&v, -1, "B", "history"); is(&v, -2, "A", "history");
    ok(vt_row(&v, -3) == NULL && v.htotal == 2, "two lines in the history, %u left the screen", v.htotal);
    for (int i = 0; i < 30; i++) { char b[16]; snprintf(b, sizeof b, "\r\nn%d", i); w(&v, b); }
    is(&v, -1, "n24", "history ring"); is(&v, -10, "n15", "history ring"); ok(!vt_row(&v, -11), "the ring holds 10");

    w(&v, "\033c\033[2;4rA\r\nB\r\nC\r\nD\r\nE\r\nF");
    ok(v.top == 1 && v.bot == 3, "a scroll region, rows 2 to 4");
    is(&v, 0, "A", "region"); is(&v, 1, "D", "region"); is(&v, 3, "F", "region"); is(&v, 4, "", "region");
    uint32_t t = v.htotal;
    w(&v, "\r\nG"); ok(v.htotal == t, "what leaves a region below the top is not kept");
    w(&v, "\033[2;1H\033M"); is(&v, 1, "", "reverse index at the region's top"); is(&v, 2, "E", "reverse index");
    w(&v, "\033[r"); at_is(&v, 0, 0, "the region is gone");

    w(&v, "\033cabcdef\033[3D\033[K"); is(&v, 0, "abc", "erase to the end of the line");
    w(&v, "\033cabcdef\033[3D\033[1K"); is(&v, 0, "    ef", "erase to the cursor");
    w(&v, "\033cabcdef\033[4D\033[2P"); is(&v, 0, "abef", "delete characters");
    w(&v, "\033[2@XY"); is(&v, 0, "abXYef", "insert characters");
    w(&v, "\033cabcdef\033[4D\033[2X"); is(&v, 0, "ab  ef", "erase characters");
    w(&v, "\033cA\r\nB\r\nC\033[2;1H\033[L"); is(&v, 1, "", "insert line"); is(&v, 2, "B", "insert line");
    w(&v, "\033[M"); is(&v, 1, "B", "delete line"); is(&v, 2, "C", "delete line");
    w(&v, "\033cA\r\nB\r\nC\033[2;2H\033[J"); is(&v, 1, "B", "erase below"); is(&v, 2, "", "erase below");

    w(&v, "\033cab\tc\tde"); is(&v, 0, "ab      c       de", "tabs");
    w(&v, "\033[2Z"); at_is(&v, 8, 0, "two tabs back");
    w(&v, "\033[99;99H"); at_is(&v, 19, 4, "a position outside: the corner");
    v.nrep = 0; w(&v, "\033[6n"); ok(v.nrep == 7 && !memcmp(v.rep, "\033[5;20R", 7), "the program is told where the cursor is");
    v.nrep = 0; w(&v, "\033[c"); ok(v.nrep == 5 && !memcmp(v.rep, "\033[?6c", 5), "the program is told what this is");

    w(&v, "\033cshell\033[?1049h\033[2J\033[Hvi"); is(&v, 0, "vi", "alternate screen");
    w(&v, "\r\n\n\n\n\n\n"); t = v.htotal;
    w(&v, "\033[?1049lX"); is(&v, 0, "shellX", "back from it"); ok(v.htotal == t, "the alternate screen keeps no history");

    w(&v, "\033c\033[1;31mR\033[0;38;5;200mP\033[48;2;255;0;0mT\033[mN");
    const vtcell_t *r = vt_row(&v, 0);
    ok(r[0].at == (VA_BOLD | VA_FG) && r[0].fg == 1, "bold red");
    ok(r[1].at == VA_FG && r[1].fg == 200, "a palette colour");
    ok(r[2].at == (VA_FG | VA_BG) && r[2].bg == 196, "a true colour as the nearest: %d", r[2].bg);
    ok(r[3].at == 0, "attributes off");
    ok(vt_rgb(196) == 0xff0000 && vt_rgb(232) == 0x080808 && vt_rgb(255) == 0xeeeeee, "palette");
    w(&v, "\033c\033[44m\033[K"); r = vt_row(&v, 0); ok(r[19].at == VA_BG && r[19].bg == 4, "erased cells keep the background colour");

    w(&v, "\033c\xc4\x9f\xc3\xbc\xe2\x82\xac|\xf0\x9f\x98\x80|\xff|e\xcc\x81"); is(&v, 0, "ğü€|\xef\xbf\xbd|\xef\xbf\xbd|e", "UTF-8, a character above 16 bits, a broken byte, a combining accent");
    w(&v, "\033c\xc4"); w(&v, "\xb1"); is(&v, 0, "ı", "a character in two pieces");
    w(&v, "\033c\033(0lqk\033(Bx\016a\033)0a\017a"); is(&v, 0, "┌─┐xa▒a", "line drawing characters");

    w(&v, "\033c\033]0;a title\007A\033]2;other\033\\B\033P1;2q junk\033\\C"); is(&v, 0, "ABC", "a title and a device string are not shown");
    ok(v.title_new && !strcmp(v.title, "other"), "title \"%s\"", v.title);
    w(&v, "\033c\033[12\rX\033[1;2\030Y\033[?9999h\033[5:3mZ"); ok(strstr(line(&v, 0), "Z") != NULL, "odd sequences: \"%s\"", line(&v, 0));
    w(&v, "\033c\007"); ok(v.bell, "the bell");
    w(&v, "\033[?1h"); ok(v.appkeys, "application cursor keys"); w(&v, "\033[?1l\033[?25l"); ok(!v.appkeys && !v.show, "hidden cursor");

    /* sizes */
    w(&v, "\033cL1\r\nL2\r\nL3\r\nL4\r\n$ ");
    vt_free(&v); vt_init(&v, 20, 8, 10);
    w(&v, "L1\r\nL2\r\nL3\r\nL4\r\nL5\r\nL6\r\nL7\r\n$ ");
    vt_resize(&v, 30, 5); is(&v, 4, "$", "fewer rows"); is(&v, 0, "L4", "fewer rows"); is(&v, -1, "L3", "the top ones are history"); at_is(&v, 2, 4, "fewer rows");
    vt_resize(&v, 24, 10); is(&v, 4, "$", "more rows"); is(&v, 9, "", "more rows"); is(&v, -3, "L1", "history stays"); at_is(&v, 2, 4, "more rows");
    vt_resize(&v, 1, 1); ok(v.w == VT_MINC && v.h == VT_MINR, "the smallest size is %d x %d", v.w, v.h);
    vt_free(&v);

    /* random bytes and sequences: no access outside (make test-term builds
     * with the address sanitizer), the cursor stays on the screen */
    srand(1);
    vt_init(&v, 33, 7, 5);
    int wrong = 0;
    for (int i = 0; i < 300000; i++) {
        static const char F[] = "@ABCDEFGHIJKLMPSTXZ`abcdefghlmnrstu";
        char b[64];
        int n;
        switch (rand() % 6) {
        case 0: b[0] = (char)rand(); n = 1; break;
        case 1: n = snprintf(b, sizeof b, "\033[%d;%d%c", rand() % 40, rand() % 40, F[rand() % (sizeof F - 1)]); break;
        case 2: n = snprintf(b, sizeof b, "\033[?%d%c", (int[]){ 1, 6, 7, 25, 47, 1047, 1048, 1049 }[rand() % 8], rand() % 2 ? 'h' : 'l'); break;
        case 3: n = snprintf(b, sizeof b, "\033%c", 32 + rand() % 95); break;
        case 4: n = snprintf(b, sizeof b, "\033[%c", F[rand() % (sizeof F - 1)]); break;
        default: n = snprintf(b, sizeof b, "text%d\r\n", i); break;
        }
        vt_write(&v, b, (size_t)n);
        if (i % 5000 == 4999) vt_resize(&v, 20 + rand() % 60, 5 + rand() % 20);
        if (v.x < 0 || v.x >= v.w || v.y < 0 || v.y >= v.h || v.top < 0 || v.bot >= v.h || v.top >= v.bot || v.hlen > v.hcap) wrong++;
        v.nrep = 0;
    }
    ok(!wrong, "300000 random sequences");
    vt_free(&v);
}

static void hold(kbmap_t *k, int code, int value)
{
    char o[KB_OUT];
    int act;
    kb_key(k, code, value, 0, o, &act);
}
static int press(kbmap_t *k, int code, char o[KB_OUT], int *act)
{
    int n = kb_key(k, code, 1, 0, o, act);
    hold(k, code, 0);
    return n;
}

static void keys(void)
{
    kbmap_t k;
    char o[KB_OUT];
    int act, n;
    for (int l = 0; l < kb_layouts; l++) {
        const char *s[3] = { LAYOUTS[l].plain, LAYOUTS[l].shift, LAYOUTS[l].altgr };
        for (int i = 0; i < 3; i++) if (s[i]) {
            int c = 0;
            while (nth(s[i], c)) c++;
            ok(c == 48, "layout %s, row %d: %d characters", kb_layout_id(l), i, c);
        }
    }
#define PRESS(code) (n = press(&k, code, o, &act))
#define HOLD(code, v) hold(&k, code, v)
#define SENDS(code, want, what) do { PRESS(code); ok(n == (int)sizeof want - 1 && !memcmp(o, want, sizeof want - 1), "%s", what); } while (0)
    kb_init(&k, 0);
    SENDS(KEY_A, "a", "US: a"); SENDS(KEY_ENTER, "\r", "Enter"); SENDS(KEY_BACKSPACE, "\177", "Backspace");
    SENDS(KEY_UP, "\033[A", "Up"); SENDS(KEY_F1, "\033OP", "F1"); SENDS(KEY_F5, "\033[15~", "F5"); SENDS(KEY_DELETE, "\033[3~", "Delete");
    n = kb_key(&k, KEY_UP, 1, 1, o, &act); ok(n == 3 && !memcmp(o, "\033OA", 3), "Up for a program that asked for application codes");
    SENDS(KEY_KP7, "7", "keypad"); SENDS(KEY_NUMLOCK, "", "Num Lock"); SENDS(KEY_KP7, "\033[H", "keypad without Num Lock");
    HOLD(KEY_LEFTSHIFT, 1); SENDS(KEY_2, "@", "Shift+2"); SENDS(KEY_TAB, "\033[Z", "Shift+Tab");
    PRESS(KEY_PAGEUP); ok(n == 0 && act == KB_BACK, "Shift+Page Up scrolls back");
    HOLD(KEY_LEFTSHIFT, 0); HOLD(KEY_LEFTCTRL, 1);
    SENDS(KEY_C, "\003", "Ctrl+C"); SENDS(KEY_D, "\004", "Ctrl+D"); SENDS(KEY_LEFTBRACE, "\033", "Ctrl+["); SENDS(KEY_SPACE, "\0", "Ctrl+Space");
    SENDS(KEY_LEFT, "\033[1;5D", "Ctrl+Left");
    HOLD(KEY_LEFTALT, 1); PRESS(KEY_T); ok(n == 0 && act == KB_CLOSE, "Ctrl+Alt+T leaves"); PRESS(KEY_K); ok(act == KB_LAYOUT, "Ctrl+Alt+K: next layout");
    HOLD(KEY_LEFTCTRL, 0); SENDS(KEY_B, "\033b", "Alt+B"); HOLD(KEY_LEFTALT, 0);
    n = kb_key(&k, KEY_X, 2, 0, o, &act); ok(n == 0, "a key that was down before repeats: nothing");
    kb_key(&k, KEY_X, 1, 0, o, &act); n = kb_key(&k, KEY_X, 2, 0, o, &act); ok(n == 1 && o[0] == 'x', "a held key repeats");
    SENDS(KEY_CAPSLOCK, "", "Caps Lock"); SENDS(KEY_A, "A", "a with Caps Lock"); SENDS(KEY_1, "1", "1 with Caps Lock");

    kb_init(&k, kb_layout_find("tr"));
    SENDS(KEY_I, "ı", "Turkish: the I key"); SENDS(KEY_APOSTROPHE, "i", "Turkish: i"); SENDS(KEY_LEFTBRACE, "ğ", "Turkish: ğ"); SENDS(KEY_SLASH, ".", "Turkish: .");
    HOLD(KEY_LEFTSHIFT, 1); SENDS(KEY_7, "/", "Turkish: Shift+7 is /"); SENDS(KEY_APOSTROPHE, "İ", "Turkish: İ"); HOLD(KEY_LEFTSHIFT, 0);
    HOLD(KEY_RIGHTALT, 1); SENDS(KEY_Q, "@", "Turkish: AltGr+Q"); SENDS(KEY_MINUS, "\\", "Turkish: AltGr+*"); SENDS(KEY_EQUAL, "|", "Turkish: AltGr+-");
    SENDS(KEY_7, "{", "Turkish: AltGr+7"); HOLD(KEY_RIGHTALT, 0);
    SENDS(KEY_CAPSLOCK, "", "Caps Lock"); SENDS(KEY_I, "I", "Turkish Caps: I"); SENDS(KEY_APOSTROPHE, "İ", "Turkish Caps: İ"); SENDS(KEY_CAPSLOCK, "", "Caps Lock");
    HOLD(KEY_LEFTCTRL, 1); SENDS(KEY_I, "\t", "Turkish: Ctrl+ı as Ctrl+I"); HOLD(KEY_LEFTCTRL, 0);
    kb_init(&k, kb_layout_find("de"));
    SENDS(KEY_Y, "z", "German: z"); HOLD(KEY_RIGHTALT, 1); SENDS(KEY_Q, "@", "German: @"); HOLD(KEY_RIGHTALT, 0);
}

/* reads until want is seen or 5 s pass */
static int expect(int fd, vt_t *v, char *all, size_t cap, const char *want)
{
    size_t n = strlen(all);
    for (int i = 0; i < 100; i++) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 50) > 0) {
            ssize_t r = read(fd, all + n, cap - 1 - n);
            if (r <= 0) return strstr(all, want) != NULL;
            if (v) vt_write(v, all + n, (size_t)r);
            n += (size_t)r;
            all[n] = 0;
        }
        if (strstr(all, want)) return 1;
    }
    return 0;
}

static void shell(void)
{
    static char b[200000];
    char err[160] = "";
    pid_t pid = 0;
    int m = pty_spawn(80, 24, "test", &pid, err, sizeof err);
    ok(m >= 0, "a shell on a pseudo terminal%s", err);
    if (m < 0) return;
    const char *c = "stty size; echo \"T=$TERM W=$DSOMOD_TERM P=$LD_PRELOAD.\"; tty; echo en\"\"d1\n";
    ok(write(m, c, strlen(c)) > 0 && expect(m, NULL, b, sizeof b, "end1"), "it answers");
    ok(strstr(b, "24 80") != NULL, "its size"); ok(strstr(b, "T=xterm W=test P=.") != NULL, "its environment"); ok(strstr(b, "/dev/pts/") != NULL, "its terminal");
    pty_size(m, 100, 30);
    b[0] = 0; c = "stty size; echo en\"\"d2\n";
    ok(write(m, c, strlen(c)) > 0 && expect(m, NULL, b, sizeof b, "end2") && strstr(b, "30 100"), "a new size");
    b[0] = 0; c = "sleep 100; echo \"rc=$?\"\n";
    if (write(m, c, strlen(c)) < 0) {}
    usleep(300000);
    if (write(m, "\003", 1) < 0) {}
    c = "echo en\"\"d3\n"; if (write(m, c, strlen(c)) < 0) {}
    ok(expect(m, NULL, b, sizeof b, "end3"), "Ctrl+C ends a program");
    ok(pty_end(m, pid) != 127 && kill(pid, 0) && errno == ESRCH, "closing the terminal ends the shell");
}

static int web_start(int sv[2], int ct[2], pid_t *p)
{
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) || socketpair(AF_UNIX, SOCK_SEQPACKET, 0, ct)) return -1;
    if ((*p = fork()) == 0) { close(sv[0]); close(ct[0]); term_web(sv[1], ct[1], 60, 12, "cafe"); }
    close(sv[1]); close(ct[1]);
    return 0;
}
static int gone(pid_t p)
{
    for (int i = 0; i < 60; i++) { if (waitpid(p, NULL, WNOHANG) == p) return 1; usleep(50000); }
    return 0;
}

static void web(void)
{
    static char b[400000];
    int sv[2], ct[2];
    pid_t p;
    if (web_start(sv, ct, &p)) { ok(0, "socket pairs"); return; }
    ok(expect(sv[0], NULL, b, sizeof b, "\"c\":["), "the web session answers");
    ok(!strncmp(b, "HTTP/1.1 200 OK\r\n", 17) && strstr(b, "\r\n\r\n{\"id\":\"cafe\"}\n{") != NULL, "its first lines");
    ok(strstr(b, "\"s\":[60,12]") != NULL, "its size");
    const char *c = "iPS1=; printf '\\033[2J\\033[H\\033[31mre\"d\\\\\\033[0m plain\\n'; echo en\"\"d4\n";
    send(ct[0], c, strlen(c), 0);
    ok(expect(sv[0], NULL, b, sizeof b, "end4"), "a command");
    char *r = strstr(b, "[0,[\"re\\\"d\\\\\",640,\" plain\",0]]");
    ok(r != NULL, "a red word as JSON");
    b[0] = 0; send(ct[0], "r70 20", 6, 0);
    ok(expect(sv[0], NULL, b, sizeof b, "\"s\":[70,20]"), "a new size");
    b[0] = 0; c = "iseq 1 2000; echo en\"\"d5\n"; send(ct[0], c, strlen(c), 0);
    ok(expect(sv[0], NULL, b, sizeof b, "end5") && strstr(b, "\"h\":[[\"") != NULL, "2000 lines: %zu bytes of answer", strlen(b));
    b[0] = 0; send(ct[0], "iexit 3\n", 8, 0);
    ok(expect(sv[0], NULL, b, sizeof b, "{\"x\":3}\n"), "exit 3");
    ok(gone(p), "the session's process ends with it");
    close(sv[0]); close(ct[0]);

    if (web_start(sv, ct, &p)) { ok(0, "socket pairs"); return; }
    b[0] = 0; expect(sv[0], NULL, b, sizeof b, "\"c\":[");
    close(sv[0]);
    ok(gone(p), "the page goes away: the session ends");
    close(ct[0]);
    if (web_start(sv, ct, &p)) { ok(0, "socket pairs"); return; }
    b[0] = 0; expect(sv[0], NULL, b, sizeof b, "\"c\":[");
    close(ct[0]);
    ok(expect(sv[0], NULL, b, sizeof b, "{\"x\":-1}") && gone(p), "the web server goes away: the session ends");
    close(sv[0]);
    if (web_start(sv, ct, &p)) { ok(0, "socket pairs"); return; }
    b[0] = 0;
    ok(expect(sv[0], NULL, b, sizeof b, "{\"x\":-1}") && gone(p), "no sign of the page for a while: the session ends");
    close(sv[0]); close(ct[0]);
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "grid")) {
        vt_t v;
        char b[4096];
        size_t n;
        if (vt_init(&v, atoi(argv[2]), atoi(argv[3]), 0)) return 1;
        while ((n = fread(b, 1, sizeof b, stdin))) vt_write(&v, b, n);
        for (int y = 0; y < v.h; y++) puts(line(&v, y));
        printf("cursor %d %d\n", v.x, v.y);
        return 0;
    }
    signal(SIGPIPE, SIG_IGN);
    engine();
    keys();
    shell();
    web();
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
