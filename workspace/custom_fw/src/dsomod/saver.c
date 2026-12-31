/* saver.c - the screen savers: when one comes, and the job that runs it
 * (docs/SCREENSAVER.md; the pictures: saver_draw.c, the weather: weather.c).
 *
 *   dsomod saver show | off | status | set NAME VALUE | city [NAME] | weather
 *
 * It comes by itself after "Start After" minutes without a key, a knob or a
 * mouse, when the scope has nothing to do ("Start When"). The watcher
 * (ui.c, cmd_watch) counts the minutes with saver_watch() and then starts
 * "dsomod saver auto", which looks closer and stays when all is quiet.
 *
 * The job is an app over the whole LCD like the receiver (spec_shm.h, full =
 * 2): phoenix goes on, but takes no records and draws nothing, and its keys
 * come here. No setting of the scope is touched, so there is nothing to put
 * back: when the job ends, or dies, phoenix draws its screen again.
 *
 * Any key, any knob but V0 and the mouse end it, and do nothing else: the
 * keys stay here until they are let go and the knob rests. */
#include "saver.h"
#include "clock.h"
#include "dark.h"
#include "instr.h"
#include "meas.h"
#include "mui.h"
#include "spec_shm.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#define SAVER_CONF CONF_DIR "/saver.conf"
#define SAVER_LOCK "/tmp/dsomod-saver.lock"
#define SAVER_KEY  "/tmp/dsomod-saver.key"      /* when a key was pressed while one got ready (the watcher writes it) */
#define SAVER_LOG  "/tmp/dsomod-saver.log"      /* written when dsomod-saver.debug is there */
#define SAVER_NICE 10
#define AGAIN_MS   30000                        /* the scope was busy: look again then */
#define MIX_S      600                          /* Mix: another one after so many seconds */
#define WX_EVERY   1800                         /* s between two questions for the weather */
#define WX_RETRY   300                          /* s after one without an answer */
#define WX_OLD     (4 * 3600)                   /* s: too old to be shown */
#define QUIET_DIV  0.5                          /* a channel that moves by less than so many divisions has no signal */

/* ============================================================= settings */
typedef struct { int after, face, when, weather, h12; } saver_set_t;
enum { WHEN_SIGNAL, WHEN_CHANNELS, WHEN_ALWAYS };
static const char *const WHEN_ID[] = { "signal", "channels", "always" }, *const WX_ID[] = { "off", "c", "f" };

static int pick(const char *v, const char *const *l, int n) { for (int i = 0; i < n; i++) if (!strcmp(v, l[i])) return i; return -1; }

static void set_load(saver_set_t *s)
{
    conf_t c = { 0 };
    conf_load(&c, SAVER_CONF);
    s->after = (int)conf_int(&c, "AFTER", 0);
    if (s->after < 0 || s->after > 1440) s->after = 0;
    if ((s->face = pick(conf_get(&c, "SAVER", "flip"), SV_ID, SV_N + 1)) < 0) s->face = SV_FLIP;
    if ((s->when = pick(conf_get(&c, "WHEN", "signal"), WHEN_ID, 3)) < 0) s->when = WHEN_SIGNAL;
    if ((s->weather = pick(conf_get(&c, "WEATHER", "c"), WX_ID, 3)) < 0) s->weather = 1;
    s->h12 = conf_int(&c, "HOURS", 24) == 12;
}

/* the job's lock file has its pid, and " on" from when it has the screen: its first picture takes seconds */
static int g_job_on;
static int job_pid(void)
{
    g_job_on = 0;
    char b[16] = "";
    int fd = open(SAVER_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    g_job_on = n > 0 && strstr(b, " on");
    return n > 0 ? atoi(b) : 0;
}
int saver_busy(void) { return job_pid() > 1; }
void saver_close(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }
static int saver_open(void) { return job_pid() > 1 && g_job_on; }
int saver_on(void) { return saver_open(); }
static long long g_since;                       /* the watcher started this one then; 0: not the watcher */
static int key_since(void)
{
    FILE *f = g_since ? fopen(SAVER_KEY, "r") : NULL;
    long long t = 0;
    if (!f) return 0;
    if (fscanf(f, "%lld", &t) != 1) t = 0;
    fclose(f);
    return t >= g_since;
}
static void saver_kick(void) { int p = job_pid(); if (p > 1) kill(p, SIGUSR1); }

/* one setting, as in the menu; 0 ok */
static int set_one(const char *k, const char *v, char *msg, size_t n)
{
    static const struct { const char *id, *key; } K[] = { { "after", "AFTER" }, { "saver", "SAVER" }, { "when", "WHEN" }, { "weather", "WEATHER" }, { "hours", "HOURS" } };
    int i = 0, ok = 0;
    while (i < 5 && strcmp(k, K[i].id)) i++;
    if (i == 0) ok = v[0] && strlen(v) < 5 && !v[strspn(v, "0123456789")] && atoi(v) <= 1440;
    if (i == 1) ok = pick(v, SV_ID, SV_N + 1) >= 0;
    if (i == 2) ok = pick(v, WHEN_ID, 3) >= 0;
    if (i == 3) ok = pick(v, WX_ID, 3) >= 0;
    if (i == 4) ok = !strcmp(v, "24") || !strcmp(v, "12");
    if (!ok) { snprintf(msg, n, "Screen saver: no %.20s %.20s", k, v); return 2; }
    conf_t c = { 0 };
    conf_load(&c, SAVER_CONF);
    conf_set(&c, K[i].key, v);
    if (conf_save(&c, SAVER_CONF, SAVER_CONF_HEAD)) { snprintf(msg, n, "Screen saver: cannot store the setting"); return 1; }
    saver_kick();
    msg[0] = 0;
    return 0;
}

/* ============================================================== the job */
static volatile sig_atomic_t g_term, g_kick;
static volatile int g_beats;                    /* since the main loop came by */
static spec_shm_t *g_shm;
static mouse_t g_mouse;
static int g_debug;

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
/* the processor's time this program used itself, us: phoenix takes more than
 * half of it beside the saver, and a frame must not pay for that */
static int64_t cpu_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }
/* A picture takes seconds to draw the first time, and phoenix takes the screen back from a job that is silent for
 * three. A job that hangs is silent after half a minute */
static void on_beat(int s) { (void)s; if (g_shm && g_beats < 60) { g_beats++; g_shm->alive_us = now_us(); } }

static spec_shm_t *shm_make(void)
{
    int fd = open(SPEC_SHM, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || st.st_size != (off_t)sizeof(spec_shm_t))
        if (ftruncate(fd, 0) || ftruncate(fd, sizeof(spec_shm_t))) { close(fd); return NULL; }
    spec_shm_t *s = mmap(NULL, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (s == MAP_FAILED) return NULL;
    s->alive_us = now_us();
    s->on = 0; s->keys_on = 0; s->img_ready = -1; s->full = 0; s->dreq.seq = 0;
    s->keymask[0] = s->keymask[1] = 0xffffffffu;
    s->key_r = s->key_w;
    s->deep_r = s->deep_w;
    s->size = sizeof *s;
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

/* ---- the weather, asked by a child: it takes seconds */
static pid_t g_wx_pid;
static int g_wx_fd = -1;
static time_t g_wx_next;                        /* by the monotonic clock, s */
static char g_wx_err[96];
static weather_t g_wx;
static int g_wx_ok;

static void wx_start(void)
{
    int p[2];
    if (pipe(p)) return;
    g_wx_pid = fork();
    if (!g_wx_pid) {
        close(p[0]);
        struct itimerval z = { { 0, 0 }, { 0, 0 } };
        setitimer(ITIMER_REAL, &z, NULL);
        signal(SIGTERM, SIG_DFL);
        setpriority(PRIO_PROCESS, 0, 15);
        char m[96] = "";
        int r = wx_fetch(m, sizeof m);
        if (write(p[1], m, strlen(m))) {}
        _exit(r);
    }
    close(p[1]);
    if (g_wx_pid < 0) { close(p[0]); g_wx_pid = 0; return; }
    g_wx_fd = p[0];
}
static void weather(int wanted)
{
    time_t t = (time_t)(now_us() / 1000000);
    if (g_wx_pid) {
        int st;
        if (waitpid(g_wx_pid, &st, WNOHANG) != g_wx_pid) return;
        ssize_t n = read(g_wx_fd, g_wx_err, sizeof g_wx_err - 1);
        g_wx_err[n > 0 ? n : 0] = 0;
        close(g_wx_fd); g_wx_fd = -1; g_wx_pid = 0;
        int ok = WIFEXITED(st) && !WEXITSTATUS(st);
        if (g_debug) fprintf(stderr, "%s\n", g_wx_err);
        if (ok) { g_wx_err[0] = 0; g_wx_ok = !wx_load(&g_wx); }
        g_wx_next = t + (ok ? WX_EVERY : WX_RETRY);
        return;
    }
    if (wanted && t >= g_wx_next && wx_city(NULL, 0, NULL, NULL)) wx_start();
}

static void now_fill(sv_now_t *n, const saver_set_t *s, int face)
{
    struct timeval tv;
    struct tm tm;
    memset(n, 0, sizeof *n);
    gettimeofday(&tv, NULL);
    time_t t = tv.tv_sec;                       /* (the scope's clock holds local time) */
    localtime_r(&t, &tm);
    n->clock = t >= CLOCK_MIN;
    n->year = tm.tm_year + 1900; n->mon = tm.tm_mon + 1; n->day = tm.tm_mday; n->wd = tm.tm_wday;
    n->h = tm.tm_hour; n->m = tm.tm_min; n->s = tm.tm_sec > 59 ? 59 : tm.tm_sec; n->ms = (int)(tv.tv_usec / 1000);
    n->h12 = s->h12; n->fahr = s->weather == 2;
    if (s->weather && g_wx_ok && t - g_wx.at < WX_OLD && t - g_wx.at > -WX_OLD) { n->wx = 1; n->w = g_wx; }
    if (!n->clock) snprintf(n->note, sizeof n->note, "The clock is not set: Utility, System, Time Sync");
    else if (face == SV_WEATHER && !n->wx) {
        if (!s->weather) snprintf(n->note, sizeof n->note, "Weather is off: Utility, System, Screen Saver");
        else if (!wx_city(NULL, 0, NULL, NULL)) snprintf(n->note, sizeof n->note, "No city is set: web page, Info tab, Screen saver");
        else snprintf(n->note, sizeof n->note, "%.90s", g_wx_err[0] ? g_wx_err : "Asking for the weather\xe2\x80\xa6");
    }
}

/* Mix: the next one. Winter only comes from December to February */
static int mix_next(int face, const saver_set_t *s)
{
    sv_now_t n;
    now_fill(&n, s, -1);
    for (int i = 0; i < SV_N; i++) {
        face = (face + 1) % SV_N;
        if (face == SV_WEATHER && !n.wx) continue;
        if (face == SV_WINTER && n.clock && n.mon > 2 && n.mon < 12) continue;
        return face;
    }
    return SV_FLIP;
}

/* the keys: 0 nothing, 1 it is to end, else V0's steps * 2 */
static int g_held;                              /* keys that are down */
static int64_t g_last_key;
static int keys(void)
{
    static int up, down;
    int r = 0;
    if (!up) { up = panel_key_code("multi+"); down = panel_key_code("multi-"); }
    while (g_shm->key_r != g_shm->key_w) {
        spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
        g_shm->key_r++;
        g_last_key = now_us();
        if (k.code >= PANEL_KNOB_FIRST && k.code <= PANEL_KNOB_LAST) {
            if (k.value) continue;              /* a step is its release */
            if (r == 1) continue;
            if (k.code == up) r += 2; else if (k.code == down) r -= 2; else r = 1;
            continue;
        }
        if (k.value == 1) { g_held++; r = 1; } else if (!k.value) { if (g_held) g_held--; else r = 1; }
    }
    return r;
}
static int mouse_moved(void)
{
    static int x = -1, y;
    ptr_shm_t *p = mouse_shm();
    ptr_ev_t e;
    int id, tw, hit = 0;
    while (g_mouse.fd > 0 && mouse_read(&g_mouse, &e, &id, &tw)) if (e.type == PTR_DOWN) hit = 1;
    if (!p || !p->mice) { x = -1; return hit; }
    if (x < 0) { x = p->x; y = p->y; }
    return hit || abs(p->x - x) + abs(p->y - y) > 12;
}

/* somebody is connected to the SCPI port: a program is at work */
static int scpi_client(void)
{
    char l[256];
    int hit = 0;
    FILE *f = fopen("/proc/net/tcp", "r");
    if (!f) return 0;
    while (!hit && fgets(l, sizeof l, f)) {
        unsigned port, st;
        if (sscanf(l, " %*d: %*x:%x %*x:%*x %x", &port, &st) == 2 && port == 5025 && st == 1) hit = 1;
    }
    fclose(f);
    return hit;
}
/* the web page, or a program there, has read measurements or a record in the last half minute (web.c) */
static int web_measures(void)
{
    long at = 0;
    FILE *f = fopen(WEB_MEASURES, "r");
    if (!f) return 0;
    if (fscanf(f, "%ld", &at) != 1) at = 0;
    fclose(f);
    long now = (long)(now_us() / 1000000);
    return at && now >= at && now - at < 30;
}
static int remote_work(void) { return scpi_client() || web_measures(); }

static int job(int asked)
{
    int lk = open(SAVER_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644), rc = 0;
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) return 0;
    if (ftruncate(lk, 0)) {}
    if (file_exists("/tmp/dsomod-saver.debug") && freopen(SAVER_LOG, "a", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); g_debug = 1; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    sa.sa_handler = on_beat; sa.sa_flags = SA_RESTART;
    sigaction(SIGALRM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    dprintf(lk, "%d\n", (int)getpid());         /* (from here on it can be told to stop) */
    if (!asked && key_since()) { rc = 1; goto out; }                /* and until here a key was written down */

    saver_set_t s;
    sv_now_t n;
    char m_on[24];
    set_load(&s);
    g_wx_ok = !wx_load(&g_wx);
    if (g_wx_ok) g_wx_next = g_wx.at + WX_EVERY > time(NULL) ? (time_t)(now_us() / 1000000) + (g_wx.at + WX_EVERY - time(NULL)) : 0;
    if (g_wx_next > (time_t)(now_us() / 1000000) + WX_EVERY) g_wx_next = 0;          /* (the clock was set since) */
    const char *who = view_open();
    if (who) {
        char m[96];
        snprintf(m, sizeof m, "Screen saver: close %s first", who);
        if (asked) toast_post(m);
        rc = 1;
        goto out;
    }
    if (mui_open()) { rc = 1; goto out; }
    /* the picture first: phoenix shows its own until this one is ready */
    int face = s.face == SV_MIX ? mix_next((int)(now_us() / 1000000 % SV_N), &s) : s.face;
    uint32_t seed = (uint32_t)now_us() | 1;
    now_fill(&n, &s, face);
    int64_t t0 = now_us();
    if (sv_open(mui_fb(), face, &n, seed)) { if (asked) toast_post("Screen saver: not enough memory"); rc = 1; goto out; }
    if (g_debug) fprintf(stderr, "%s drawn in %d ms\n", SV_ID[face], (int)((now_us() - t0) / 1000));
    if (g_term || !(g_shm = shm_make())) { rc = 1; goto out; }
    g_shm->keys_on = 1; g_shm->full = 2; g_shm->on = 1;
    if (pwrite(lk, m_on, (size_t)snprintf(m_on, sizeof m_on, "%d on\n", (int)getpid()), 0)) {}
    struct itimerval beat = { { 0, 500000 }, { 0, 500000 } };
    setitimer(ITIMER_REAL, &beat, NULL);
    ins_pause(150);                             /* (what phoenix is drawing now) */
    mouse_open(&g_mouse, 0, 0, mui_fb()->w, mui_fb()->h, 0);
    setpriority(PRIO_PROCESS, 0, SAVER_NICE);

    int64_t start = now_us(), next = start, hint_off = 0, mix_at = start + MIX_S * 1000000LL, gone = 0, stat_t = start, stat_cpu = 0;
    int ending = 0, steps = 0, want = -1, by_hand = 0, frames = 0, work = remote_work();
    int64_t work_t = start;
    long px = 0;
    if (asked) { sv_hint("Turn V0: another one    Any key: back"); hint_off = start + 6000000; }
    g_last_key = 0;
    while (!g_term) {
        int64_t t = now_us();
        g_beats = 0;
        g_shm->alive_us = t;
        int k = keys();
        if (k == 1 || mouse_moved()) ending = 1; else steps += k / 2;
        /* the end: when the key is up and the knob rests, or it hangs */
        if (ending && ((!g_held && t - g_last_key > 250000) || t - g_last_key > 3000000)) break;
        if (phoenix_pid() > 1) gone = 0; else if (!gone) gone = t; else if (t - gone > 1500000) break;
        /* phoenix takes no records now: a program that starts to measure gets the scope back */
        if (t - work_t > 1000000) {
            int w = remote_work();
            work_t = t;
            if (w && !work) { if (g_debug) fprintf(stderr, "a program measures\n"); break; }
            work = w;
        }
        if (g_kick) {                           /* a setting is another one, or the city */
            saver_set_t was = s;
            g_kick = 0;
            set_load(&s);
            g_wx_ok = !wx_load(&g_wx);
            if (!g_wx_ok || g_wx_err[0]) g_wx_next = 0;      /* another city, or a second try */
            if (s.face != was.face) want = s.face == SV_MIX ? mix_next(face, &s) : s.face;
            else if (s.h12 != was.h12 || s.weather != was.weather) want = face;     /* drawn anew */
        }
        if (s.face == SV_MIX && t > mix_at) { mix_at = t + MIX_S * 1000000LL; int f = mix_next(face, &s); if (f != face) want = f; }
        if (steps && !ending && t - g_last_key > 200000) {                   /* V0 rests: another one, and it is the setting now */
            char e[96];
            want = ((face + steps) % SV_N + SV_N) % SV_N;
            steps = 0; by_hand = 1;
            set_one("saver", SV_ID[want], e, sizeof e);
            g_kick = 0;
            s.face = want;
            snprintf(e, sizeof e, "%s\xe2\x80\xa6", SV_NAME[want]);
            sv_hint(e);                          /* the drawing takes a while */
            now_fill(&n, &s, face);
            sv_frame(&n, (t - start) / 1000);
        }
        if (want >= 0 && !ending) {
            face = want; want = -1;
            sv_close();
            now_fill(&n, &s, face);
            t0 = now_us();
            if (sv_open(mui_fb(), face, &n, seed += 7919)) { toast_post("Screen saver: not enough memory"); break; }
            start = next = t = now_us();
            if (g_debug) fprintf(stderr, "%s drawn in %d ms\n", SV_ID[face], (int)((t - t0) / 1000));
            sv_hint(by_hand ? SV_NAME[face] : NULL);
            hint_off = by_hand ? t + 3000000 : 0;
            by_hand = 0;
        }
        weather(s.weather && (face != SV_WINTER || g_wx_ok || s.face == SV_MIX));
        if (hint_off && t > hint_off) { sv_hint(NULL); hint_off = 0; }
        if (t >= next) {
            now_fill(&n, &s, face);
            int64_t c = cpu_us();
            int w = sv_frame(&n, (t - start) / 1000), cost = (int)((cpu_us() - c) / 1000);
            next = t + 1000LL * (w > 3 * cost ? w : 3 * cost);               /* never more than a third of the processor */
            frames++; px += sv_pixels;
        }
        if (g_debug && t - stat_t > 10000000) {
            struct rusage u;
            getrusage(RUSAGE_SELF, &u);
            int64_t c = u.ru_utime.tv_sec * 1000000LL + u.ru_utime.tv_usec + u.ru_stime.tv_sec * 1000000LL + u.ru_stime.tv_usec;
            fprintf(stderr, "%s: %.1f frames/s, %ld points/s, %.0f %% of the processor\n", SV_ID[face], frames * 1e6 / (t - stat_t), (long)(px * 1000000LL / (t - stat_t)), 100. * (c - stat_cpu) / (t - stat_t));
            stat_t = t; stat_cpu = c; frames = 0; px = 0;
        }
        int64_t left = next - now_us();
        ins_nap(left < 2000 ? 2 : left > 40000 ? 40 : (long)(left / 1000), &g_term);
    }
out:
    if (g_shm) { g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0; }
    struct itimerval z = { { 0, 0 }, { 0, 0 } };
    setitimer(ITIMER_REAL, &z, NULL);
    if (g_wx_pid) kill(g_wx_pid, SIGTERM);
    mouse_close(&g_mouse);
    sv_close();
    mui_close();
    if (g_shm) unlink(SPEC_SHM);
    if (ftruncate(lk, 0)) {}
    close(lk);
    return rc;
}

static int guard(int asked)                     /* the job in a process of its own: when it dies, its shared memory goes */
{
    signal(SIGHUP, SIG_IGN);
    pid_t p = fork();
    if (p < 0) return 1;
    if (!p) _exit(job(asked));
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (WIFSIGNALED(st)) { unlink(SPEC_SHM); klog("the screen saver stopped with signal %d", WTERMSIG(st)); return 1; }
    return WEXITSTATUS(st);
}

/* ============================================================ when it comes */
static int is(const char *a, const char *b) { return !strncasecmp(a, b, strlen(b)); }

/* why it is not to come now; NULL: it may */
static const char *busy(const saver_set_t *s)
{
    char a[64];
    const char *w;
    if (dark_on()) return "the display is off";
    if (phoenix_pid() < 2 || !scpi_available()) return "phoenix is not there";
    if ((w = view_open())) return w;
    if (logger_running()) return "the logger runs";
    conf_t mq = { 0 };
    conf_load(&mq, CONF_DIR "/mqtt.conf");
    if (conf_int(&mq, "ENABLED", 0) == 1) return "MQTT sends the readings";
    if (scpi_client()) return "a program is connected";
    if (web_measures()) return "the web page measures";
    /* one that waits for its trigger must not miss it */
    if (ins_running() == 1 && !ins_ask(":TRIGger:SWEep?", a, sizeof a) && !is(a, "AUTO")) return "it waits for a trigger";
    if (s->when == WHEN_ALWAYS) return NULL;
    int on[2];
    for (int c = 0; c < 2; c++) {
        char q[32];
        snprintf(q, sizeof q, ":CHANnel%d:DISPlay?", c + 1);
        if (ins_ask(q, a, sizeof a)) return "no answer";
        on[c] = is(a, "ON") || a[0] == '1';
    }
    if (!on[0] && !on[1]) return NULL;
    if (s->when == WHEN_CHANNELS) return "a channel is on";
    /* a record that stands still says nothing about the input, but nobody measures with it */
    if (ins_running() == 0) return NULL;
    double div[2] = { 0, 0 };
    for (int c = 0; c < 2; c++) if (on[c]) {
        char q[32];
        snprintf(q, sizeof q, ":CHANnel%d:SCALe?", c + 1);
        if (ins_askd(q, &div[c]) || div[c] <= 0) return "no answer";
    }
    int top = 0, low = 0, seen = 0;
    while (top < MEAS_ITEMS && strcmp(meas_item_name[top], "Vmax")) top++;
    while (low < MEAS_ITEMS && strcmp(meas_item_name[low], "Vmin")) low++;
    if (top == MEAS_ITEMS || low == MEAS_ITEMS) return "no measurement";
    /* phoenix works out only what is on its screen or was asked for: so ask, and a channel
     * without a value is one that nothing is known about, not a quiet one.
     * The highest and the lowest of several records together: a slow signal, or one that is
     * far too fast for the time base, is nearly flat in each of them, but at another height */
    const uint32_t both = 1u << top | 1u << low, want[MEAS_CH] = { on[0] ? both : 0, on[1] ? both : 0 };
    double hi[2] = { -1e30, -1e30 }, lo[2] = { 1e30, 1e30 };
    for (int i = 0; i < 24 && seen < 10; i++) {      /* a signal a multiple of the sample rate: four are at one height by chance 1 time in 60 */
        static meas_t m;
        meas_read_items(&m, want);
        if (m.status == 1) {
            int known = 1;
            for (int c = 0; c < 2; c++) if (on[c]) {
                if ((m.mask[c] & both) != both) { known = 0; continue; }
                if (m.v[c][top] > hi[c]) hi[c] = m.v[c][top];
                if (m.v[c][low] < lo[c]) lo[c] = m.v[c][low];
                if (hi[c] - lo[c] > QUIET_DIV * div[c]) return c ? "CH2 has a signal" : "CH1 has a signal";
            }
            seen += known;
        }
        ins_pause(250);
    }
    return seen ? NULL : "no measurement";
}

static int automatic(void)
{
    saver_set_t s;
    set_load(&s);
    if (!s.after || saver_busy()) return 0;
    const char *w = busy(&s);
    if (!w && key_since()) w = "a key was pressed";
    if (file_exists("/tmp/dsomod-saver.debug")) { FILE *f = fopen(SAVER_LOG, "a"); if (f) { fprintf(f, "auto: %s\n", w ? w : "it comes"); fclose(f); } }
    if (w) return 3;
    return guard(0);
}

/* The watcher's: each time round its loop (four times a second and with each
 * event). 1: it wants to see the events */
int saver_watch(int pressed)
{
    static long last, looked, tried, begun;
    static int after = -1;
    long now = (long)ins_now_ms();
    if (!last) last = now;
    static int px, py;                          /* a mouse that moves without a click is no key */
    const ptr_shm_t *m = after > 0 ? mouse_shm() : NULL;
    if (m && m->mice && (m->x != px || m->y != py)) { px = m->x; py = m->y; pressed = 1; }
    if (pressed) {                              /* a key while it looks for a signal or draws its first picture: not now */
        if (begun && now - begun < 30000) {
            FILE *f = fopen(SAVER_KEY, "w");
            if (f) { fprintf(f, "%ld\n", now); fclose(f); }
            if (saver_busy() && !g_job_on) saver_close();
        }
        begun = 0;
        last = now; tried = 0;
    }
    if (after < 0 || now - looked > 5000) {     /* the setting is another one since */
        static struct timespec was;
        struct stat st;
        looked = now;
        if (stat(SAVER_CONF, &st)) { st.st_mtim.tv_sec = 0; st.st_mtim.tv_nsec = 0; }
        if (after < 0 || st.st_mtim.tv_sec != was.tv_sec || st.st_mtim.tv_nsec != was.tv_nsec) {
            saver_set_t s;
            was = st.st_mtim;
            set_load(&s);
            if (s.after != after) last = now;
            after = s.after;
        }
        if (after && (dark_on() || saver_busy() || phoenix_pid() < 2)) { last = now; tried = 0; }
    }
    if (after > 0 && now - last >= after * 60000L && (!tried || now - tried >= AGAIN_MS)) {
        char since[24];
        const char *const a[] = { "dsomod", "saver", "auto", since, NULL };
        snprintf(since, sizeof since, "%ld", now);
        tried = begun = now;
        ins_detach(a);
    }
    return after > 0;
}

/* =============================================================== control */
int saver_show(void)                            /* from the menu: on phoenix's UI thread, so it only starts the job */
{
    if (!scpi_available()) { puts("Screen saver: phoenix's hooks are not running"); return 1; }
    const char *const a[] = { "dsomod", "saver", "run", NULL };
    if (ins_detach(a)) { puts("Screen saver: cannot start"); return 1; }
    puts("Screen saver: a moment\xe2\x80\xa6");     /* (its picture takes a few seconds) */
    return 0;
}

char *saver_json(void)                          /* GET /api/saver; malloc'd */
{
    saver_set_t s;
    weather_t w;
    char city[48] = "", q[200] = "", *b = malloc(700);
    size_t k = 0;
    if (!b) return NULL;
    set_load(&s);
    wx_city(city, sizeof city, NULL, NULL);
    for (const char *p = city; *p && k + 3 < sizeof q; p++) { if (*p == '"' || *p == '\\') q[k++] = '\\'; q[k++] = *p; }
    q[k] = 0;
    int n = snprintf(b, 700, "{\"open\":%d,\"after\":%d,\"saver\":\"%s\",\"name\":\"%s\",\"when\":\"%s\",\"weather\":\"%s\",\"hours\":%d,\"city\":\"%s\"",
                     saver_open(), s.after, SV_ID[s.face], SV_NAME[s.face], WHEN_ID[s.when], WX_ID[s.weather], s.h12 ? 12 : 24, q);
    if (!wx_load(&w)) n += snprintf(b + n, 700 - (size_t)n, ",\"now\":{\"temp10\":%d,\"text\":\"%s\",\"age\":%lld}", w.temp, wx_kind(w.code).text, (long long)(time(NULL) - w.at));
    snprintf(b + n, 700 - (size_t)n, "}\n");
    return b;
}

/* "city" waits for the network, up to half a minute; 0 ok */
int saver_set(const char *k, const char *v, char *msg, size_t n)
{
    for (const char *p = v; *p; p++) if ((unsigned char)*p < 32) { snprintf(msg, n, "Screen saver: not a value"); return 2; }
    if (!strcmp(k, "show")) { msg[0] = 0; if (v[0] == '0') { saver_close(); return 0; } return saver_show(); }
    if (!strcmp(k, "city")) {
        int r = wx_city_set(v, msg, n);
        if (!r) {
            char m[96];
            if (v[0] && !wx_fetch(m, sizeof m)) snprintf(msg, n, "%s", m);
            saver_kick();
        }
        return r;
    }
    return set_one(k, v, msg, n);
}

int cmd_saver(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    char msg[128] = "";
    if (!strcmp(c, "show") || !strcmp(c, "on")) return saver_show();
    if (!strcmp(c, "run")) return guard(1);
    if (!strcmp(c, "auto")) { g_since = argc > 2 ? atoll(argv[2]) : 0; return automatic(); }
    if (!strcmp(c, "off")) {
        saver_close();
        for (int i = 0; i < 100 && saver_busy(); i++) ins_pause(50);
        puts(saver_busy() ? "Screen saver: did not stop" : "Screen saver: closed");
        return saver_busy();
    }
    if (!strcmp(c, "status")) {
        char *b = saver_json();
        if (b) fputs(b, stdout);
        free(b);
        return 0;
    }
    int r = 2;
    if (!strcmp(c, "set") && argc > 3) r = saver_set(argv[2], argv[3], msg, sizeof msg);
    else if (!strcmp(c, "city")) {
        char v[80] = "";
        for (int i = 2; i < argc; i++) { size_t l = strlen(v); snprintf(v + l, sizeof v - l, "%s%s", i > 2 ? " " : "", argv[i]); }
        if (argc > 2) r = saver_set("city", !strcmp(v, "-") ? "" : v, msg, sizeof msg);
        else { r = 0; if (!wx_city(msg, sizeof msg, NULL, NULL)) snprintf(msg, sizeof msg, "no city is set"); }
    } else if (!strcmp(c, "weather")) r = wx_fetch(msg, sizeof msg);
    else {
        fprintf(stderr, "usage: dsomod saver show | off | status | weather | city [NAME|-] |\n"
                        "       set after MINUTES | saver flip|dial|weather|winter|scope|mix | when signal|channels|always | weather off|c|f | hours 24|12\n");
        return 2;
    }
    if (msg[0]) puts(msg);
    return r;
}
