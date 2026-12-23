/* dab.c - digital radio: a block's pairs to its stations (dab.h) */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "dab.h"
#include "dabtab.h"
#include "rds.h"
#include "sdr.h"
#include "spec_dsp.h"
#include "fir16.h"

#define PHASES  64                          /* places between two pairs that the resampler knows */
#define MAXTAPS 48
#define HOP     64                          /* the silence is looked for in steps of this */
#define GB      8                           /* and the symbols' clock in these */
#define GBINS   (DAB_L / GB)
#define CIMAX   40                          /* whole carriers that the frequency may be off */

const char DAB_NAME[DAB_BLOCKS][4] = {
    "5A", "5B", "5C", "5D", "6A", "6B", "6C", "6D", "7A", "7B", "7C", "7D", "8A", "8B", "8C", "8D", "9A", "9B", "9C", "9D",
    "10A", "10B", "10C", "10D", "11A", "11B", "11C", "11D", "12A", "12B", "12C", "12D", "13A", "13B", "13C", "13D", "13E", "13F" };

double dab_freq(int b)
{
    static const uint32_t KHZ[DAB_BLOCKS] = {
        174928, 176640, 178352, 180064, 181936, 183648, 185360, 187072, 188928, 190640, 192352, 194064, 195936, 197648, 199360, 201072,
        202928, 204640, 206352, 208064, 209936, 211648, 213360, 215072, 216928, 218640, 220352, 222064, 223936, 225648, 227360, 229072,
        230784, 232496, 234208, 235776, 237488, 239200 };
    return b >= 0 && b < DAB_BLOCKS ? KHZ[b] * 1e3 : 0;
}

/* ================================================================ the list */
void dab_clear(dab_ens_t *e) { memset(e, 0, sizeof *e); e->lto = 99; }

int dab_crc(const uint8_t *b, int n)
{
    uint32_t c = 0xffff;
    for (int i = 0; i < n; i++) {
        c ^= (uint32_t)b[i] << 8;
        for (int j = 0; j < 8; j++) c = c & 0x8000 ? c << 1 ^ 0x1021 : c << 1;
        c &= 0xffff;
    }
    return (int)(c ^ 0xffff);
}

static dab_srv_t *service(dab_ens_t *e, uint32_t sid, int data)
{
    int i = 0;
    while (i < e->nsrv && e->srv[i].sid < sid) i++;
    if (i < e->nsrv && e->srv[i].sid == sid) return &e->srv[i];
    if (e->nsrv == DAB_MAXSRV || !sid) return NULL;
    memmove(e->srv + i + 1, e->srv + i, sizeof *e->srv * (size_t)(e->nsrv - i));
    e->nsrv++;
    dab_srv_t *s = &e->srv[i];
    memset(s, 0, sizeof *s);
    s->sid = sid; s->data = (uint8_t)data; s->pty = s->lang = -1;
    e->changes++;
    return s;
}

static size_t trimmed(char *s, size_t n) { while (n && s[n - 1] == ' ') n--; s[n] = 0; return n; }

/* 16 letters and the flags of those that make the short name */
static void label(int set, const uint8_t *b, char *full, char *shrt)
{
    size_t n = 0, k = 0;
    uint32_t f = (uint32_t)b[16] << 8 | b[17];
    char l[8];
    if (set == 15) {                                    /* UTF-8 as it is */
        for (int i = 0; i < 16 && b[i]; i++) full[n++] = (char)b[i];
        trimmed(full, n);
        if (shrt) *shrt = 0;
        return;
    }
    for (int i = 0; i < 16; i++) {
        size_t w;
        if (set == 6) {                                 /* UCS-2: eight letters */
            if (i & 1) continue;
            uint32_t u = (uint32_t)b[i] << 8 | b[i + 1];
            if (u < 0x20) u = ' ';
            if (u < 0x80) { l[0] = (char)u; w = 1; }
            else if (u < 0x800) { l[0] = (char)(0xc0 | u >> 6); l[1] = (char)(0x80 | (u & 63)); w = 2; }
            else { l[0] = (char)(0xe0 | u >> 12); l[1] = (char)(0x80 | (u >> 6 & 63)); l[2] = (char)(0x80 | (u & 63)); w = 3; }
        } else w = rds_letter(l, b[i]);
        memcpy(full + n, l, w); n += w;
        if (shrt && set != 6 && (f >> (15 - i) & 1)) { memcpy(shrt + k, l, w); k += w; }
    }
    trimmed(full, n);
    if (shrt) trimmed(shrt, k);
}

/* unequal protection: size in capacity units, level, kbit/s */
static const uint16_t UEP[64][3] = {
    { 16, 5, 32 }, { 21, 4, 32 }, { 24, 3, 32 }, { 29, 2, 32 }, { 35, 1, 32 }, { 24, 5, 48 }, { 29, 4, 48 }, { 35, 3, 48 }, { 42, 2, 48 }, { 52, 1, 48 },
    { 29, 5, 56 }, { 35, 4, 56 }, { 42, 3, 56 }, { 52, 2, 56 }, { 32, 5, 64 }, { 42, 4, 64 }, { 48, 3, 64 }, { 58, 2, 64 }, { 70, 1, 64 },
    { 40, 5, 80 }, { 52, 4, 80 }, { 58, 3, 80 }, { 70, 2, 80 }, { 84, 1, 80 }, { 48, 5, 96 }, { 58, 4, 96 }, { 70, 3, 96 }, { 84, 2, 96 }, { 104, 1, 96 },
    { 58, 5, 112 }, { 70, 4, 112 }, { 84, 3, 112 }, { 104, 2, 112 }, { 64, 5, 128 }, { 84, 4, 128 }, { 96, 3, 128 }, { 116, 2, 128 }, { 140, 1, 128 },
    { 80, 5, 160 }, { 104, 4, 160 }, { 116, 3, 160 }, { 140, 2, 160 }, { 168, 1, 160 }, { 96, 5, 192 }, { 116, 4, 192 }, { 140, 3, 192 }, { 168, 2, 192 }, { 208, 1, 192 },
    { 116, 5, 224 }, { 140, 4, 224 }, { 168, 3, 224 }, { 208, 2, 224 }, { 232, 1, 224 }, { 128, 5, 256 }, { 168, 4, 256 }, { 192, 3, 256 }, { 232, 2, 256 }, { 280, 1, 256 },
    { 160, 5, 320 }, { 208, 4, 320 }, { 280, 2, 320 }, { 192, 5, 384 }, { 280, 3, 384 }, { 416, 1, 384 } };

static uint32_t be(const uint8_t *b, int n) { uint32_t v = 0; while (n--) v = v << 8 | *b++; return v; }

/* FIG type 0: the multiplex. b, n: behind the header; x: which one; pd: 32-bit service identifiers */
static void fig0(dab_ens_t *e, int x, int pd, const uint8_t *b, int n)
{
    if (x == 0 && n >= 4) {
        int eid = (int)be(b, 2);
        if (eid && eid != e->eid) {
            if (e->eid) { int g = e->fibs, w = e->bad; uint32_t c = e->changes; dab_clear(e); e->fibs = g; e->bad = w; e->changes = c; }
            e->eid = eid; e->changes++;
        }
        e->cif = (b[2] & 31) * 250 + b[3];
    } else if (x == 1) {
        while (n >= 3) {
            dab_sub_t t = { .known = 1, .start = (uint16_t)((b[0] & 3) << 8 | b[1]) };
            int id = b[0] >> 2, w = 3;
            if (!(b[2] & 0x80)) {
                const uint16_t *u = UEP[b[2] & 63];
                t.size = u[0]; t.level = (uint8_t)u[1]; t.kbps = u[2];
            } else {
                if (n < 4) return;
                static const uint8_t A[4] = { 12, 8, 6, 4 }, B[4] = { 27, 21, 18, 15 };
                int o = b[2] >> 4 & 7, l = b[2] >> 2 & 3;
                t.size = (uint16_t)((b[2] & 3) << 8 | b[3]); t.level = (uint8_t)(l + 1); w = 4;
                if (o == 0) { t.fec_b = 1; t.kbps = t.size / A[l] * 8; }
                else if (o == 1) { t.fec_b = 2; t.kbps = t.size / B[l] * 32; }
                else t.known = 0;
            }
            if (t.known && memcmp(&t, &e->sub[id], sizeof t)) { e->sub[id] = t; e->changes++; }
            b += w; n -= w;
        }
    } else if (x == 2) {
        int w = pd ? 4 : 2;
        while (n > w) {
            uint32_t sid = be(b, w);
            int nc = b[w] & 15;
            b += w + 1; n -= w + 1;
            if (n < 2 * nc) return;
            dab_srv_t *s = service(e, sid, pd);
            if (s) {
                s->nc = (uint8_t)(nc > DAB_MAXCOMP ? DAB_MAXCOMP : nc);
                for (int i = 0; i < s->nc; i++) {
                    const uint8_t *q = b + 2 * i;
                    s->c[i].tmid = q[0] >> 6; s->c[i].type = q[0] & 63; s->c[i].sub = q[1] >> 2; s->c[i].ps = q[1] >> 1 & 1;
                    s->c[i].scid = (uint16_t)((q[0] & 63) << 6 | q[1] >> 2);
                }
            }
            b += 2 * nc; n -= 2 * nc;
        }
    } else if (x == 5) {
        while (n >= 2) {
            if (b[0] & 0x80) { b += 3; n -= 3; continue; }
            if (!(b[0] & 0x40))
                for (int i = 0; i < e->nsrv; i++)
                    if (e->srv[i].nc && !e->srv[i].c[0].tmid && e->srv[i].c[0].sub == (b[0] & 63) && b[1] && b[1] < 0x40) e->srv[i].lang = (int8_t)b[1];
            b += 2; n -= 2;
        }
    } else if (x == 9 && n >= 3) {
        e->lto = b[0] & 0x20 ? -(b[0] & 31) : b[0] & 31;
        e->ecc = b[1];
    } else if (x == 10 && n >= 4) {
        uint32_t v = be(b, 4);
        int h = v >> 6 & 31, m = v & 63, s = (v >> 11 & 1) && n >= 6 ? b[4] >> 2 : 0;
        if (h < 24 && m < 60 && s < 61) { e->mjd = (int)(v >> 14 & 0x1ffff); e->utc_s = h * 3600 + m * 60 + s; }
    } else if (x == 17) {
        while (n >= 4) {
            uint32_t sid = be(b, 2);
            int f = b[2], w = 3;
            dab_srv_t *s = NULL;
            for (int i = 0; i < e->nsrv; i++) if (e->srv[i].sid == sid) s = &e->srv[i];
            if (f & 0x20) { if (s && b[w] && b[w] < 0x40) s->lang = (int8_t)b[w]; w++; }
            if (n < w + 1) return;
            if (s) s->pty = (int8_t)(b[w] & 31);
            w++;
            if (f & 0x10) w++;
            b += w; n -= w;
        }
    }
}

/* FIG type 1: the names */
static void fig1(dab_ens_t *e, const uint8_t *b, int n)
{
    int set = b[0] >> 4, x = b[0] & 7, w = x == 5 ? 4 : 2;
    if ((b[0] & 8) || n < 1 + w + 18) return;
    uint32_t id = be(b + 1, w);
    b += 1 + w;
    char t[16 * 3 + 1], k[16 * 3 + 1];
    label(set, b, t, k);
    if (x == 0) {
        if ((int)id == e->eid && strcmp(t, e->name)) { strcpy(e->name, t); e->changes++; }
    } else if (x == 1 || x == 5) {
        dab_srv_t *s = service(e, id, x == 5);
        if (!s) return;
        if (!s->named || strcmp(t, s->name)) { strcpy(s->name, t); strcpy(s->shrt, k); s->named = 1; e->changes++; }
    }
}

int dab_fib(dab_ens_t *e, const uint8_t b[32])
{
    if (dab_crc(b, 30) != (b[30] << 8 | b[31])) { e->bad++; return 0; }
    e->fibs++;
    for (int i = 0; i < 30 && b[i] != 0xff; ) {
        int t = b[i] >> 5, n = b[i] & 31;
        const uint8_t *q = b + i + 1;
        if (i + 1 + n > 30) break;
        i += 1 + n;
        if (!n) continue;
        /* (the next configuration and other ensembles are left out; before the ensemble's own number nothing is taken) */
        if (t == 0 && !(q[0] & 0xc0) && (e->eid || !(q[0] & 31))) fig0(e, q[0] & 31, q[0] >> 5 & 1, q + 1, n - 1);
        else if (t == 1 && e->eid) fig1(e, q, n);
    }
    return 1;
}

const dab_sub_t *dab_sound(const dab_ens_t *e, const dab_srv_t *s, const char **codec, char prot[8])
{
    for (int i = 0; i < s->nc; i++) {
        if (s->c[i].tmid) continue;
        const dab_sub_t *t = &e->sub[s->c[i].sub];
        if (codec) *codec = s->c[i].type == 63 ? "DAB+" : s->c[i].type == 0 ? "DAB" : "?";
        if (prot) {
            if (!t->known) *prot = 0;
            else if (t->fec_b) snprintf(prot, 8, "EEP %d%c", t->level & 7, t->fec_b == 1 ? 'A' : 'B');
            else snprintf(prot, 8, "UEP %d", t->level & 7);
        }
        return t;
    }
    return NULL;
}

int dab_named(const dab_ens_t *e, int *sounds)
{
    int n = 0, k = 0;
    for (int i = 0; i < e->nsrv; i++) {
        n += e->srv[i].named;
        k += dab_sound(e, &e->srv[i], NULL, NULL) != NULL;
    }
    if (sounds) *sounds = k;
    return n;
}

int dab_cu(const dab_ens_t *e)
{
    int n = 0;
    for (int i = 0; i < 64; i++) if (e->sub[i].known) n += e->sub[i].size;
    return n;
}

void dab_time(const dab_ens_t *e, char *b, size_t n)
{
    *b = 0;
    if (!e->mjd) return;
    int s = e->utc_s + (e->lto == 99 ? 0 : e->lto * 1800), d = e->mjd;
    if (s < 0) { s += 86400; d--; }
    if (s >= 86400) { s -= 86400; d++; }
    /* days since 1970-01-01, then the calendar */
    long z = d - 40587 + 719468, era = z / 146097, doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, m = mp < 10 ? mp + 3 : mp - 9;
    snprintf(b, n, "%04ld-%02ld-%02ld %02d:%02d%s", yoe + era * 400 + (m <= 2), m, doy - (153 * mp + 2) / 5 + 1, s / 3600, s / 60 % 60, e->lto == 99 ? " UTC" : "");
}

const char *dab_lang(int l)
{
    static const char *const N[0x2c] = { "", "Albanian", "Breton", "Catalan", "Croatian", "Welsh", "Czech", "Danish", "German", "English", "Spanish", "Esperanto",
        "Estonian", "Basque", "Faroese", "French", "Frisian", "Irish", "Gaelic", "Galician", "Icelandic", "Italian", "Sami", "Latin", "Latvian", "Luxembourgian",
        "Lithuanian", "Hungarian", "Maltese", "Dutch", "Norwegian", "Occitan", "Polish", "Portuguese", "Romanian", "Romansh", "Serbian", "Slovak", "Slovene",
        "Finnish", "Swedish", "Turkish", "Flemish", "Walloon" };
    return l > 0 && l < 0x2c ? N[l] : "";
}

/* ============================================================== the tables */
void dab_tables(int16_t car[DAB_K], uint8_t ref[DAB_T]) { dab_tab(car, ref); }

/* cos and sin of 1/1024 turns, Q15 */
static int16_t g_sin[1024 + 256];
static void sines(void)
{
    if (g_sin[256]) return;
    for (int i = 0; i < 1024 + 256; i++) g_sin[i] = (int16_t)lrint(32767 * sin(2 * M_PI * i / 1024));
}
#define SIN(ph) g_sin[(uint32_t)(ph) >> 22]
#define COS(ph) g_sin[((uint32_t)(ph) >> 22) + 256]

int dab_open(dab_t *d, int max)
{
    memset(d, 0, sizeof *d);
    sines();
    dab_tables(d->car, d->ref);
    d->max = max;
    d->z = malloc((size_t)max * 4);
    if (!d->z || sfft_init(&d->fft, DAB_T)) { dab_shut(d); return -1; }
    d->ok = 1;
    return 0;
}
void dab_shut(dab_t *d)
{
    if (d->ok) sfft_free(&d->fft);
    free(d->z);
    d->z = NULL; d->ok = 0;
}
static void tick(dab_t *d) { if (d->tick) d->tick(); }

/* ============================================================== the signal */
/* the block to DAB_RATE around 0 Hz; what is over 1.28 MHz from its middle would fold onto it, so it goes */
static int resample(dab_t *d, const int16_t *iq, int n, double fs, double off, int mirror)
{
    static int16_t h[PHASES + 1][MAXTAPS] __attribute__((aligned(4)));
    static int32_t x[1024 + 2 * MAXTAPS];
    int nt = (int)(fs / 1.5e5 + 3) & ~3;
    if (nt < 12) nt = 12;
    if (nt > MAXTAPS || fs < 1.7e6) return 0;
    for (int p = 0; p <= PHASES; p++) {
        double s = 0, c[MAXTAPS];
        for (int i = 0; i < nt; i++) {
            double t = i - (nt / 2 - 1) - (double)p / PHASES, a = 2 * 1.02e6 / fs * t, u = 2 * t / nt;
            c[i] = (fabs(a) < 1e-9 ? 1 : sin(M_PI * a) / (M_PI * a)) * (fabs(u) < 1 ? 0.54 + 0.46 * cos(M_PI * u) : 0);
            s += c[i];
        }
        for (int i = 0; i < nt; i++) h[p][i] = (int16_t)lrint(c[i] / s * 32000);
    }
    uint32_t ph = 0, dph = (uint32_t)(int64_t)llrint(-off / fs * 4294967296.0);
    uint64_t t = 0, st = (uint64_t)llrint(fs / DAB_RATE * 4294967296.0);      /* the next pair's place in x, 32.32 */
    int have = 0, k = 0, at = 0;
    while (at < n && k < d->max) {
        int m = n - at;
        if (m > 1024) m = 1024;
        for (int i = 0; i < m; i++, ph += dph) {
            int32_t a = iq[2 * (at + i)], b = iq[2 * (at + i) + 1], c = COS(ph), s = SIN(ph);
            int32_t re = (a * c - b * s) >> 15, im = (a * s + b * c) >> 15;
            if (mirror) im = -im;
            x[have + i] = (int32_t)((uint32_t)im << 16 | (uint16_t)re);
        }
        at += m; have += m;
        for (; k < d->max; k++, t += st) {
            int i = (int)(t >> 32), p = (int)((uint32_t)t >> 26);
            if (i + nt > have) break;
            int32_t si = 1 << 14, sq = 1 << 14;
            fir16_iq(x + i, h[p], nt, &si, &sq);
            d->z[2 * k] = (int16_t)(si >> 15); d->z[2 * k + 1] = (int16_t)(sq >> 15);
        }
        int drop = (int)(t >> 32);
        if (drop > have) drop = have;
        memmove(x, x + drop, (size_t)(have - drop) * 4);
        have -= drop; t -= (uint64_t)drop << 32;
        if (!(at & 8191)) tick(d);
    }
    return k;
}

/* each symbol begins with its own end: how alike pairs DAB_T apart are, over the place in a symbol. A carrier or a narrow
 * station is as alike everywhere in it, so what the rest of the symbol shows is taken off */
static void guard(const int16_t *z, int n, dab_res_t *r)
{
    static int64_t h[2][GBINS][2], p[GBINS];                /* the record's first half and its second */
    memset(h, 0, sizeof h); memset(p, 0, sizeof p);
    int b = 0, mid = (n - DAB_T) / 2;
    for (int t = 0; t + DAB_T + GB <= n; t += GB) {
        int64_t (*c)[2] = h[t >= mid];
        const int16_t *a = z + 2 * t, *e = a + 2 * DAB_T;
        int64_t i = 0, q = 0, w = 0;
        for (int j = 0; j < 2 * GB; j += 2) {
            i += (int32_t)e[j] * a[j] + (int64_t)((int32_t)e[j + 1] * a[j + 1]);
            q += (int32_t)e[j + 1] * a[j] - (int64_t)((int32_t)e[j] * a[j + 1]);
            w += (int32_t)a[j] * a[j] + (int64_t)((int32_t)a[j + 1] * a[j + 1]) + (int32_t)e[j] * e[j] + (int64_t)((int32_t)e[j + 1] * e[j + 1]);
        }
        c[b][0] += i; c[b][1] += q; p[b] += w;
        if (++b == GBINS) b = 0;
    }
    int64_t i[2] = { 0, 0 }, q[2] = { 0, 0 }, w = 0, ai[2] = { 0, 0 }, aq[2] = { 0, 0 }, aw = 0;
    double best = 0, both = 0;
    for (int k = 0; k < GBINS; k++) { for (int s = 0; s < 2; s++) { ai[s] += h[s][k][0]; aq[s] += h[s][k][1]; } aw += p[k]; }
    for (int k = 0; k < DAB_G / GB; k++) { for (int s = 0; s < 2; s++) { i[s] += h[s][k][0]; q[s] += h[s][k][1]; } w += p[k]; }
    for (int k = 0; k < GBINS; k++) {
        /* a transmitter's symbols are alike at the same place, with the same turn, from the record's start to its end; the harmonic of
         * an FM station is alike here and there for a millisecond or two: what both halves have in common tells them apart. (In a short
         * record a frame's silence may fill one half, so a strong signal is not judged by that) */
        double o = aw > w ? (double)w / (double)(aw - w) : 0, d[2][2];
        for (int s = 0; s < 2; s++) { d[s][0] = (double)i[s] - o * (double)(ai[s] - i[s]); d[s][1] = (double)q[s] - o * (double)(aq[s] - q[s]); }
        double m = d[0][0] * d[1][0] + d[0][1] * d[1][1], u = w > 0 && m > 0 ? 4 * sqrt(m) / (double)w : 0;
        double v = w > 0 ? 2 * hypot(d[0][0] + d[1][0], d[0][1] + d[1][1]) / (double)w : 0;
        if (v > best) best = v;
        if (u > both) both = u;
        int l = (k + DAB_G / GB) % GBINS;
        for (int s = 0; s < 2; s++) { i[s] += h[s][l][0] - h[s][k][0]; q[s] += h[s][l][1] - h[s][k][1]; }
        w += p[l] - p[k];
    }
    r->guard = best;
    if (best > 0.999) best = 0.999;
    if (both > 0.999) both = 0.999;
    r->cn = best > 0.005 ? 10 * log10(best / (1 - best)) + 1.2 : -20;       /* (the filter is that much wider than the block) */
    r->both = both > 0.005 ? 10 * log10(both / (1 - both)) + 1.2 : -20;
}

/* DAB_T pairs from at on, turned back by dph a pair, to the carriers: 16 bits, the largest between 2^13 and 2^15 */
static void carriers(dab_t *d, int at, uint32_t dph, int16_t *x)
{
    const int16_t *z = d->z + 2 * at;
    uint32_t ph = (uint32_t)at * dph, mx = 0;
    for (int i = 0; i < DAB_T; i++, ph += dph) {
        int32_t a = z[2 * i], b = z[2 * i + 1], c = COS(ph), s = SIN(ph);
        d->w[2 * i] = (a * c - b * s) >> 7; d->w[2 * i + 1] = (a * s + b * c) >> 7;
    }
    int ex = 0;
    sfft_cfft_full(&d->fft, d->w, &ex);
    for (int i = 0; i < 2 * DAB_T; i++) { int32_t v = d->w[i]; mx |= (uint32_t)(v < 0 ? -v : v); }
    int sh = 0;
    while (mx >> sh >= 1u << 15) sh++;
    for (int i = 0; i < 2 * DAB_T; i++) x[i] = (int16_t)(d->w[i] >> sh);
}

/* by k quarter turns back */
static inline void turn(int32_t *a, int32_t *b, int k)
{
    int32_t x = *a, y = *b;
    switch (k & 3) { case 1: *a = y; *b = -x; break; case 2: *a = -x; *b = -y; break; case 3: *a = -y; *b = x; break; default: break; }
}

/* the reference symbol against what is known of it: how many carriers the frequency is off */
static int coarse(dab_t *d, const int16_t *x, double *sharp)
{
    /* from carrier to carrier, so that it does not matter where in the guard the piece began */
    static int32_t q[DAB_T][2];
    for (int k = 0; k < DAB_T; k++) {
        const int16_t *a = x + 2 * k, *b = x + 2 * ((k - 1) & (DAB_T - 1));
        q[k][0] = ((int32_t)a[0] * b[0] + (int32_t)a[1] * b[1]) >> 1; q[k][1] = ((int32_t)a[1] * b[0] - (int32_t)a[0] * b[1]) >> 1;
    }
    double v[2 * CIMAX + 1];
    int best = 0;
    for (int c = -CIMAX; c <= CIMAX; c++) {
        int64_t si = 0, sq = 0;
        for (int k = 1 - DAB_K / 2; k <= DAB_K / 2; k++) {
            int p = d->ref[k & (DAB_T - 1)], o = d->ref[(k - 1) & (DAB_T - 1)];
            if (p > 3 || o > 3) continue;
            int32_t a = q[(k + c) & (DAB_T - 1)][0], b = q[(k + c) & (DAB_T - 1)][1];
            turn(&a, &b, p - o);
            si += a; sq += b;
        }
        v[c + CIMAX] = hypot((double)si, (double)sq);
        if (v[c + CIMAX] > v[best + CIMAX]) best = c;
    }
    double o = 1;
    for (int c = -CIMAX; c <= CIMAX; c++) if (abs(c - best) > 1 && v[c + CIMAX] > o) o = v[c + CIMAX];
    *sharp = v[best + CIMAX] / o;
    return best;
}

/* the echoes: where in the piece the reference symbol really began, the first of the strong ones */
static int echoes(dab_t *d, const int16_t *x, int ci)
{
    for (int k = 0; k < DAB_T; k++) {
        int32_t a = 0, b = 0;
        if (d->ref[k] < 4) { a = x[2 * ((k + ci) & (DAB_T - 1))]; b = x[2 * ((k + ci) & (DAB_T - 1)) + 1]; turn(&a, &b, d->ref[k]); }
        d->w[2 * k] = a * 1024; d->w[2 * k + 1] = -b * 1024;       /* (the conjugate: backwards with the forward transform) */
    }
    int ex = 0;
    sfft_cfft_full(&d->fft, d->w, &ex);
    static float p[DAB_T];
    float m = 0, mean = 0;
    int at = 0;
    for (int k = 0; k < DAB_T; k++) {
        float a = (float)(d->w[2 * k] >> 8), b = (float)(d->w[2 * k + 1] >> 8);
        p[k] = a * a + b * b;
        mean += p[k] / DAB_T;
        if (p[k] > m) { m = p[k]; at = k; }
    }
    float lim = m / 8 > 12 * mean ? m / 8 : 12 * mean;
    int first = at;
    for (int k = 1; k < DAB_G; k++) if (p[(at - k) & (DAB_T - 1)] >= lim) first = at - k;
    return first;
}

void dab_viterbi(dab_t *d, const int8_t *soft, uint8_t out[96])
{
    enum { N = 774 };
    static uint8_t o[32];                   /* the coder's three different bits for state 2 j and a 0 */
    if (!o[1])
        for (int j = 0; j < 32; j++)
            for (int g = 0; g < 3; g++) o[j] |= (uint8_t)(__builtin_parity((unsigned)(2 * j) & (unsigned)(g == 0 ? 0133 : g == 1 ? 0171 : 0145)) << g);
    int32_t m[2][64], *a = m[0], *b = m[1];
    for (int i = 0; i < 64; i++) a[i] = i ? -(1 << 20) : 0;
    for (int t = 0; t < N; t++) {
        /* of four coded bits three are sent; in the last hundred steps now and then two */
        int s0 = *soft++, s1 = *soft++, s2 = t < 672 || (t < 768 && (t & 7) != 7) ? *soft++ : 0;
        int32_t x[8];
        for (int k = 0; k < 8; k++) x[k] = (k & 1 ? -s0 : s0) + (k & 2 ? -s1 : s1) + (k & 4 ? -s2 : s2);
        uint32_t lo = 0, hi = 0;
        for (int j = 0; j < 32; j++) {
            int32_t v = x[o[j]], p = a[2 * j], q = a[2 * j + 1], u, w;
            u = p + v; w = q - v;
            if (w > u) { u = w; lo |= 1u << j; }
            b[j] = u;
            u = p - v; w = q + v;
            if (w > u) { u = w; hi |= 1u << j; }
            b[j + 32] = u;
        }
        d->dec[t] = (uint64_t)hi << 32 | lo;
        int32_t *y = a; a = b; b = y;
    }
    uint8_t bit[N];
    for (int t = N - 1, s = 0; t >= 0; t--) { bit[t] = (uint8_t)(s >> 5); s = (s << 1 & 63) | (int)(d->dec[t] >> s & 1); }
    /* what makes the bits look like noise: x^9 + x^5 + 1 */
    uint32_t r = 0x1ff;
    memset(out, 0, 96);
    for (int i = 0; i < 768; i++) {
        uint32_t w = (r >> 8 ^ r >> 4) & 1;
        r = r << 1 | w;
        out[i >> 3] |= (uint8_t)((bit[i] ^ w) << (7 - (i & 7)));
    }
}

/* a frame whose reference symbol's guard interval starts at about s */
static int frame(dab_t *d, int s, int n, dab_res_t *r, dab_ens_t *e)
{
    enum { W = 384 };                       /* so far off at most */
    static int64_t c[2 * W + DAB_G + 1][2];
    int s0 = s - W;
    if (s0 < 0) s0 = 0;
    int span = s + W - s0;
    if (s0 + span + 4 * DAB_L > n) span = n - 4 * DAB_L - s0;
    if (span < 1) return -1;
    memset(c, 0, sizeof c);
    for (int l = 0; l < 4; l++) {
        const int16_t *a = d->z + 2 * (s0 + l * DAB_L), *b = a + 2 * DAB_T;
        int64_t i = 0, q = 0;
        for (int t = 0; t < span + DAB_G; t++) {
            c[t][0] += i; c[t][1] += q;
            i += (int32_t)b[2 * t] * a[2 * t] + (int64_t)((int32_t)b[2 * t + 1] * a[2 * t + 1]);
            q += (int32_t)b[2 * t + 1] * a[2 * t] - (int64_t)((int32_t)b[2 * t] * a[2 * t + 1]);
        }
        c[span + DAB_G][0] += i; c[span + DAB_G][1] += q;
    }
    double best = 0, bi = 1, bq = 0;
    int at = 0;
    for (int t = 0; t < span; t += 4) {
        double i = (double)(c[t + DAB_G][0] - c[t][0]), q = (double)(c[t + DAB_G][1] - c[t][1]), p = i * i + q * q;
        if (p > best) { best = p; at = t; bi = i; bq = q; }
    }
    double turns = atan2(bq, bi) / (2 * M_PI);              /* in DAB_T pairs: the frequency's part under a carrier */
    uint32_t dph = (uint32_t)(int64_t)llrint(-turns / DAB_T * 4294967296.0);
    int u = s0 + at + DAB_G - 160;                          /* a piece that surely begins in the guard */
    if (u < 0) u = 0;
    carriers(d, u, dph, d->x[0]);
    double sharp;
    int ci = coarse(d, d->x[0], &sharp);
    if (sharp > r->sync) r->sync = sharp;
    if (sharp < 1.35) return 0;
    int t0 = echoes(d, d->x[0], ci);
    if (t0 > DAB_T / 2) t0 -= DAB_T;
    u += t0 - 24;
    if (u < 0) u = 0;
    if (u + 3 * DAB_L + DAB_T > n) return -1;
    r->frames++;
    r->at = u + 24;
    r->offset = (ci + turns) * 1000;
    r->npt = 0;
    for (int l = 0; l < 4; l++) carriers(d, u + l * DAB_L, dph, d->x[l]);
    uint32_t back = (uint32_t)(-(int64_t)ci * DAB_L * (4294967296LL / DAB_T));       /* what whole carriers turn from symbol to symbol */
    int32_t cs = COS(back), sn = SIN(back);
    for (int l = 1; l < 4; l++) {
        int8_t *so = d->soft + (l - 1) * 2 * DAB_K;
        int64_t sum = 0;
        for (int k = 0; k < DAB_K; k++) {
            int j = 2 * ((d->car[k] + ci) & (DAB_T - 1));
            const int16_t *a = d->x[l] + j, *b = d->x[l - 1] + j;
            int32_t i = ((int32_t)a[0] * b[0] >> 1) + ((int32_t)a[1] * b[1] >> 1), q = ((int32_t)a[1] * b[0] >> 1) - ((int32_t)a[0] * b[1] >> 1);
            int32_t x = (int32_t)(((int64_t)i * cs - (int64_t)q * sn) >> 15), y = (int32_t)(((int64_t)i * sn + (int64_t)q * cs) >> 15);
            d->w[2 * k] = x; d->w[2 * k + 1] = y;
            sum += (x < 0 ? -(int64_t)x : x) + (y < 0 ? -(int64_t)y : y);
        }
        int64_t unit = sum / (2 * DAB_K) + 1;               /* the mean of one part */
        int32_t f = (int32_t)((40LL << 24) / unit + 1);     /* it becomes 40 */
        int shift = 24;
        while (f > 1 << 30) { f >>= 1; shift--; }
        for (int k = 0; k < DAB_K; k++)
            for (int p = 0; p < 2; p++) {
                int64_t v = ((int64_t)d->w[2 * k + p] * f) >> shift;
                so[k + p * DAB_K] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
            }
        for (int k = l - 1; k < DAB_K && r->npt < DAB_PTS; k += 12, r->npt++) { r->pt[2 * r->npt] = so[k]; r->pt[2 * r->npt + 1] = so[k + DAB_K]; }
    }
    int good = 0;
    for (int g = 0; g < 4; g++) {
        uint8_t b[96];
        dab_viterbi(d, d->soft + g * 2304, b);
        for (int i = 0; i < 3; i++) good += dab_fib(e, b + 32 * i);
    }
    r->fibs += DAB_FIBS; r->good += good;
    tick(d);
    return good;
}

int dab_piece(dab_t *d, const int16_t *iq, int n, double fs, double off, int mirror, dab_res_t *r, dab_ens_t *e)
{
    memset(r, 0, sizeof *r);
    r->at = -1; r->cn = -20;
    if (!d->ok) return 0;
    r->n = n = resample(d, iq, n, fs, off, mirror);
    if (n < 2 * DAB_L) return 0;
    guard(d->z, n, r);
    tick(d);
    if (n < DAB_NEED) return 0;
    /* the silence: its power against what is before and behind it, over all frames in the piece */
    int nh = n / HOP, per = DAB_FRAME / HOP, nl = (DAB_NULL - 2 * HOP) / HOP;        /* (hops that lie in it wherever it starts) */
    float *p = malloc(sizeof *p * (size_t)(nh + 1));
    if (!p) return 0;
    p[0] = 0;
    for (int h = 0; h < nh; h++) {
        int64_t s = 0;
        const int16_t *z = d->z + 2 * h * HOP;
        for (int j = 0; j < 2 * HOP; j++) s += (int32_t)z[j] * z[j];
        p[h + 1] = p[h] + (float)(s >> 8);
    }
    int side = 60, best = -1;
    double low = 0.85;
    for (int h = 0; h < per && h + nl + 2 < nh; h++) {
        double a = 0, b = 0;
        for (int k = h; k * HOP + DAB_NULL + 4 * DAB_L <= n; k += per) {
            int l0 = k - 2 - side < 0 ? 0 : k - 2 - side, l1 = k - 2 < 0 ? 0 : k - 2, r0 = k + nl + 3, r1 = r0 + side > nh ? nh : r0 + side;
            a += (p[k + nl] - p[k]) / nl;
            b += (p[l1] - p[l0] + p[r1] - p[r0]) / (l1 - l0 + r1 - r0);
        }
        if (b > 0 && a / b < low) { low = a / b; best = h; }
    }
    free(p);
    int good = 0;
    if (best >= 0)
        for (int s = best * HOP + DAB_NULL - HOP / 2; s < n; s += DAB_FRAME) {
            int g = frame(d, s, n, r, e);
            if (g > 0) good += g;
        }
    return good;
}

/* ================================================================ the rate */
int dab_plan(const float *p, int nbins, double df, double fc, const float seen[DAB_DIVS + 1], double look, double per, dab_plan_t *r)
{
    const double BW = 1.54e6, NEED = (double)DAB_NEED / DAB_RATE, FRAME = 0.096;
    /* the block's power, and the quietest place in Band III of the same width: the noise */
    int w = (int)(BW / df + 0.5), a = (int)((fc - BW / 2) / df + 0.5), b0 = (int)(174e6 / df), b1 = (int)(240e6 / df);
    if (w < 1 || a < 0 || b1 + w >= nbins) return -1;
    double own = 0, s = 0, least = 0, best = 0;
    for (int i = 0; i < w; i++) { own += p[a + i]; s += p[b0 + i]; }
    least = s;
    for (int i = b0; i + w < b1; i++) { s += p[i + w] - p[i]; if (s < least) least = s; }
    double sig = own - least;
    if (sig < 0.02 * least) sig = 0.02 * least;
    for (int q = 1; q <= (look > 0 ? 1 : DAB_DIVS); q++) {
        double fs = 250e6 / q, f = sdr_fold(p, nbins, df, fc, BW, fs);
        if (f < -90) continue;                              /* (on its own mirror) */
        dab_plan_t c = { .div = q, .fs = fs };
        double cn = 10 * log10(sig / (least + own / pow(10, f / 10)));
        if (seen && seen[q] > -90) cn = seen[q];
        c.cn = cn;
        int D = sdr_split((int)(fs / 2.5e6), &c.m, &c.d2);
        double fa = sdr_alias(fc, fs, &c.mirror);
        c.step = (uint32_t)(4 * lrint(fa / fs * 1024));     /* (steps of 4: ddc.h's table repeats after 1024 and stays in the cache) */
        c.off = fa - c.step * fs / 4096;
        /* the time base for it: the FPGA has other settings for a divider of 2-3, 4-7, 8-15 and from 16 on, so one of the same kind; with
         * one that is faster the part before the trigger is not full when it comes (sdr_choose()) */
        static const double TDIV[6] = { 1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3 };
        double full = 0, near = 1e9;
        for (int i = 0; i < 12; i++) {
            int depth = i < 6 ? 8000000 : 4000000;
            double stock = spd_rate(depth, TDIV[i % 6], 1), d = 250e6 / stock;
            int kind = d < 3.9 ? 0 : d < 7.9 ? 1 : d < 15.9 ? 2 : 3;
            if (kind != (q < 4 ? 0 : q < 8 ? 1 : q < 16 ? 2 : 3) || (q == 1) != (d < 1.9)) continue;
            double cost = (d > q - 0.1 ? log(d / q) : 10 + log(q / d)) + (i < 6 ? 0 : 100);
            if (cost <= near) {            /* (of several the slowest: all of the memory is of this capture then) */
                near = cost; c.depth = depth; c.tdiv = TDIV[i % 6]; c.own = fabs(d - q) < 0.01; full = stock > fs * 1.001 ? 0.5 + 0.49 * fs / stock : 1; }
        }
        if (!c.depth) continue;
        double T = look > 0 ? look : FRAME + NEED + 0.001;
        c.n = T * fs > c.depth * full - 16 ? (int)(c.depth * full) - 16 : (int)(T * fs);
        c.n &= ~7;
        T = c.n / fs;
        c.has = (T - NEED) / FRAME;
        c.has = c.has < 0 ? 0 : c.has > 1 ? 1 : c.has;
        if (look > 0) { *r = c; return 0; }
        /* lists a second: the capture, its reading, 7 us a pair for the rest; from 5 dB on a list comes out right, but what is expected is not that exact */
        double score = c.has / (c.depth / fs + 0.06 + c.n * per + c.n / D * 7e-6), g = (cn - 2) / 6;
        score *= g > 1 ? 1 : g > 0.05 ? g : 0.05 * pow(10, (cn - 2.3) / 5);
        if (score > best) { best = score; *r = c; }
    }
    return best > 0 ? 0 : -1;
}
