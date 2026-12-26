/* tv_job.c - Utility > Apps > TV: an analog PAL B/G television on the LCD,
 * or the picture of a composite video signal (docs/TV.md).
 *
 *   dsomod tv on                   open the screen (the menu item)
 *   dsomod tv off                  close it
 *   dsomod tv set NAME VALUE       channel E3, freq 55.25M, mode colour|gapless,
 *                                  colour on, input ch1, sound on, rate auto|8..31,
 *                                  range auto, bright -20 ...
 *   dsomod tv set source video     composite video at the input instead of the antenna; system auto|pal|ntsc|secam|b/w,
 *                                  mode fast|sharp
 *   dsomod tv status               what it sees, as JSON
 *   dsomod tv run                  the job, in the foreground
 *   dsomod tv set record FILE      what the stream brings, up to 8 MB, into a file
 *   dsomod tv play FILE            such a recording on the screen, again and again
 *   dsomod tv bench FILE           and decoded as fast as it goes, timed
 *
 * The antenna is at CH1 or CH2. A channel is 7 MHz wide, more than the wire
 * from the FPGA carries without a gap at the rate that holds it (17 to 31
 * MSa/s). So phoenix goes to roll mode, and nograb.so's stream (proll.c,
 * dreq.raw) reads runs of the FPGA's ring as they are written and leaves out
 * what comes meanwhile: about 40 % of the time is read. The samples
 * themselves lie in the shared memory; this job turns each run into lines of
 * the picture (tv.c), which go where they belong in the frame. A still
 * picture is whole after a few fields; one that moves is put together from
 * bands of lines of different moments. Its sound comes in pieces then.
 *
 * Mode Gapless reads all of the time instead, at 8 to 10.4 MSa/s (dreq.raw
 * without dreq.run): the picture folds onto itself there, so it is black and
 * white and 1.5 to 3.5 MHz wide, but the sound has no gaps. The sound goes to
 * the web page (/api/tv/audio, pieces of half a second, as the receiver's),
 * and so does the picture (/api/tv/frame), while the page asks for them.
 *
 * Source Video in: no carrier, the signal of a camera, a recorder or an old
 * computer itself (cvbs.c). Mode Fast reads all of the time at 10.4 MSa/s and
 * decodes whole fields, one after the other, leaving out those that come
 * meanwhile; mode Sharp takes runs at 20.8 MSa/s.
 *
 * phoenix goes on underneath, as with the receiver (sdr_job.c): settings go to
 * it over SCPI, are read first and put back at the end; a second process does
 * that if the job dies.
 */
#define MUI_SHORT
#include "tv.h"
#include "cvbs.h"
#include "mui.h"
#include "instr.h"
#include "mcalc.h"
#include "spec_shm.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TV_LOCK  "/tmp/dsomod-tv.lock"          /* the job's pid */
#define TV_JSON  "/tmp/dsomod-tv.json"          /* what it sees (dsomod tv status) */
#define TV_SAVED "/tmp/dsomod-tv.saved"         /* phoenix's settings, until they are back */
#define TV_CMD   "/tmp/dsomod-tv.cmd"           /* NAME VALUE lines for the job (SIGUSR1) */
#define TV_LOG   "/tmp/dsomod-tv.log"           /* every 2 s what the stream and the job did (docs/TV.md, "Measured") */
#define TV_WEB   "/tmp/dsomod-tv.web"           /* touched by the web page while it listens / watches (web.c) */
#define TV_WAV   "/tmp/dsomod-tv-%u.wav"        /* the last 8 pieces of sound */
#define TV_BMP   "/tmp/dsomod-tv.bmp"           /* the picture, while the web page watches */
#define TV_CONF  CONF_DIR "/tv.conf"

#define RUN      20480                          /* samples a run: a quarter of the FPGA's ring (proll.c's longest) */
#define UNIT     64
#define CHUNK    32768                          /* Gapless: samples taken at a time */
#define PX       12                             /* the picture on the LCD */
#define PY       30
#define PW       600
#define PH       450

/* the channels: CCIR B (VHF), the picture's carrier */
static const struct { const char *name; double f; } CH[] = {
    { "E2", 48.25e6 }, { "E3", 55.25e6 }, { "E4", 62.25e6 }, { "E5", 175.25e6 }, { "E6", 182.25e6 }, { "E7", 189.25e6 },
    { "E8", 196.25e6 }, { "E9", 203.25e6 }, { "E10", 210.25e6 }, { "E11", 217.25e6 }, { "E12", 224.25e6 },
};
#define NCH ((int)(sizeof CH / sizeof *CH))

/* tv.conf */
static struct {
    int ch;                                     /* CH[]'s; -1: f is free */
    double f;
    int input;                                  /* 0 CH1, 1 CH2 */
    int mode;                                   /* 0 colour, in runs; 1 gapless */
    int colour;
    int sound;
    int rate;                                   /* 0: tv_pick()'s / tv_pick_gapless()'s; else 250 MHz / rate */
    int vdiv;                                   /* 0 auto, else MC_VD's step + 1 */
    int bright, contrast, sat;                  /* -50 .. 50 */
    int src;                                    /* 0 the antenna, 1 composite video */
    int vmode;                                  /* video: 0 fast, without gaps; 1 sharp, in runs */
    int sys;                                    /* video: CV_AUTO, or what it is */
    int tint;                                   /* video, NTSC: -50 .. 50 */
    int vrange;                                 /* as vdiv, for video */
} S, S_was;

static tv_t g_tv;
static cv_t g_cv;                               /* (draws into g_tv's frame) */
static uint32_t g_geom;                         /* g_cv.geom that is on the screen */
static spec_shm_t *g_shm;
static volatile sig_atomic_t g_term, g_kick;
static int g_quit, g_dead, g_debug, g_dirty = 1, g_retune = 1, g_freeze;
static mouse_t g_mouse;
static char g_msg[96];
static int64_t g_msg_us;

static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }
static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#define DBG(...) do { if (g_debug) { fprintf(stderr, "%7.2f ", (double)(now_us() % 1000000000) / 1e6); fprintf(stderr, __VA_ARGS__); } } while (0)

static void say(int ms, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(int ms, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_msg, sizeof g_msg, fmt, ap);
    va_end(ap);
    g_msg_us = ms ? now_us() + ms * 1000LL : 0;
    g_dirty = 1;
}

/* ============================================================ settings */
static int clampi(long v, int lo, int hi, int def) { return v < lo || v > hi ? def : (int)v; }

static void set_load(void)
{
    conf_t c = { 0 };
    conf_load(&c, TV_CONF);
    S.ch = clampi(conf_int(&c, "CHANNEL", 1), -1, NCH - 1, 1);
    S.f = conf_int(&c, "FREQ", 0);
    if (S.ch >= 0 || !(S.f >= 40e6 && S.f <= 245e6)) S.f = CH[S.ch >= 0 ? S.ch : 1].f;
    if (S.ch < 0 && !(S.f > 0)) S.ch = 1;
    S.input = conf_int(&c, "INPUT", 1) == 2;
    S.mode = conf_int(&c, "MODE", 0) == 1;
    S.colour = conf_int(&c, "COLOUR", 1) != 0;
    S.sound = conf_int(&c, "SOUND", 1) != 0;
    S.rate = clampi(conf_int(&c, "RATE", 0), 0, 31, 0);
    if (S.rate && (S.mode ? S.rate < 24 : S.rate < 8 || S.rate > 14)) S.rate = 0;
    S.vdiv = clampi(conf_int(&c, "RANGE", 0), 0, MC_NS, 0);
    S.bright = clampi(conf_int(&c, "BRIGHTNESS", 0), -50, 50, 0);
    S.contrast = clampi(conf_int(&c, "CONTRAST", 0), -50, 50, 0);
    S.sat = clampi(conf_int(&c, "SATURATION", 0), -50, 50, 0);
    S.src = conf_int(&c, "SOURCE", 0) == 1;
    S.vmode = conf_int(&c, "VIDEO_MODE", 0) == 1;
    S.sys = clampi(conf_int(&c, "SYSTEM", 0), CV_AUTO, CV_MONO, CV_AUTO);
    S.tint = clampi(conf_int(&c, "TINT", 0), -50, 50, 0);
    S.vrange = clampi(conf_int(&c, "VIDEO_RANGE", 0), 0, MC_NS, 0);
    S_was = S;
}

static void set_save(void)
{
    if (!memcmp(&S, &S_was, sizeof S)) return;
    conf_t c = { 0 };
    conf_set_int(&c, "CHANNEL", S.ch);
    conf_set_int(&c, "FREQ", lrint(S.f));
    conf_set_int(&c, "INPUT", S.input + 1);
    conf_set_int(&c, "MODE", S.mode);
    conf_set_int(&c, "COLOUR", S.colour);
    conf_set_int(&c, "SOUND", S.sound);
    conf_set_int(&c, "RATE", S.rate);
    conf_set_int(&c, "RANGE", S.vdiv);
    conf_set_int(&c, "BRIGHTNESS", S.bright);
    conf_set_int(&c, "CONTRAST", S.contrast);
    conf_set_int(&c, "SATURATION", S.sat);
    conf_set_int(&c, "SOURCE", S.src);
    conf_set_int(&c, "VIDEO_MODE", S.vmode);
    conf_set_int(&c, "SYSTEM", S.sys);
    conf_set_int(&c, "TINT", S.tint);
    conf_set_int(&c, "VIDEO_RANGE", S.vrange);
    conf_save(&c, TV_CONF, "# dsomod tv: the TV's settings (docs/TV.md); CHANNEL -1: FREQ, Hz, the picture's carrier; SOURCE 1: composite video\n");
}

/* =================================================== phoenix's settings */
static const char *const SAVED[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE",
    ":CHANnel1:DISPlay", ":CHANnel2:DISPlay",
    ":CHANnel1:COUPling", ":CHANnel2:COUPling", ":CHANnel1:BWLimit", ":CHANnel2:BWLimit",
    ":CHANnel1:SCALe", ":CHANnel2:SCALe", ":CHANnel1:OFFSet", ":CHANnel2:OFFSet",
    ":TIMebase:MODE", ":TIMebase:SCALe", ":TIMebase:POSition", ":TRIGger:MODE", ":TRIGger:SWEep", ":RUNning",
};
#define NSAVED ((int)(sizeof SAVED / sizeof *SAVED))
static char g_saved[NSAVED][40];
static uint8_t g_touched[NSAVED];
static int g_probe[2] = { 1, 1 };
static int g_vd = -1, g_chan = -1, g_roll;

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    for (int i = 0; i < NSAVED; i++) {
        size_t k = strlen(SAVED[i]);
        if (!strncmp(cmd, SAVED[i], k) && cmd[k] == ' ') g_touched[i] = 1;
    }
    char *a = NULL;
    size_t len = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 2500);
    free(a);
    DBG("%s%s\n", cmd, rc ? " FAILED" : "");
    if (g_shm) g_shm->alive_us = now_us();
    g_dead = rc ? g_dead + 1 : 0;
    return rc;
}

static int saved_read(void)              /* left behind by a job that died */
{
    char l[96];
    int n = 0;
    FILE *f = fopen(TV_SAVED, "r");
    if (!f) return 0;
    while (n < NSAVED && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        size_t k = strlen(SAVED[n]);
        if (strncmp(l, SAVED[n], k) || l[k] != ' ') break;
        snprintf(g_saved[n++], sizeof g_saved[0], "%s", l + k + 1);
    }
    fclose(f);
    return n == NSAVED;
}

static int settings_save(void)
{
    if (saved_read()) memset(g_touched, 1, sizeof g_touched);
    else {
        for (int i = 0; i < NSAVED; i++) {
            char q[48];
            snprintf(q, sizeof q, "%s?", SAVED[i]);
            if (ins_ask(q, g_saved[i], sizeof g_saved[i]) && ins_ask(q, g_saved[i], sizeof g_saved[i])) return -1;
            g_shm->alive_us = now_us();
        }
        FILE *f = fopen(TV_SAVED ".new", "w");
        if (!f) return -1;
        for (int i = 0; i < NSAVED; i++) fprintf(f, "%s %s\n", SAVED[i], g_saved[i]);
        if (fclose(f) || rename(TV_SAVED ".new", TV_SAVED)) return -1;
    }
    settings_lent(1);
    for (int c = 0; c < 2; c++) {
        double p = ins_probe(c + 1);
        if (p < 1 && (p = ins_probe(c + 1)) < 1) return -1;
        g_probe[c] = (int)(p + 0.5);
    }
    return 0;
}

static void settings_back(int all)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0] && (all || g_touched[i])) setf("%s %s", SAVED[i], g_saved[i]);
    unlink(TV_SAVED);
    settings_lent(0);
}

static void vdiv_to(int k)
{
    if (k == g_vd) return;
    g_vd = k;
    g_cv.tip = -1;                              /* (its levels are other ones now) */
    setf(":CHANnel%d:SCALe %g", S.input + 1, MC_VD[k] * g_probe[S.input]);
}

static int *range_set(void) { return S.src ? &S.vrange : &S.vdiv; }

static void input_to(void)
{
    if (g_chan != S.input) {
        setf(":CHANnel%d:DISPlay ON", S.input + 1);
        setf(":CHANnel%d:DISPlay OFF", 2 - S.input);
        setf(":CHANnel%d:COUPling AC", S.input + 1);
        setf(":CHANnel%d:BWLimit %s", S.input + 1, S.src ? "ON" : "OFF");      /* (20 MHz: video has 6 at most, and the noise above it would fold onto it) */
        setf(":CHANnel%d:OFFSet 0", S.input + 1);
        g_chan = S.input; g_vd = -1;
    }
    int r = *range_set();
    if (r) vdiv_to(r - 1); else if (g_vd < 0) vdiv_to(S.src ? 6 : 3);          /* (video is 1 V high: 200 mV/div) */
}

static void roll_to(int on)
{
    if (g_roll == on) return;
    g_roll = on;
    setf(":TIMebase:MODE %s", on ? "ROLL" : "MAIN");
    /* phoenix sets a time base of its own for roll mode (100 ms/div and more): the one before comes back at the end too */
    for (int i = 0; i < NSAVED; i++) if (!strncmp(SAVED[i], ":TIMebase:", 10)) g_touched[i] = 1;
}

/* ============================================================ the stream */
static struct {
    uint32_t seq;                               /* the request */
    int div, on, gap;                           /* gap: Gapless */
    int fit;                                    /* the colour fits at this rate (tv_fits()) */
    double fs, bw;                              /* bw: Gapless, the picture's width above its carrier */
    uint32_t run;                               /* the next run to take */
    uint32_t pos, over, cut;                    /* Gapless: the next byte to take; gaps seen; where the last one is, if ahead */
    int has_cut;
    uint64_t abs;                               /* Gapless: pos as a sample of the stream */
    uint64_t f0;                                /* video: how far the stream was when the field being decoded was begun; 0: none is */
    double fdur;                                /* samples that come while one is decoded */
    uint32_t next;                              /* the place from which on the reader was told to fetch again */
    int wait;                                   /* 1: nothing is decoded until that place is there */
    int rnew;                                   /* 1: a recording was opened */
    uint32_t end;                               /* the place where the picture being decoded is over */
    int64_t start_us, last_us;
    uint32_t last_n;
    /* the last two seconds (docs/TV.md, "Measured") */
    int64_t t0, cpu0;
    uint32_t runs0, taken0, skipped, over0, lines0, drawn0, pos0, lost;
    double share, runs_s, lines_s, cpu, smp_s;
    uint64_t pic0, pic, snd0, snd;              /* samples decoded: picture, sound */
    uint64_t taken;                             /* a recording played: its samples used */
    double pic_s, snd_s;
    double fields_s;                            /* video: fields drawn a second */
} G;
static uint8_t g_tmp[CHUNK];

/* a recording (tv.h, "recordings") played instead of the stream: dsomod tv play FILE. For a screen without an antenna
 * and for the emulator, which has no DMA and so no fast stream */
static struct {
    char path[200];
    FILE *f;
    int flags;                                  /* the recording's: 1 without gaps, 2 colour, 4 composite video */
    double fs, fv;
    long data;                                  /* where the first record is */
    int64_t t0;                                 /* when it began (us) */
    uint64_t a0, base, end;                     /* the first record's sample; added after each round; where the last one ended */
    uint32_t n, loops;                          /* n: a record read, not yet used */
    uint64_t a;
} P;
static uint8_t g_pbuf[2 * TV_ENV_MAX];
static int video(void) { return P.path[0] ? (P.flags & 4) != 0 : S.src; }

/* what the stream brings, into a recording: dsomod tv set record FILE (up to REC_MAX bytes, then it stops by itself) */
#define REC_MAX (8u << 20)
static FILE *g_rf;
static char g_rpath[24];
static uint32_t g_rbytes;

/* -------------------------------------------------------------- sound
 * The web page plays it: pieces of half a second, WAV files, the last eight
 * kept (TV_WAV, /api/tv/audio). Only while the page asks (TV_WEB), else the
 * processor does the picture alone. */
static tv_snd_t g_snd;
static int g_live;                              /* the web page asked lately */
static int16_t g_pcm[24000], g_out[2048];
static int64_t g_p0;                            /* the sound sample g_pcm[0] is, counted from the stream's start */
static int g_pl;                                /* a piece's length */
static uint32_t g_piece;                        /* pieces written */
static int64_t g_made;                          /* Gapless: sound samples made */

static void snd_flush(void)
{
    uint32_t h[11], bytes = (uint32_t)g_pl * 2, rate = (uint32_t)lrint(g_snd.rate);
    h[0] = 0x46464952; h[1] = 36 + bytes; h[2] = 0x45564157; h[3] = 0x20746d66; h[4] = 16; h[5] = 1 | 1 << 16;
    h[6] = rate; h[7] = rate * 2; h[8] = 2 | 16 << 16; h[9] = 0x61746164; h[10] = bytes;
    char name[48];
    snprintf(name, sizeof name, TV_WAV, (g_piece + 1) % 8);
    FILE *w = fopen(TV_JSON ".wav", "w");
    if (w) {
        int ok = fwrite(h, 44, 1, w) == 1 && fwrite(g_pcm, 2, (size_t)g_pl, w) == (size_t)g_pl;
        if (fclose(w) || !ok || rename(TV_JSON ".wav", name)) unlink(TV_JSON ".wav"); else g_piece++;
    }
    memset(g_pcm, 0, sizeof g_pcm);
    g_p0 += g_pl;
}

/* n sound samples, the first being sample `at` of the stream's sound: into the pieces, a piece out when it is full */
static void snd_put(int64_t at, const int16_t *v, int n)
{
    for (int i = 0; i < n; i++) {
        int64_t k = at + i - g_p0;
        if (k < 0) continue;
        if (k >= 4 * g_pl) { g_p0 = at + i - (at + i) % g_pl; k = at + i - g_p0; memset(g_pcm, 0, sizeof g_pcm); }    /* (long quiet: no empty pieces) */
        while (k >= g_pl) { snd_flush(); k -= g_pl; }
        g_pcm[k] = v[i];
    }
}

static int snd_on(void) { return S.sound && g_live && !video(); }

/* --------------------------------------------------------------- the picture for the web page */
static void bmp_write(void)
{
    static int64_t at;
    int64_t t = now_us();
    if (!g_live || t - at < 1000000) return;       /* (690 KB: once a second is what WiFi carries besides the sound) */
    at = t;
    /* 16 bits a pixel with its masks, rows from the top (a negative height) */
    uint32_t h[17] = { 0 }, red = g_tv.swap ? 0x001f : 0xf800, blue = g_tv.swap ? 0xf800 : 0x001f;
    uint8_t *b = (uint8_t *)h;
    b[0] = 'B'; b[1] = 'M';
    int rows = video() && g_cv.rows ? g_cv.rows : TV_H;
    uint32_t data = (uint32_t)(TV_W * rows * 2), v[16] = { 66 + data, 0, 66, 40, TV_W, (uint32_t)-rows, 1 | 16 << 16, 3, data, 2835, 2835, 0, 0, red, 0x07e0, blue };
    memcpy(b + 2, v, sizeof v);
    FILE *f = fopen(TV_BMP ".new", "w");
    if (!f) return;
    int ok = fwrite(b, 66, 1, f) == 1 && fwrite(g_tv.pix, 2, (size_t)(TV_W * rows), f) == (size_t)(TV_W * rows);
    if (fclose(f) || !ok || rename(TV_BMP ".new", TV_BMP)) unlink(TV_BMP ".new");
}

static void live_check(void)
{
    static int64_t at;
    int64_t t = now_us();
    if (t - at < 1000000) return;
    at = t;
    struct stat st;
    g_live = !stat(TV_WEB, &st) && time(NULL) - st.st_mtime < 5;
}

/* ------------------------------------------------------------- recording */
static void rec_close(const char *why)
{
    if (!g_rf) return;
    int bad = fclose(g_rf) != 0;
    g_rf = NULL;
    say(8000, "%s %.1f MB to %s", bad ? "Could not write all of" : why, g_rbytes / 1048576.0, g_rpath);
    DBG("recording: %u bytes to %s%s\n", g_rbytes, g_rpath, bad ? ", not all written" : "");
}

static void rec_open(const char *path)
{
    rec_close("Recorded");
    if (P.path[0]) { say(6000, "Not while a recording plays"); return; }
    if (!G.on) { say(6000, "No stream to record"); return; }
    snprintf(g_rpath, sizeof g_rpath, "%s", path);
    g_rf = fopen(g_rpath, "wb");
    G.rnew = 1;
    if (!g_rf) { say(6000, "Cannot write %s", g_rpath); return; }
    int32_t fl = video() ? G.gap | 4 : G.gap | g_tv.colour << 1;
    double fv = video() ? 0 : S.f;
    int ok = fwrite("TVR1", 4, 1, g_rf) == 1 && fwrite(&G.fs, sizeof G.fs, 1, g_rf) == 1 && fwrite(&fv, sizeof fv, 1, g_rf) == 1 &&
             fwrite(&fl, sizeof fl, 1, g_rf) == 1;
    g_rbytes = 24;
    if (!ok) { rec_close("Wrote only"); return; }
    say(0, "Recording to %s\xe2\x80\xa6", g_rpath);
}

static void rec_put(uint64_t a, const uint8_t *x, uint32_t n)
{
    if (!g_rf || !n) return;
    int ok = fwrite(&a, sizeof a, 1, g_rf) == 1 && fwrite(&n, sizeof n, 1, g_rf) == 1 && fwrite(x, 1, n, g_rf) == n;
    g_rbytes += 12 + n;
    if (!ok) rec_close("Could only write");
    else if (g_rbytes + 12 + 2 * TV_ENV_MAX > REC_MAX) rec_close("Recorded");
}

/* ------------------------------------------------------------- a recording played */
static int play_open(void)
{
    char mg[4];
    if (P.f) fclose(P.f);
    P.f = fopen(P.path, "rb");
    if (!P.f || fread(mg, 4, 1, P.f) != 1 || memcmp(mg, "TVR1", 4) || fread(&P.fs, sizeof P.fs, 1, P.f) != 1 || fread(&P.fv, sizeof P.fv, 1, P.f) != 1 ||
        fread(&P.flags, sizeof P.flags, 1, P.f) != 1 || !(P.fs > 1e6 && P.fs < 50e6) || (!(P.flags & 4) && !(P.fv > 1e6 && P.fv < 1e9))) {
        if (P.f) fclose(P.f);
        P.f = NULL;
        return -1;
    }
    P.data = ftell(P.f);
    P.n = 0; P.a0 = (uint64_t)-1; P.base = P.end = 0; P.loops = 0;
    P.t0 = now_us();
    return 0;
}

/* ------------------------------------------------------------- composite video */
static void video_set(void)
{
    g_cv.sys = S.sys; g_cv.swap = g_tv.swap = panel_rb_swap();
    g_cv.bright = S.bright * 2; g_cv.contrast = S.contrast * 2; g_cv.sat = S.sat * 2; g_cv.tint = S.tint * 2;
}

static void video_init(double fs)
{
    g_cv.pix = g_tv.pix; g_cv.age = g_tv.age; g_cv.dirty = g_tv.dirty;
    video_set();
    cv_init(&g_cv, fs);
    memset(g_tv.pix, 0, sizeof g_tv.pix);
    G.fields_s = 0;
}

/* n samples from sample a on, out of a recording without gaps: kept until there is a piece, as the ring keeps them */
static uint8_t g_vb[3 * CHUNK] __attribute__((aligned(8)));
static int g_vn;
static uint64_t g_va;

static void video_feed(const uint8_t *x, int n, uint64_t a)
{
    if (a != g_va + (uint64_t)g_vn) g_vn = 0;
    if (!g_vn) g_va = a;
    while (n > 0) {
        int m = (int)sizeof g_vb - g_vn, o = 0;
        if (m > n) m = n;
        memcpy(g_vb + g_vn, x, (size_t)m);
        x += m; n -= m; g_vn += m;
        while (g_vn - o >= CHUNK) { int u = cv_run(&g_cv, g_vb + o, CHUNK, g_va + (uint64_t)o); o += u; G.pic += (uint64_t)u; }
        memmove(g_vb, g_vb + o, (size_t)(g_vn - o));
        g_vn -= o; g_va += (uint64_t)o;
    }
}

static void play_tune(void)
{
    G.on = 0;
    if (play_open()) { say(0, "Cannot play %.60s", P.path); return; }
    if (video()) {
        G.fs = P.fs; G.div = (int)lrint(250e6 / P.fs); G.gap = P.flags & 1; G.bw = 0; G.fit = 1; G.on = 1;
        G.start_us = G.last_us = now_us(); G.last_n = 0;
        video_init(P.fs);
        g_vn = 0;
        DBG("playing %s: %.3f MSa/s, composite video%s\n", P.path, P.fs / 1e6, G.gap ? ", without gaps" : ", runs");
        return;
    }
    G.fs = P.fs; G.div = (int)lrint(250e6 / P.fs); G.gap = P.flags & 1; G.bw = G.gap ? tv_gap_width(P.fs, P.fv, NULL) : 0; G.on = 1;
    G.fit = !G.gap && tv_fits(P.fs, P.fv);
    G.start_us = G.last_us = now_us(); G.last_n = 0;
    g_tv.colour = S.colour && G.fit;
    g_tv.swap = panel_rb_swap();
    g_tv.bright = S.bright * 2; g_tv.contrast = S.contrast * 2; g_tv.sat = S.sat * 2;
    tv_init(&g_tv, P.fs, P.fv);
    if (tv_snd_init(&g_snd, P.fs, P.fv)) say(6000, "The sound folds onto itself at this rate");
    g_pl = (int)(g_snd.rate * 0.5);
    if (g_pl > (int)(sizeof g_pcm / sizeof *g_pcm)) g_pl = (int)(sizeof g_pcm / sizeof *g_pcm);
    g_p0 = 0; g_made = 0;
    memset(g_pcm, 0, sizeof g_pcm);
    DBG("playing %s: %.3f MSa/s, the carrier at %.2f MHz%s\n", P.path, P.fs / 1e6, P.fv / 1e6, G.gap ? ", without gaps" : ", runs");
}

/* the records whose time has come (the first one at the start), each as the stream's would be; what is late by more
 * than 0.3 s is left out (the emulator is slower than a scope; not with video). At the end: again from the start */
static void take_play(int ms)
{
    int64_t end = now_us() + ms * 1000LL;
    double D = video() ? 1 : G.fs / g_snd.rate;
    if (video() && g_freeze) return;             /* (it waits where it is) */
    while (P.f && now_us() < end) {
        if (!P.n) {
            uint64_t a;
            uint32_t n;
            if (fread(&a, sizeof a, 1, P.f) != 1 || fread(&n, sizeof n, 1, P.f) != 1 || n < 64 || n > sizeof g_pbuf || fread(g_pbuf, 1, n, P.f) != n) {
                if (P.a0 == (uint64_t)-1 || fseek(P.f, P.data, SEEK_SET)) { say(0, "Nothing to play in %.60s", P.path); G.on = 0; return; }
                if (video()) { P.base = P.end; cv_break(&g_cv); g_vn = 0; }      /* (nothing of the old round: its last vertical sync would place the new one's first field) */
                else P.base = P.end + (uint64_t)(G.fs * 0.1);      /* (a tenth of a second between two rounds) */
                P.loops++;
                continue;
            }
            if (P.a0 == (uint64_t)-1) P.a0 = a;
            P.a = a - P.a0 + P.base; P.n = n & ~7u;
        }
        double late = (now_us() - P.t0) * 1e-6 - P.a / G.fs;
        if (late < 0) return;                                       /* (its time has not come) */
        if (video() && late > 0.05) { P.t0 += (int64_t)(late * 1e6); late = 0; }      /* (video: every field, slower than it was, instead of some of them) */
        int cont = P.a == P.end;
        if (late > 0.3) { G.skipped++; tv_snd_reset(&g_snd); }
        else if (video()) {
            if (G.gap) video_feed(g_pbuf, (int)P.n, P.a);
            else { cv_run(&g_cv, g_pbuf, (int)P.n, P.a); G.pic += P.n; }
        }
        else if (G.gap) {
            if (!cont) tv_snd_reset(&g_snd);
            if (snd_on()) {
                tv_snd_dc(&g_snd, g_tv.dc16);
                int o = tv_snd_run(&g_snd, g_pbuf, (int)P.n, g_out, (int)(sizeof g_out / sizeof *g_out));
                snd_put(g_made, g_out, o);
                g_made += o;
                G.snd += P.n;
            }
            if (!g_freeze) { tv_run(&g_tv, g_pbuf, (int)P.n, P.a); G.pic += P.n; }
        } else {
            if (!g_freeze) { tv_run(&g_tv, g_pbuf, (int)P.n, P.a); G.pic += P.n; }
            if (snd_on()) {
                tv_snd_reset(&g_snd);
                tv_snd_dc(&g_snd, g_tv.dc16);
                int o = tv_snd_run(&g_snd, g_pbuf, (int)P.n, g_out, (int)(sizeof g_out / sizeof *g_out));
                if (o > 6) snd_put((int64_t)(P.a / D) + 6, g_out + 6, o - 6);
                G.snd += P.n;
            }
        }
        G.taken += P.n;
        P.end = P.a + P.n;
        P.n = 0;
    }
}

static void post(void)
{
    spec_dreq_t *q = &g_shm->dreq;
    rec_close("Recorded");
    double off = 0, bw = 0;
    int gap = S.src ? !S.vmode : S.mode == 1, div = S.src ? (gap ? 24 : 12) : S.rate;
    if (S.src) {}
    else if (gap) { if (!div) tv_pick_gapless(S.f, &div, &off, &bw); }
    else if (!div) tv_pick(S.f, &div, &off);
    double fs = 250e6 / div;
    uint32_t id = q->seq | 1;
    q->seq = id;
    __sync_synchronize();
    q->chans = 1 << S.input;
    q->n = 0; q->m = 8; q->d2 = 2; q->step = 0; q->lng = 0; q->div = div; q->roll = 1; q->wide = 1;
    q->run = gap ? 0 : RUN; q->unit = gap ? 0 : UNIT; q->raw = 1;
    q->fs = fs;
    __sync_synchronize();
    q->seq = ++id ? id : (id = 2);
    G.seq = id; G.div = div; G.fs = fs; G.bw = bw; G.gap = gap; G.on = 1; G.run = 0;
    G.fit = !gap && tv_fits(fs, S.f);
    G.pos = 0; G.over = 0; G.has_cut = 0; G.abs = 0;
    G.start_us = G.last_us = now_us(); G.last_n = 0;
    if (S.src) {
        G.fit = 1;
        video_init(fs);
        DBG("stream: composite video, 250 / %d = %.3f MSa/s%s\n", div, fs / 1e6, gap ? ", without gaps" : ", runs");
        return;
    }
    g_tv.colour = S.colour && G.fit;
    g_tv.swap = panel_rb_swap();
    g_tv.bright = S.bright * 2; g_tv.contrast = S.contrast * 2; g_tv.sat = S.sat * 2;
    tv_init(&g_tv, fs, S.f);
    if (S.colour && !gap && !G.fit) say(8000, "Black and white: the colour does not fit at %.2f MSa/s", fs / 1e6);
    if (tv_snd_init(&g_snd, fs, S.f)) say(6000, "The sound folds onto itself at this rate");
    g_pl = (int)(g_snd.rate * 0.5);
    if (g_pl > (int)(sizeof g_pcm / sizeof *g_pcm)) g_pl = (int)(sizeof g_pcm / sizeof *g_pcm);
    g_p0 = 0; g_made = 0;
    memset(g_pcm, 0, sizeof g_pcm);
    DBG("stream: %.2f MHz, 250 / %d = %.3f MSa/s, the carrier %+.2f MHz from fs/4%s%s; sound %.0f samples/s\n", S.f / 1e6, div, fs / 1e6, g_tv.off / 1e6,
        g_tv.mirror ? ", folded back" : "", gap ? ", without gaps" : "", g_snd.rate);
}

static void tune(void)
{
    if (P.path[0]) play_tune();
    else { input_to(); roll_to(1); post(); }
    memset(g_tv.age, 0, sizeof g_tv.age);
    g_retune = 0;
    g_dirty = 1;
}

static const uint8_t *ring_at(uint32_t at, uint32_t n)        /* n bytes of the ring from byte at, straight (at its end: copied) */
{
    const uint8_t *ring = (const uint8_t *)(const void *)&g_shm->liq[0][0];
    at %= SPEC_RAW;
    if (at + n <= SPEC_RAW) return ring + at;
    memcpy(g_tmp, ring + at, SPEC_RAW - at);
    memcpy(g_tmp + (SPEC_RAW - at), ring, n - (SPEC_RAW - at));
    return g_tmp;
}

static int stream_ok(int64_t t)
{
    spec_shm_t *s = g_shm;
    if (s->sq_id != G.seq) {
        if (t - G.start_us > 8000000 && !g_msg[0]) say(0, "No stream: the TV needs phoenix 20250418 with dsomod's hooks");
        return 0;
    }
    if (s->sq_state < 0) { say(0, "The stream stopped: %s", s->sq_state == -2 ? "no long pieces of the FPGA's ring" : "the processor could not keep up"); G.on = 0; return 0; }
    return 1;
}

/* the runs that came: into the picture, the newest ones when it cannot keep up. ms: at most so long */
static void take_runs(int ms)
{
    spec_shm_t *s = g_shm;
    int64_t t = now_us(), end = t + ms * 1000LL;
    if (!stream_ok(t)) return;
    uint32_t nr = s->sq_nrun;
    __sync_synchronize();
    if (nr != G.last_n) { G.last_n = nr; G.last_us = t; }
    else if (t - G.last_us > 3000000) { g_roll = 0; roll_to(1); G.last_us = t; DBG("nothing for 3 s: roll mode again\n"); }
    uint32_t room = SPEC_RAW / RUN - 20;        /* runs the ring holds, less those that may be written meanwhile */
    if (nr - G.run > room) { G.skipped += nr - room - G.run; G.run = nr - room; }
    if (nr - G.run > 12) { G.skipped += nr - 12 - G.run; G.run = nr - 12; }      /* (behind: the newest) */
    double D = S.src ? 1 : G.fs / g_snd.rate;
    while (G.run != nr && now_us() < end && !g_freeze) {
        uint32_t r = G.run++;
        uint64_t abs0 = (uint64_t)s->sq_run[r % SPEC_RUNS] * UNIT;
        const uint8_t *x = ring_at((uint32_t)((uint64_t)r * RUN % SPEC_RAW), RUN);
        if (S.src) cv_run(&g_cv, x, RUN, abs0); else tv_run(&g_tv, x, RUN, abs0);
        rec_put(abs0, x, RUN);
        G.pic += RUN;
        if (snd_on()) {                          /* (a run is a piece of sound of its own: its first samples are the filters filling up) */
            tv_snd_reset(&g_snd);
            tv_snd_dc(&g_snd, g_tv.dc16);
            int o = tv_snd_run(&g_snd, x, RUN, g_out, (int)(sizeof g_out / sizeof *g_out));
            if (o > 6) snd_put((int64_t)(abs0 / D) + 6, g_out + 6, o - 6);
            G.snd += RUN;
        }
        if (s->sq_w - (uint32_t)((uint64_t)r * RUN) > SPEC_RAW - RUN) G.skipped++;     /* (written over while it was read: what it drew may be wrong) */
    }
    if (g_freeze) G.run = nr;
}

/* Gapless: a byte ring written without a break, sq_w on. Every sample goes to the sound (while it is wanted); the
 * picture takes the newest ones, as many as there is time for */
static void gap_now(void) { if (S.src) cv_break(&g_cv); else tv_snd_reset(&g_snd); }

/* is what comes next in the ring written over, or about to be, now that place w is reached? What the reader left out after
 * this field (spec_shm.h, sq_ha) was not written: the field stays there for longer than the ring takes to go round */
static int written_over(uint32_t w)
{
    uint32_t left = G.end - G.pos;
    if (w - G.pos <= SPEC_RAW - (S.src ? 6 : 4) * CHUNK) return 0;
    if (!S.src || !G.f0 || left > SPEC_RAW / 2) return 1;
    for (int i = 0; i < SPEC_HOLES; i++) {
        uint32_t a = g_shm->sq_ha[i], b = g_shm->sq_hb[i];
        if (b - a < 2 * CHUNK || b - a > 4u * SPEC_RAW || a - G.end > SPEC_RAW / 4) continue;
        if ((int32_t)(w - b) <= 0) return 0;
        uint32_t o = (b - G.pos) % SPEC_RAW;     /* the next field goes there: into what is still to be decoded, or round to it */
        return o < left || o + (w - b) > SPEC_RAW - 5 * CHUNK;
    }
    return 1;
}
/* how far the ring is written; 0: no stream */
static int gapless_look(int64_t t, uint32_t *w_)
{
    spec_shm_t *s = g_shm;
    if (!stream_ok(t)) return 0;
    uint32_t w = s->sq_w;
    __sync_synchronize();
    if (w != G.last_n) { G.last_n = w; G.last_us = t; }
    else if (t - G.last_us > 3000000) { g_roll = 0; roll_to(1); G.last_us = t; DBG("nothing for 3 s: roll mode again\n"); }
    if (s->sq_over != G.over) {                  /* a gap: what came after it does not follow on from before */
        uint32_t gp = s->sq_gap & ~7u;
        G.over = s->sq_over;
        if ((int32_t)(gp - G.pos) > 0 && w - G.pos <= SPEC_RAW) { G.cut = gp; G.has_cut = 1; }
        else gap_now();
    }
    if (written_over(w)) {
        uint32_t to = (w - 2 * CHUNK) & ~7u;
        if (S.src) {                             /* (video: on with the start of a field) */
            uint64_t e = cv_end(&g_cv, G.abs), q = e ? cv_next(&g_cv, e, G.abs + (w - G.pos)) : 0;
            if (q > G.abs && q - G.abs <= w - G.pos) to = G.pos + (uint32_t)(q - G.abs);
            if (G.f0 && G.next - G.pos <= w - G.pos) to = G.next;
            G.f0 = 0;
        }
        G.lost += to - G.pos;
        G.abs += to - G.pos;
        G.pos = to;
        if (!S.src || G.has_cut) gap_now();     /* (video: how much was left out is known, and with it where the fields are) */
        G.has_cut = 0;
    }
    *w_ = w;
    return 1;
}

/* video, fast: a field from its start to its end, then the newest one there is (cv_next()): what comes meanwhile is left
 * out. While it is recorded nothing is left out, and nothing drawn */
/* what the reader need not fetch: from place a up to b; the same: all is wanted (spec_shm.h, sq_sa) */
static void leave_out(uint32_t a, uint32_t b)
{
    spec_shm_t *s = g_shm;
    if (a == b && s->sq_sa == s->sq_sb) return;
    s->sq_sb = s->sq_sa;
    __sync_synchronize();
    s->sq_sa = a;
    __sync_synchronize();
    s->sq_sb = b;
}
/* a field is about to be decoded, and more of them go by than one before that is done: only the one that will come at
 * about that time is wanted (rather one too early: the decoder would stand still otherwise) */
static void field_begins(uint64_t now)
{
    uint64_t e = cv_end(&g_cv, G.abs);
    double Tf = g_cv.P * g_cv.lh / 2, dur = G.fdur > 0 ? G.fdur : 6 * Tf;
    if (!e) { leave_out(0, 0); G.f0 = 0; return; }
    uint64_t a = e + 1024, b = cv_next(&g_cv, e, now + (uint64_t)fmax(dur - Tf / 4, 0));
    G.f0 = now;
    G.end = G.pos + (uint32_t)(e - G.abs);
    G.next = (G.pos + (uint32_t)(b - G.abs)) & ~31u;
    if (b <= a + CHUNK) leave_out(0, 0);
    else leave_out((G.pos + (uint32_t)(a - G.abs) + 31) & ~31u, G.next);
}
/* is place p in a hole? *n: samples from p on that are there; *b: where the hole ends */
static int left_out(uint32_t p, uint32_t *n, uint32_t *b)
{
    for (int i = 0; i < SPEC_HOLES; i++) {
        uint32_t a = g_shm->sq_ha[i], e = g_shm->sq_hb[i];
        if (a == e || e - a > 4u * SPEC_RAW) continue;
        if (p - a < e - a) { *b = e; return 1; }
        if (a - p < *n) *n = (a - p) & ~7u;
    }
    return 0;
}

/* on to place to, which is further on */
static void go_to(uint32_t to)
{
    if ((int32_t)(to - G.pos) <= 0) return;
    if (G.has_cut && (int32_t)(G.cut - to) <= 0) { G.has_cut = 0; gap_now(); }
    G.abs += to - G.pos;
    G.pos = to;
}

static void take_video(int ms)
{
    int64_t t = now_us(), end = t + ms * 1000LL;
    uint32_t w;
    if (!gapless_look(t, &w)) return;
    if (g_rf || g_freeze || g_cv.vlock != 1) {
        leave_out(0, 0);
        G.f0 = 0; G.wait = 0;
        if (g_rf && G.rnew) go_to(g_shm->sq_hb[g_shm->sq_hn % SPEC_HOLES] & ~7u);      /* (a recording begins after what was left out before it) */
        G.rnew = 0;
    }
    while (now_us() < end) {
        if (!gapless_look(now_us(), &w)) return;
        const int whole = !g_rf && !g_freeze && g_cv.vlock == 1;                 /* it is known where fields begin and end */
        if (G.wait) {
            int32_t d = (int32_t)(G.next - w);
            go_to(d > 0 ? w & ~7u : G.next);
            if (d > 0) return;
            G.wait = 0;
        }
        if (!g_rf) {
            uint64_t now = G.abs + (w - G.pos), to = g_freeze ? now & ~7ull : cv_next(&g_cv, G.abs, now);
            if (g_cv.vlock != 1 && w - G.pos > 4 * CHUNK) to = (now - 2 * CHUNK) & ~7ull;
            if (to > now) to = now & ~7ull;
            if (to > G.abs) go_to(G.pos + (uint32_t)(to - G.abs));
        }
        uint32_t n = CHUNK, u, m = CHUNK, hb, last = 0, cut = 0;
        if (left_out(G.pos, &m, &hb)) {                   /* done sooner than was thought: wait for the field that is fetched */
            if ((int32_t)(G.next - hb) < 0) G.next = (hb + 7) & ~7u;
            G.wait = 1;
            continue;
        }
        if (whole) {                                 /* up to the picture's end and no further; the last two pieces alike, not a big and a tiny one */
            uint64_t e = cv_end(&g_cv, G.abs), r = e ? e - G.abs : CHUNK * 2;
            if (r <= CHUNK) { n = (uint32_t)r; last = 1; }
            else if (r < CHUNK / 4 * 5) n = (uint32_t)(r / 2 + 7) & ~7u;
        }
        if (w - G.pos < n) return;
        if (m < n && !G.has_cut) {                   /* (what is there ends within the piece: not looked at; hardly ever, a field is asked for with room) */
            G.abs += m + 8; G.pos += m + 8;
            continue;
        }
        if (whole && !G.f0) field_begins(G.abs + (w - G.pos));
        if (G.has_cut && G.cut - G.pos < n) { n = (G.cut - G.pos) & ~7u; last = 0; cut = 1; }
        const uint8_t *x = ring_at(G.pos, n);
        if (g_rf) { rec_put(G.abs, x, n); u = n; }
        else { u = n ? (uint32_t)cv_run(&g_cv, x, (int)n, G.abs) : 0; if (last || cut) u = n; G.pic += u; }
        G.pos += u; G.abs += u;
        if (last && G.f0) {                          /* how long a field takes, in samples that came meanwhile */
            double q = (double)(G.abs + (g_shm->sq_w - G.pos) - G.f0);
            if (q > 0 && q < 100.0 * SPEC_RAW) G.fdur = G.fdur > 0 ? G.fdur + (q - G.fdur) / 4 : q;
            G.f0 = 0;
        }
        if (G.has_cut && G.pos == G.cut) { G.has_cut = 0; gap_now(); }
    }
}

static void take_gapless(int ms)
{
    int64_t t = now_us(), end = t + ms * 1000LL;
    uint32_t w;
    if (!gapless_look(t, &w)) return;
    while (w - G.pos >= CHUNK && now_us() < end) {
        uint32_t n = CHUNK;
        if (G.has_cut && G.cut - G.pos < n) n = (G.cut - G.pos) & ~7u;
        const uint8_t *x = ring_at(G.pos, n);
        rec_put(G.abs, x, n);
        if (snd_on() && n) {
            tv_snd_dc(&g_snd, g_tv.dc16);
            int o = tv_snd_run(&g_snd, x, (int)n, g_out, (int)(sizeof g_out / sizeof *g_out));
            snd_put(g_made, g_out, o);
            g_made += o;
            G.snd += n;
        }
        if (w - (G.pos + n) < 2 * CHUNK && !g_freeze && n >= 8192) { tv_run(&g_tv, x, (int)n, G.abs); G.pic += n; }
        else if (n) tv_dc(&g_tv, x, (int)n);
        G.pos += n; G.abs += n;
        if (G.has_cut && G.pos == G.cut) { G.has_cut = 0; gap_now(); }
    }
}

static void take(int ms) { if (P.path[0]) take_play(ms); else if (G.gap && S.src) take_video(ms); else if (G.gap) take_gapless(ms); else take_runs(ms); }

/* ============================================================ the screen */
static uint8_t g_rows[PH * PW * 4];             /* the picture in the LCD's format */

static int g_hole0, g_hole1, g_hole_w = PW;      /* rows of the picture an open list covers from its left edge on (cam_ui.c's way) */

/* picture rows y0 .. y1 - 1 to the LCD, all that the list does not cover */
static void put_rows(int y0, int y1, int b)
{
    fb_t *f = mui_fb();
    int a = g_hole0 > y0 ? g_hole0 : y0, c = g_hole1 < y1 ? g_hole1 : y1;
    if (c <= a) { fb_put(f, PX, PY + y0, PW, y1 - y0, g_rows + (size_t)y0 * PW * b, PW * b); return; }
    if (a > y0) fb_put(f, PX, PY + y0, PW, a - y0, g_rows + (size_t)y0 * PW * b, PW * b);
    if (g_hole_w > 0) fb_put(f, PX, PY + a, g_hole_w, c - a, g_rows + (size_t)a * PW * b, PW * b);
    if (y1 > c) fb_put(f, PX, PY + c, PW, y1 - c, g_rows + (size_t)c * PW * b, PW * b);
}

static void put_picture(int all)
{
    fb_t *f = mui_fb();
    int b = f->bpp == 16 ? 2 : 4, y0 = -1, rows = video() && g_cv.rows ? g_cv.rows : TV_H;
    for (int y = 0; y <= PH; y++) {
        int r = y < PH ? y * rows / PH : 0, d = y < PH && (all || g_tv.dirty[r]);
        if (d) {
            uint8_t *o = g_rows + (size_t)y * PW * b;
            const uint16_t *p = g_tv.pix[r];
            if (b == 2) memcpy(o, p, PW * 2);
            else for (int x = 0; x < PW; x++) {
                uint32_t v = p[x], rr = (v >> 11) << 3, gg = (v >> 5 & 63) << 2, bb = (v & 31) << 3;
                ((uint32_t *)(void *)o)[x] = rr << 16 | gg << 8 | bb;     /* (the swap is in the pixels already) */
            }
            if (y0 < 0) y0 = y;
        }
        if (!d && y0 >= 0) { put_rows(y0, y, b); y0 = -1; }
    }
    memset(g_tv.dirty, 0, sizeof g_tv.dirty);
}

/* the soft keys */
enum { A_NONE, A_CH, A_MODE, A_COLOUR, A_SOUND, A_INPUT, A_RANGE, A_RATE, A_BRIGHT, A_CONTRAST, A_SAT, A_FREEZE, A_CLOSE, A_SRC, A_SYS, A_TINT };
static const struct { const char *label; int lists; } ITEM[] = {
    [A_NONE] = { "", 0 }, [A_CH] = { "Channel", 1 }, [A_MODE] = { "Mode", 1 }, [A_COLOUR] = { "Colour", 1 }, [A_SOUND] = { "Sound", 1 },
    [A_INPUT] = { "Input", 1 }, [A_RANGE] = { "Range", 1 }, [A_RATE] = { "Rate", 1 }, [A_BRIGHT] = { "Brightness", 1 }, [A_CONTRAST] = { "Contrast", 1 },
    [A_SAT] = { "Saturation", 1 }, [A_FREEZE] = { "Hold", 1 }, [A_CLOSE] = { "Close", 0 },
    [A_SRC] = { "Source", 1 }, [A_SYS] = { "System", 1 }, [A_TINT] = { "Tint", 1 },
};
#define PAGES 3
static const uint8_t MENU[2][PAGES][MENU_ITEMS] = { {        /* the antenna's */
    { A_SRC, A_CH, A_MODE, A_INPUT, A_SOUND },
    { A_COLOUR, A_BRIGHT, A_CONTRAST, A_SAT, A_RANGE },
    { A_RATE, A_FREEZE, A_CLOSE, A_NONE, A_NONE },
}, {                                            /* video's */
    { A_SRC, A_SYS, A_MODE, A_INPUT, A_RANGE },
    { A_TINT, A_BRIGHT, A_CONTRAST, A_SAT, A_NONE },
    { A_FREEZE, A_CLOSE, A_NONE, A_NONE, A_NONE },
} };
static int g_page;
static int item(int i) { return MENU[video()][g_page][i]; }
static menu_t g_menu = { .sel = -1 };

static void hole_find(void)
{
    int x, y, lw, lh;
    g_hole0 = g_hole1 = 0; g_hole_w = PW;
    if (g_menu.sel < 0 || !mui_list_box(&g_menu, &x, &y, &lw, &lh)) return;
    g_hole0 = y - 1 - PY; g_hole1 = y + lh + 6 - PY; g_hole_w = x - 1 - PX;
    if (g_hole_w > PW) g_hole_w = PW;
    if (g_hole_w < 0) g_hole_w = 0;
}
static int64_t g_list_us;
static const int LEVELS[11] = { -50, -40, -30, -20, -10, 0, 10, 20, 30, 40, 50 };

static int made(int a) { return a == A_CH || a == A_MODE || a == A_INPUT || a == A_RANGE || a == A_RATE || a == A_SRC; }

static int choices(int a, int *cur, char t[MENU_LIST][20])
{
    int n = 0;
    *cur = -1;
    if (P.path[0] && made(a)) {                 /* (a recording: as it was made) */
        if (a == A_CH || a == A_SRC) { snprintf(t[0], 20, "File"); *cur = 0; }
        else if (a == A_MODE) { snprintf(t[0], 20, "%s", video() ? (G.gap ? "Fast" : "Sharp") : G.gap ? "Gapless" : "Colour"); *cur = 0; }
        else snprintf(t[0], 20, "\xe2\x80\x94");
        return 1;
    }
    switch (a) {
    case A_CH:
        for (int i = 0; i < NCH && n < MENU_LIST - 1; i++) { snprintf(t[n], 20, "%s %.2f", CH[i].name, CH[i].f / 1e6); if (S.ch == i) *cur = n; n++; }
        if (S.ch < 0) { snprintf(t[n], 20, "%.2f MHz", S.f / 1e6); *cur = n; n++; }
        return n;
    case A_SRC: snprintf(t[0], 20, "Antenna"); snprintf(t[1], 20, "Video in"); *cur = S.src; return 2;
    case A_SYS: for (int i = CV_AUTO; i <= CV_MONO; i++) snprintf(t[i], 20, "%s", cv_sys_name(i)); *cur = S.sys; return CV_MONO + 1;
    case A_MODE:
        snprintf(t[0], 20, S.src ? "Fast" : "Colour"); snprintf(t[1], 20, S.src ? "Sharp" : "Gapless");
        *cur = S.src ? S.vmode : S.mode;
        return 2;
    case A_COLOUR: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); *cur = G.fit ? S.colour : -1; return 2;      /* (Gapless, or a rate where it does not fit: none) */
    case A_SOUND: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "Web page"); *cur = S.sound; return 2;
    case A_INPUT: snprintf(t[0], 20, "CH1"); snprintf(t[1], 20, "CH2"); *cur = S.input; return 2;
    case A_RANGE:
        snprintf(t[n++], 20, "Auto");
        for (int i = 0; i < MC_NS && n < MENU_LIST; i++) {
            double v = MC_VD[i];
            if (v < 1) snprintf(t[n], 20, "%g mV", v * 1e3); else snprintf(t[n], 20, "%g V", v);
            n++;
        }
        *cur = *range_set() < n ? *range_set() : 0;
        return n;
    case A_RATE: {
        int d0 = S.mode ? 24 : 8, d1 = S.mode ? 31 : 14;
        snprintf(t[n++], 20, "Auto");
        for (int d = d0; d <= d1; d++) { snprintf(t[n], 20, "%.2f MSa/s", 250.0 / d); if (S.rate == d) *cur = n; n++; }
        if (!S.rate) *cur = 0;
        return n; }
    case A_BRIGHT: case A_CONTRAST: case A_SAT: case A_TINT: {
        int v = a == A_BRIGHT ? S.bright : a == A_CONTRAST ? S.contrast : a == A_SAT ? S.sat : S.tint;
        for (int i = 0; i < 11; i++) { snprintf(t[i], 20, "%+d", LEVELS[i]); if (LEVELS[i] == v) *cur = i; }
        return 11; }
    case A_FREEZE: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); *cur = g_freeze; return 2;
    }
    return 0;
}

static void source_to(int src)
{
    if (S.src == src) return;
    S.src = src;
    g_chan = -1;                                /* (the input is set up differently) */
    g_vd = -1;                                  /* (and the range begins where such a signal usually is) */
    g_retune = 1;
}

static void choose(int a, int k)
{
    if (P.path[0] && made(a)) return;
    switch (a) {
    case A_SRC: if (k != S.src) source_to(k); break;
    case A_SYS: S.sys = g_cv.sys = k; break;
    case A_TINT: S.tint = LEVELS[k]; g_cv.tint = S.tint * 2; break;
    case A_CH: if (k >= 0 && k < NCH) { source_to(0); S.ch = k; S.f = CH[k].f; g_retune = 1; } break;
    case A_MODE:
        if (S.src) { if (k != S.vmode) { S.vmode = k != 0; g_retune = 1; } }
        else if (k != S.mode) { S.mode = k != 0; S.rate = 0; g_retune = 1; }
        break;
    case A_COLOUR: S.colour = k != 0; g_tv.colour = S.colour && G.fit; break;
    case A_SOUND: S.sound = k != 0; break;
    case A_INPUT: if (k != S.input) { S.input = k; g_retune = 1; } break;
    case A_RANGE: *range_set() = k; g_vd = -1; g_retune = 1; break;
    case A_RATE: S.rate = k ? (S.mode ? 23 : 7) + k : 0; g_retune = 1; break;
    case A_BRIGHT: S.bright = LEVELS[k]; g_tv.bright = g_cv.bright = S.bright * 2; break;
    case A_CONTRAST: S.contrast = LEVELS[k]; g_tv.contrast = g_cv.contrast = S.contrast * 2; break;
    case A_SAT: S.sat = LEVELS[k]; g_tv.sat = g_cv.sat = S.sat * 2; break;
    case A_FREEZE: g_freeze = k != 0; break;
    }
    g_dirty = 1;
}

static void menu_fill(void)
{
    menu_t *m = &g_menu;
    static char t[MENU_LIST][20];
    snprintf(m->title, sizeof m->title, "TV");
    snprintf(m->page, sizeof m->page, "%d/%d", (g_page & 7) + 1, PAGES);
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = item(i), cur = 0;
        memset(&m->it[i], 0, sizeof m->it[i]);
        if (a == A_NONE) continue;
        m->it[i].on = 1;
        m->it[i].action = !ITEM[a].lists;
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", ITEM[a].label);
        int n = choices(a, &cur, t);
        if (n) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", cur >= 0 ? t[cur] : "\xe2\x80\x94");
        if (i == m->sel && n) { m->nlist = n; m->cur = cur; memcpy(m->list, t, sizeof m->list); }
    }
}

static void list_close(void) { if (g_menu.sel >= 0) { g_menu.sel = -1; g_dirty = 1; } }

static void step_channel(int d)
{
    if (video()) return;
    int k = S.ch < 0 ? 0 : S.ch + d;
    if (k < 0 || k >= NCH) return;
    choose(A_CH, k);
}

/* codes as in sdr_job.c: F1 .. F5 2..6, page 7, V0 45 / 46 and push 33, Level 43 / 44 */
static void key(int code, int value)
{
    int knob = code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST;
    if (knob ? value != 0 : value != 1) return;
    static char t[MENU_LIST][20];
    if (code >= 2 && code <= 6) {
        int i = code - 2, a = item(i), cur = 0;
        if (a == A_NONE) return;
        if (!ITEM[a].lists) { list_close(); if (a == A_CLOSE) g_quit = 1; return; }
        int n = choices(a, &cur, t);
        if (g_menu.sel == i && n) choose(a, (cur + 1) % n);
        g_menu.sel = i;
        g_list_us = now_us();
        g_dirty = 1;
        return;
    }
    if ((code == 45 || code == 46) && g_menu.sel >= 0) {
        int a = item(g_menu.sel), cur = 0, n = choices(a, &cur, t), k = cur + (code == 45 ? 1 : -1);
        if (k >= 0 && k < n) choose(a, k);
        g_list_us = now_us();
        return;
    }
    switch (code) {
    case 45: case 46: case 43: case 44: step_channel(code == 45 || code == 43 ? 1 : -1); break;
    case 21: choose(A_FREEZE, !g_freeze); break;            /* Run/Stop */
    case 15: case 16: choose(A_INPUT, code - 15); break;    /* CH1, CH2 */
    case 33: list_close(); break;
    case 7: g_page = (g_page + 1) % PAGES; g_menu.sel = -1; g_dirty = 1; break;
    case 1: if (g_menu.sel >= 0) list_close(); else g_quit = 1; break;
    }
}

static void clicks(void)
{
    ptr_ev_t e;
    int id, twice;
    while (mouse_read(&g_mouse, &e, &id, &twice)) {
        if (e.type == PTR_WHEEL && e.wheel) {
            int up = e.wheel > 0, n = abs(e.wheel);
            if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) { if (!ITEM[item(id - MS_KEY)].lists) continue; g_menu.sel = id - MS_KEY; }
            if (g_menu.sel < 0) { step_channel(up ? 1 : -1); continue; }
            for (; n > 0; n--) key(up ? 46 : 45, 0);
            continue;
        }
        if (e.type != PTR_DOWN) continue;
        if (e.btn == PTR_RIGHT) { key(1, 1); continue; }
        if (e.btn != PTR_LEFT) continue;
        if (id == MS_PAGE) key(7, 1);
        else if (id == MS_OUT) list_close();
        else if (id >= MS_LIST && id < MS_CARD) { choose(item(g_menu.sel), id - MS_LIST); list_close(); }
        else if (id >= MS_KEY && id < MS_PAGE) { if (g_menu.sel == id - MS_KEY) list_close(); else key(2 + id - MS_KEY, 1); }
    }
}

static const char *chan_name(char *b, size_t n)
{
    if (video()) snprintf(b, n, P.path[0] ? "Video file" : "Video  CH%d", S.input + 1);
    else if (P.path[0]) snprintf(b, n, "File  %.2f MHz", P.fv / 1e6);
    else if (S.ch >= 0) snprintf(b, n, "%s  %.2f MHz", CH[S.ch].name, S.f / 1e6);
    else snprintf(b, n, "%.2f MHz", S.f / 1e6);
    return b;
}

/* codes of the composite signal in volts; 0: not known (a recording) */
static double cv_volts(double codes) { return P.path[0] || g_vd < 0 ? 0 : codes / MC_CODES * MC_VD[g_vd] * g_probe[S.input]; }

/* what stands at the top about a composite signal */
static void video_line(char *b, size_t n)
{
    const cv_t *c = &g_cv;
    if (!P.path[0] && !g_freeze && G.lines_s < 1 && G.smp_s > 0 && g_shm->sq_hi - g_shm->sq_lo < 8) { snprintf(b, n, "No signal at CH%d", S.input + 1); return; }
    if (!(c->P > 0) || (G.lines_s < 1 && !g_freeze)) { snprintf(b, n, "%.1f MSa/s \xc2\xb7 looking for the picture's syncs", G.fs / 1e6); return; }
    if (!c->vlock) { snprintf(b, n, "%.2f kHz \xc2\xb7 looking for the vertical sync", cv_line_hz(c) / 1e3); return; }
    size_t k = (size_t)snprintf(b, n, "%s \xc2\xb7 ", c->csys == CV_AUTO ? "\xe2\x80\xa6" : cv_sys_name(c->csys));
    if (c->vlock == 2) k += (size_t)snprintf(b + k, n - k, "no vertical sync");
    else k += (size_t)snprintf(b + k, n - k, "%d lines%s \xc2\xb7 %.2f Hz", c->lh & 1 ? c->lh : c->lh / 2, c->lh & 1 ? " interlaced" : "", cv_field_hz(c));
    k += (size_t)snprintf(b + k, n - k, " \xc2\xb7 %.2f kHz", cv_line_hz(c) / 1e3);
    if (!g_freeze) k += (size_t)snprintf(b + k, n - k, " \xc2\xb7 %.0f fields/s", G.fields_s);
    double v = cv_volts(c->st.sync);
    if (v > 0.47 && v < 0.8) k += (size_t)snprintf(b + k, n - k, " \xc2\xb7 sync %.2f V: 75 \xce\xa9 missing?", v);
    else if (v > 0) k += (size_t)snprintf(b + k, n - k, " \xc2\xb7 sync %.2f V", v);
    if (g_freeze) snprintf(b + k, n - k, " \xc2\xb7 held");
}

/* the line at the top: the channel, how it is received */
static void draw_top(void)
{
    char b[160], c[40];
    background(0, PY);
    fb_fill(&g_fb, 0, PY - 1, MX, 1, K(TC_ACCENT));
    int x = text(DFACE_UI25, 12, 22, "TV", K(TC_TEXT)) + 12;
    x += text(DFACE_UI18, 12 + x, 21, chan_name(c, sizeof c), K(TC_ACCENT)) + 18;
    const tv_stats_t *st = &g_tv.st;
    if (g_msg[0]) snprintf(b, sizeof b, "%s", g_msg);
    else if (!G.on || (!P.path[0] && g_shm->sq_id != G.seq)) snprintf(b, sizeof b, "Starting the stream\xe2\x80\xa6");
    else if (video()) video_line(b, sizeof b);
    else if (!g_tv.vlock) snprintf(b, sizeof b, "%.1f MSa/s \xc2\xb7 looking for the picture's syncs", G.fs / 1e6);
    else if (G.gap) snprintf(b, sizeof b, "Gapless %.1f MSa/s \xc2\xb7 %.1f MHz wide \xc2\xb7 %.0f lines/s \xc2\xb7 %.0f dB%s%s%s", G.fs / 1e6, G.bw / 1e6, G.lines_s,
                  st->snr, g_tv.vlock == 2 ? " \xc2\xb7 no vertical sync" : "", snd_on() ? " \xc2\xb7 sound" : "", g_freeze ? " \xc2\xb7 held" : "");
    else snprintf(b, sizeof b, "%.1f MSa/s \xc2\xb7 %.0f %% \xc2\xb7 %.0f lines/s \xc2\xb7 %.0f dB%s%s%s", G.fs / 1e6, G.share * 100, G.lines_s,
                  st->snr, g_tv.vlock == 2 ? " \xc2\xb7 no vertical sync" : "", snd_on() ? " \xc2\xb7 sound in pieces" : "", g_freeze ? " \xc2\xb7 held" : "");
    text(DFACE_UI15, 12 + x, 21, b, g_msg[0] ? K(TC_STOP) : K(TC_TEXT_DIM));
    fb_flush_part(&g_fb, 0, 0, MX, PY);
}

static void draw_all(void)
{
    background(0, 480);
    fb_fill(&g_fb, PX - 1, PY, PW + 2, PH, 0);
    menu_fill();
    menu(&g_menu);
    hole_find();
    fb_flush(&g_fb);
    mouse_clear(&g_mouse);
    mui_menu_spots(&g_mouse, &g_menu);
    draw_top();
    put_picture(1);
}

/* ============================================================ status */
static void status_write(void)
{
    static int64_t at;
    int64_t t = now_us();
    if (t - at < 1000000) return;
    at = t;
    const tv_stats_t *st = &g_tv.st;
    FILE *f = fopen(TV_JSON ".new", "w");
    if (!f) return;
    fprintf(f, "{\"open\":1,\"channel\":\"%s\",\"f\":%.0f,\"mode\":\"%s\",\"input\":%d,\"colour\":%d,\"sound\":%d,\"rate\":%d,\"range\":%d,"
               "\"fs\":%.0f,\"div\":%d,\"bw\":%.0f,\"folded\":%d,\"offset\":%.0f",
            S.ch >= 0 ? CH[S.ch].name : "", S.f, S.mode ? "gapless" : "colour", S.input + 1, g_tv.colour, S.sound, S.rate, S.vdiv, G.fs, G.div, G.bw,
            g_tv.mirror, g_tv.off);
    fprintf(f, ",\"stream\":%d,\"lock\":%d,\"snr\":%.1f,\"level\":%.2f,\"share\":%.3f,\"runs_s\":%.1f,\"lines_s\":%.0f,\"samples_s\":%.0f,"
               "\"picture_s\":%.0f,\"sound_s\":%.0f,\"job_cpu\":%.1f,\"reader_cpu\":%.1f",
            G.on && (P.path[0] || g_shm->sq_id == G.seq), g_tv.vlock, st->snr, st->level, G.share, G.runs_s, G.lines_s, G.smp_s, G.pic_s, G.snd_s, G.cpu, g_shm->sq_cpu / 10.0);
    if (video()) {
        const cv_t *c = &g_cv;
        fprintf(f, ",\"vmode\":\"%s\",\"system\":\"%s\",\"found\":\"%s\",\"vlock\":%d,\"lines\":%.1f,\"interlaced\":%d,\"field_hz\":%.3f,\"line_hz\":%.1f,\"fields_s\":%.1f,"
                   "\"rows\":%d,\"subcarrier\":%.0f,\"sync_mv\":%.0f,\"white_mv\":%.0f,\"burst_mv\":%.0f,\"noise_mv\":%.1f,\"vdiv_mv\":%.0f",
                G.gap ? "fast" : "sharp", cv_sys_name(S.sys), c->csys == CV_AUTO ? "" : cv_sys_name(c->csys), c->vlock, cv_lines(c), c->vlock == 1 && (c->lh & 1), cv_field_hz(c),
                cv_line_hz(c), G.fields_s, c->rows, c->csys == CV_MONO || c->csys == CV_AUTO ? 0 : c->fsc + c->dfsc, cv_volts(c->st.sync) * 1e3, cv_volts(c->st.white) * 1e3,
                cv_volts(2 * c->st.burst) * 1e3, cv_volts(c->st.noise) * 1e3, cv_volts(MC_CODES) * 1e3);
    }
    fprintf(f, ",\"source\":\"%s\",\"tint\":%d", video() ? "video" : "antenna", S.tint);
    fprintf(f, ",\"play\":%d,\"loops\":%u,\"record\":%u", P.path[0] != 0, P.loops, g_rf ? g_rbytes : 0);
    fprintf(f, ",\"live\":%d,\"piece\":%u,\"audio_rate\":%.0f,\"sound_offset\":%.0f,\"bright\":%d,\"contrast\":%d,\"saturation\":%d",
            g_live, g_piece, g_snd.rate, tv_snd_offset(&g_snd), S.bright, S.contrast, S.sat);
    fprintf(f, ",\"runs\":%u,\"skipped\":%u,\"gaps\":%u,\"holes\":%u,\"lost\":%u,\"vsync\":%u,\"lost_runs\":%u,\"colour_lines\":%u,\"line_us\":%.6f,\"message\":\"%s\"}\n",
            video() ? g_cv.st.runs : st->runs, G.skipped, g_shm->sq_over, g_shm->sq_cut, G.lost, video() ? g_cv.st.vsync : st->vsync, video() ? g_cv.st.lost : st->lost,
            video() ? g_cv.st.colour : st->colour, video() ? (g_cv.P > 0 ? g_cv.P / g_cv.us : 0) : g_tv.fe > 0 ? g_tv.P / g_tv.fe * 1e6 : 0, g_msg);
    if (fclose(f) || rename(TV_JSON ".new", TV_JSON)) unlink(TV_JSON ".new");
}

/* video's range by itself. A sync is 0.3 of the signal's 1 V, whatever the picture shows: 20 .. 50 codes of it leave room
 * for all of it. Without syncs, the signal's height; clipped: larger, and the smaller one is not tried again for a minute */
static void video_range(void)
{
    static int least = 2;                       /* (10 mV/div: 0.1 V, video through a 10X probe, is 250 codes there) */
    static int64_t least_us;
    int k = g_vd, d = g_shm->sq_hi - g_shm->sq_lo, clip = g_shm->sq_clip > G.fs / 2000;
    int64_t t = now_us();
    if (d <= 0 || G.smp_s <= 0) return;         /* (nothing came in the last second, or not yet) */
    if (least > 2 && t - least_us > 60000000) least = 2;
    if (clip) {
        k += g_shm->sq_clip > G.fs / 10 ? 2 : 1;
        least = k; least_us = t;
    } else if (G.lines_s > 100 && g_cv.tip >= 0) {
        double s = g_cv.st.sync;
        if (s > 54) k++;
        else while (k > least && s * MC_VD[g_vd] / MC_VD[k - 1] <= 46) k--;
    } else if (d < 60) while (k > least && d * MC_VD[g_vd] / MC_VD[k - 1] <= 180) k--;
    if (k >= MC_NS) k = MC_NS - 1;
    if (k == g_vd) return;
    DBG("range %g -> %g V/div: %d codes, %d at the ends, sync %.0f\n", MC_VD[g_vd], MC_VD[k], d, (int)g_shm->sq_clip, g_cv.st.sync);
    vdiv_to(k);
}

/* every few seconds: what came, what was drawn (and into TV_LOG with /tmp/dsomod-tv.debug) */
static void measure(void)
{
    int64_t t = now_us();
    struct timespec c;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
    int64_t cpu = (int64_t)c.tv_sec * 1000000 + c.tv_nsec / 1000;
    if (!G.t0 || t - G.t0 >= 2000000) {
        double s = (t - G.t0) * 1e-6;
        uint32_t nr = g_shm->sq_nrun, w = g_shm->sq_w;
        if (G.t0) {
            G.runs_s = G.gap || P.path[0] ? 0 : (nr - G.runs0) / s;
            G.smp_s = P.path[0] ? ((uint32_t)G.taken - G.taken0) / s : G.gap ? (w - G.pos0) / s : G.runs_s * RUN;
            G.share = G.fs > 0 ? G.smp_s / G.fs : 0;
            G.lines_s = ((video() ? g_cv.st.lines : g_tv.st.lines) - G.lines0) / s;
            G.fields_s = video() && g_cv.rows ? (g_cv.st.drawn - G.drawn0) / s / (g_cv.rows > 288 ? g_cv.rows / 2 : g_cv.rows) : 0;
            G.pic_s = (double)(G.pic - G.pic0) / s;
            G.snd_s = (double)(G.snd - G.snd0) / s;
            G.cpu = (cpu - G.cpu0) / (t - (double)G.t0) * 100;
            if (video()) {
                const cv_t *c = &g_cv;
                DBG("measured: %.2f MSa/s came (%.1f %% of the time), picture from %.2f MSa/s; %.0f lines/s, %.0f drawn/s, %.1f fields/s, job %.1f %%, reader %.1f %%, "
                    "gaps %u, skipped %u, lost %u; %s, %.1f lines, %.3f Hz, %.1f Hz, lock %d, sync %.1f white %.1f burst %.1f noise %.1f codes, lost pieces %u, codes %d..%d\n",
                    G.smp_s / 1e6, G.share * 100, G.pic_s / 1e6, G.lines_s, (c->st.drawn - G.drawn0) / s, G.fields_s, G.cpu, g_shm->sq_cpu / 10.0, g_shm->sq_over - G.over0,
                    G.skipped, G.lost, cv_sys_name(c->csys), cv_lines(c), cv_field_hz(c), cv_line_hz(c), c->vlock, c->st.sync, c->st.white, c->st.burst, c->st.noise, c->st.lost,
                    (int)g_shm->sq_lo, (int)g_shm->sq_hi);
            } else
            DBG("measured: %.2f MSa/s came (%.1f %% of the time%s), picture from %.2f MSa/s, sound from %.2f; %.0f lines/s, %.0f drawn/s, job %.1f %%, "
                "reader %.1f %%, ring %d per mille full, gaps %u, skipped %u, lost %u, vsync %u, snr %.1f dB, level %.2f, sound %+.0f Hz, %.0f kHz deviation\n",
                G.smp_s / 1e6, G.share * 100, G.gap ? ", without gaps" : "", G.pic_s / 1e6, G.snd_s / 1e6, G.lines_s, (g_tv.st.drawn - G.drawn0) / s, G.cpu,
                g_shm->sq_cpu / 10.0, (int)g_shm->sq_fill, g_shm->sq_over - G.over0, G.skipped, G.lost, g_tv.st.vsync, g_tv.st.snr, g_tv.st.level,
                tv_snd_offset(&g_snd), (g_snd.hi - g_snd.lo) / 2 / 16384.0 * 50);
            g_snd.lo = g_snd.hi = 0;
            g_dirty |= 2;
        }
        G.t0 = t; G.cpu0 = cpu; G.runs0 = nr; G.pos0 = w; G.taken0 = (uint32_t)G.taken; G.lines0 = video() ? g_cv.st.lines : g_tv.st.lines; G.drawn0 = video() ? g_cv.st.drawn : g_tv.st.drawn; G.over0 = g_shm->sq_over;
        G.pic0 = G.pic; G.snd0 = G.snd;
        /* the range by itself: clipped, one larger; hardly a quarter of it used, one smaller */
        if (S.src && !S.vrange && g_vd >= 0 && G.on && s > 0 && !P.path[0]) video_range();
        else if (!S.src && !S.vdiv && g_vd >= 0 && G.on && s > 0 && !P.path[0]) {
            if (g_shm->sq_clip > G.fs / 2000 && g_vd + 1 < MC_NS) { vdiv_to(g_vd + 1); DBG("range up: clipped\n"); }
            else if (g_shm->sq_hi - g_shm->sq_lo < 60 && g_vd > 0) { vdiv_to(g_vd - 1); DBG("range down: %d codes\n", (int)(g_shm->sq_hi - g_shm->sq_lo)); }
        }
    }
}

/* ============================================================ commands */
static double freq_of(const char *s)
{
    char *e;
    double v = strtod(s, &e);
    if (e == s || !(v > 0)) return 0;
    if (*e == 'k' || *e == 'K') v *= 1e3;
    else if (*e == 'm' || *e == 'M' || (!*e && v < 1000)) v *= 1e6;
    return v;
}

static int command(const char *n, const char *v, int go)
{
    static char t[MENU_LIST][20];
    static const struct { const char *name; int a; } NAMES[] = {
        { "channel", A_CH }, { "colour", A_COLOUR }, { "color", A_COLOUR }, { "sound", A_SOUND }, { "input", A_INPUT },
        { "range", A_RANGE }, { "rate", A_RATE },
        { "bright", A_BRIGHT }, { "contrast", A_CONTRAST }, { "saturation", A_SAT }, { "hold", A_FREEZE },
        { "source", A_SRC }, { "system", A_SYS }, { "tint", A_TINT },
    };
    if (!strcasecmp(n, "record")) {                 /* a file, or off (rec_open()) */
        if (strcasecmp(v, "off") && (v[0] != '/' || strstr(v, "/..") || strlen(v) >= sizeof g_rpath)) return -1;
        if (go) { if (strcasecmp(v, "off")) rec_open(v); else rec_close("Recorded"); }
        return 0;
    }
    if (!strcasecmp(n, "freq")) {
        double f = freq_of(v);
        if (!(f >= 40e6 && f <= 245e6)) return -1;
        if (go && P.path[0]) return 0;
        if (go) { source_to(0); S.ch = -1; S.f = f; for (int i = 0; i < NCH; i++) if (fabs(CH[i].f - f) < 1e3) S.ch = i; g_retune = 1; }
        return 0;
    }
    if (!strcasecmp(n, "mode")) {                   /* (each source has its own two; the job knows which is on, the one who tells it may not) */
        static const char *const M[] = { "colour", "gapless", "fast", "sharp" };
        int k = 0;
        while (k < 4 && strncasecmp(M[k], v, strlen(v))) k++;
        if (k == 4) return -1;
        if (go && !P.path[0]) {
            if (S.src == (k >= 2)) choose(A_MODE, k & 1);
            else if (k >= 2) S.vmode = k & 1;
            else if (S.mode != k) { S.mode = k; S.rate = 0; }
        }
        return 0;
    }
    if (!strcasecmp(n, "rate") && ((atoi(v) >= 24 && atoi(v) <= 31) || (atoi(v) >= 8 && atoi(v) <= 14))) {
        if (go && (atoi(v) >= 24) == S.mode && !P.path[0]) { S.rate = atoi(v); g_retune = !S.src; }
        return 0;
    }
    if (!strcasecmp(n, "system") && (!strcasecmp(v, "mono") || !strcasecmp(v, "bw"))) v = "b/w";
    for (unsigned i = 0; i < sizeof NAMES / sizeof *NAMES; i++) {
        if (strcasecmp(n, NAMES[i].name)) continue;
        int cur, m = choices(NAMES[i].a, &cur, t), k = -1;
        if (NAMES[i].a == A_BRIGHT || NAMES[i].a == A_CONTRAST || NAMES[i].a == A_SAT || NAMES[i].a == A_TINT) {
            int x = atoi(v);
            for (int q = 0; q < 11; q++) if (LEVELS[q] == x) k = q;
        } else for (int q = 0; q < m && k < 0; q++) if (!strncasecmp(t[q], v, strlen(v))) k = q;
        if (NAMES[i].a == A_COLOUR || NAMES[i].a == A_FREEZE || NAMES[i].a == A_SOUND) k = !strcasecmp(v, "on") || !strcmp(v, "1") ? 1 : !strcasecmp(v, "off") || !strcmp(v, "0") ? 0 : -1;
        if (k < 0) return -1;
        if (go) choose(NAMES[i].a, k);
        return 0;
    }
    return -1;
}

static void cmds(void)
{
    char l[64], n[16], v[24];
    FILE *f = fopen(TV_CMD, "r+");
    if (!f) return;
    if (flock(fileno(f), LOCK_EX)) {}
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%15s %23[^\n]", n, v) == 2) command(n, v, 1);
    if (ftruncate(fileno(f), 0)) {}
    fclose(f);
}

/* ============================================================ the job */
static int phoenix_away(void)
{
    static int64_t at;
    static int away;
    int64_t t = now_us();
    if (t - at > 300000) { at = t; away = file_exists(PHOENIX_STOPPED); }
    return away;
}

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
    s->on = 0; s->keys_on = 0; s->img_ready = -1; s->full = 0;
    s->keymask[0] = s->keymask[1] = 0xffffffffu;
    s->key_r = s->key_w;
    s->deep_r = s->deep_w;
    s->size = sizeof *s;
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

static int job(void)
{
    int lk = open(TV_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "tv: it is open already\n"); return 1; }
    if (ftruncate(lk, 0)) {}
    dprintf(lk, "%d\n", (int)getpid());
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    g_debug = getenv("TV_DEBUG") != NULL;
    if (file_exists("/tmp/dsomod-tv.debug") && freopen(TV_LOG, "a", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); g_debug = 1; }
    set_load();
    if (mui_open()) { fprintf(stderr, "tv: no screen\n"); return 1; }
    mui_status("Starting\xe2\x80\xa6");
    int rc = 0;
    const char *who = NULL;
    for (int i = 0; i < 24 && (who = view_wait(VIEW_TV, 500)) && !g_term; i++) {}      /* it puts its settings back first */
    if (who) { toast_post("TV: another screen is still closing"); rc = 1; goto out; }
    if (!(g_shm = shm_make())) { toast_post("TV: not enough memory"); rc = 1; goto out; }      /* (the shared memory only after that: the other screen removes its file as the last thing it does, and phoenix would not find ours) */
    g_shm->keys_on = 1; g_shm->full = 2; g_shm->on = 1;
    if (!P.path[0]) {                           /* (a recording played: phoenix is left as it is) */
        if (settings_save()) { toast_post("TV: the scope does not answer"); rc = 1; goto out; }
        for (int i = 0; i < 40 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }
        setf(":RUNning ON");
        for (int i = 0; i < 60 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }
        if (!g_shm->deep_ok) { toast_post("TV needs phoenix 20250418 with dsomod's hooks"); rc = 1; goto back; }
        setf(":ACQuire:TYPE NORMal");
        setf(":TIMebase:POSition 0");
        setf(":TRIGger:MODE EDGE");
        setf(":TRIGger:SWEep AUTO");
    }
    setpriority(PRIO_PROCESS, 0, -8);           /* (before the other programs, as the receiver: the reader in phoenix has real-time priority anyway) */
    int64_t drawn = 0, top = 0;
    while (!g_term && !g_quit) {
        int64_t t = now_us();
        g_shm->alive_us = t;
        if (g_kick) { g_kick = 0; cmds(); }
        if (g_dead > 6) { toast_post("TV: the scope stopped answering"); rc = 1; break; }
        if (phoenix_away()) break;
        while (g_shm->key_r != g_shm->key_w) {
            spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
            g_shm->key_r++;
            key(k.code, k.value);
        }
        if (g_mouse.fd > 0) clicks();
        else { static int64_t tried; if (t - tried > 3000000) { tried = t; if (!mouse_open(&g_mouse, 0, 0, 800, 480, 0)) g_dirty = 1; } }
        if (g_menu.sel >= 0 && t - g_list_us > 4000000) list_close();
        if (g_msg_us && t > g_msg_us) { g_msg[0] = 0; g_msg_us = 0; g_dirty |= 2; }
        if (g_retune) tune();
        if (g_dirty & 1) { draw_all(); g_dirty = 0; drawn = top = now_us(); }
        live_check();
        if (G.on) take(30);
        if (video() && g_cv.geom != g_geom) { g_geom = g_cv.geom; g_dirty |= 1; }      /* (another number of rows: all of it again) */
        t = now_us();
        bmp_write();
        if (t - drawn > 40000) { put_picture(0); drawn = t; }
        measure();
        if ((g_dirty & 2) || t - top > 1000000) { draw_top(); g_dirty &= ~2; top = t; }
        status_write();
        /* (a pause for the other programs; a short one in the middle of a field: it was a sixth of the time) */
        struct timespec n = { 0, G.on && G.gap && video() && !P.path[0] && G.f0 && !G.wait ? 1500000 : 8000000 };
        nanosleep(&n, NULL);
    }
back:
    mui_status("Closing\xe2\x80\xa6");
    g_shm->dreq.seq = 0;
    rec_close("Recorded");
    if (P.f) fclose(P.f);
    if (!P.path[0] && !phoenix_away()) {
        if (g_roll) { setf(":TIMebase:MODE MAIN"); usleep(300000); }
        settings_back(0);
    }
out:
    if (g_shm) { g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0; }
    mouse_close(&g_mouse);
    mui_close();
    if (g_shm) unlink(SPEC_SHM);
    unlink(TV_JSON);
    unlink(TV_BMP);
    for (int i = 0; i < 8; i++) { char b[48]; snprintf(b, sizeof b, TV_WAV, i); unlink(b); }
    if (ftruncate(lk, 0)) {}
    close(lk);
    set_save();
    return rc;
}

/* ============================================================ control */
static int job_pid(void)
{
    char b[16] = "";
    int fd = open(TV_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    return n > 0 ? atoi(b) : 0;
}

int tv_busy(void) { return job_pid() > 1; }

/* the web page (web.c): GET /api/tv and POST /api/tv */
char *tv_json(void)
{
    static char cur[2048];
    int got = tv_busy() ? read_file(TV_JSON, cur, sizeof cur - 160) : 0;
    char *e = got > 0 ? strrchr(cur, '}') : NULL;
    char *b = malloc(sizeof cur + 64);
    if (!b) return NULL;
    if (e) *e = 0;
    /* the channels, for the page's list */
    size_t n = (size_t)snprintf(b, sizeof cur + 64, "%s,\"channels\":[", e ? cur : tv_busy() ? "{\"open\":1" : "{\"open\":0");
    for (int i = 0; i < NCH && n < sizeof cur; i++) n += (size_t)snprintf(b + n, sizeof cur + 64 - n, "%s\"%s\"", i ? "," : "", CH[i].name);
    snprintf(b + n, sizeof cur + 64 - n, "]}\n");
    return b;
}

int tv_tell(const char *name, const char *v, char *msg, size_t ml)
{
    int pid = job_pid();
    if (pid < 2) { snprintf(msg, ml, "TV: it is not open"); return 1; }
    for (const char *s = v; *s; s++) if ((unsigned char)*s < 32) { snprintf(msg, ml, "TV: not a value"); return 2; }
    set_load();                                  /* (the mode decides which rates there are) */
    if (strlen(v) > 23 || command(name, v, 0)) { snprintf(msg, ml, "TV: no %.20s %.30s", name, v); return 2; }
    FILE *f = fopen(TV_CMD, "a");
    if (!f || flock(fileno(f), LOCK_EX)) { if (f) fclose(f); snprintf(msg, ml, "TV: no room in /tmp"); return 1; }
    fprintf(f, "%s %s\n", name, v);
    if (fclose(f) || kill(pid, SIGUSR1)) { snprintf(msg, ml, "TV: it does not listen"); return 1; }
    return 0;
}
void tv_close(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }

static int guard(void)                   /* the job in a process of its own; when it dies, its settings are put back */
{
    signal(SIGHUP, SIG_IGN);
    pid_t p = fork();
    if (p < 0) return 1;
    if (!p) _exit(job());
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (WIFSIGNALED(st)) {
        unlink(SPEC_SHM);
        unlink(TV_JSON);
        if (saved_read()) settings_back(1);
        toast_post("The TV stopped with an error; the settings are back");
        return 1;
    }
    return WEXITSTATUS(st);
}

/* a recording of composite video, every sample of it, timed */
static int video_bench(void)
{
    uint64_t a, all = 0;
    uint32_t n;
    struct timespec t0, t1;
    double ns = 0;
    G.gap = P.flags & 1;
    video_init(P.fs);
    while (fread(&a, sizeof a, 1, P.f) == 1 && fread(&n, sizeof n, 1, P.f) == 1 && n <= sizeof g_pbuf && fread(g_pbuf, 1, n, P.f) == n) {
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0);
        if (G.gap) video_feed(g_pbuf, (int)n, a); else cv_run(&g_cv, g_pbuf, (int)n, a);
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
        ns += (double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec);
        all += n;
    }
    fclose(P.f);
    uint32_t sum = 2166136261u;                 /* the frame, to compare one processor's with another's */
    for (int y = 0; y < g_cv.rows; y++) for (int x = 0; x < TV_W; x++) sum = (sum ^ g_tv.pix[y][x]) * 16777619u;
    const cv_t *c = &g_cv;
    printf("{\"video\":1,\"samples\":%llu,\"fs\":%.0f,\"lock\":%d,\"found\":\"%s\",\"lines\":%.1f,\"field_hz\":%.3f,\"line_hz\":%.1f,\"rows\":%d,\"all_lines\":%u,\"drawn\":%u,"
           "\"colour_lines\":%u,\"vsync\":%u,\"lost\":%u,\"frame\":\"%08x\",\"picture_ns\":%.1f}\n", (unsigned long long)all, P.fs, c->vlock, cv_sys_name(c->csys), cv_lines(c),
           cv_field_hz(c), cv_line_hz(c), c->rows, c->st.lines, c->st.drawn, c->st.colour, c->st.vsync, c->st.lost, sum, all ? ns / (double)all : 0);
    return 0;
}

/* from the menu: on phoenix's UI thread, so it only starts the job */
int tv_start(void)
{
    if (!scpi_available()) { puts("TV: phoenix's SCPI hook is not running"); return 1; }
    if (job_pid() > 1) return 0;
    view_take(VIEW_TV);
    const char *const a[] = { "dsomod", "tv", "run", "--bg", NULL };
    if (ins_detach(a)) { puts("TV: cannot start"); return 1; }
    return 0;
}

int cmd_tv(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "on")) return tv_start();
    if (!strcmp(c, "off")) {
        tv_close();
        for (int i = 0; i < 200 && tv_busy(); i++) ins_pause(50);
        puts(tv_busy() ? "TV: did not stop" : "TV: closed");
        return tv_busy();
    }
    if (!strcmp(c, "status")) {
        char b[2048];
        int n = tv_busy() ? read_file(TV_JSON, b, sizeof b) : 0;
        if (n > 0) fputs(b, stdout); else printf("{\"open\":%d}\n", tv_busy());
        return 0;
    }
    if (!strcmp(c, "set") && argc > 3) {
        char msg[96];
        int r = tv_tell(argv[2], argv[3], msg, sizeof msg);
        if (r) puts(msg);
        return r;
    }
    if (!strcmp(c, "run")) {
        for (int i = 2; i + 1 < argc; i++) if (!strcmp(argv[i], "--play")) snprintf(P.path, sizeof P.path, "%s", argv[i + 1]);
        return guard();
    }
    if (!strcmp(c, "play") && argc > 2) {       /* a recording instead of the antenna (the emulator: it has no fast stream) */
        char path[PATH_MAX], mg[4] = "";
        FILE *f = realpath(argv[2], path) && strlen(path) < sizeof P.path ? fopen(path, "rb") : NULL;
        int ok = f && fread(mg, 4, 1, f) == 1 && !memcmp(mg, "TVR1", 4);
        if (f) fclose(f);
        if (!ok) { printf("TV: %s is not a recording of the TV\n", argv[2]); return 1; }
        if (job_pid() > 1) { puts("TV: it is open already; close it first (dsomod tv off)"); return 1; }
        if (!scpi_available()) { puts("TV: phoenix's SCPI hook is not running"); return 1; }
        view_take(VIEW_TV);
        const char *const a[] = { "dsomod", "tv", "run", "--bg", "--play", path, NULL };
        if (ins_detach(a)) { puts("TV: cannot start"); return 1; }
        return 0;
    }
    if (!strcmp(c, "bench") && argc > 2) {      /* the decoder's cost on this processor (docs/TV.md, "Measured") */
        snprintf(P.path, sizeof P.path, "%s", argv[2]);
        if (!play_open() && video()) return video_bench();
        static int16_t pcm[1 << 18];
        tv_bench_t b;
        if (tv_replay(argv[2], &g_tv, &g_snd, pcm, 1 << 18, &b)) { printf("TV: cannot read %s\n", argv[2]); return 1; }
        printf("{\"runs\":%d,\"samples\":%llu,\"fs\":%.0f,\"lock\":%d,\"lines\":%u,\"drawn\":%u,\"vsync\":%u,\"colour_lines\":%u,"
               "\"sound_samples\":%d,\"picture_ns\":%.1f,\"sound_ns\":%.1f}\n", b.runs, (unsigned long long)b.samples, g_tv.fs, g_tv.vlock,
               g_tv.st.lines, g_tv.st.drawn, g_tv.st.vsync, g_tv.st.colour, b.sound, b.ns_pic, b.ns_snd);
        return 0;
    }
    fprintf(stderr, "usage: dsomod tv on | off | status | run |\n"
                    "       set channel E3 | freq 55.25M | mode colour|gapless | colour on|off | sound on|off | input ch1|ch2 |\n"
                    "           range auto | rate auto|8..14 (gapless: 24..31) | bright -50..50 | contrast -50..50 |\n"
                    "           saturation -50..50 | hold on|off | record FILE|off (up to 8 MB of the stream)\n"
                    "       set source antenna|video; with video: system auto|pal|ntsc|secam|b/w | mode fast|sharp | tint -50..50\n"
                    "       play FILE    a recording on the screen instead of the antenna\n"
                    "       bench FILE   a recording (record, or tests/tv: tv_host dump) decoded, timed\n");
    return 2;
}
