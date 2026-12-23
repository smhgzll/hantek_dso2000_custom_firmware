/* rds.c - the radio texts of an FM station (rds.h, docs/SDR.md)
 *
 * The signal: 1187.5 bits a second, each a whole period of one polarity or
 * the other (biphase), differentially coded, on a suppressed carrier at
 * 57 kHz. 26-bit blocks: 16 of data, 10 that check them and say which of the
 * group's four blocks it is.
 */
#include "rds.h"
#include "fir16.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BAUD 1187.5
#define FB 20000.0                          /* the 57 kHz band's pairs a second, about */
#define N1 96                               /* taps at most: into that rate; and there */
#define N2 45
#define BLK 1024

static const uint16_t OFFS[5] = { 0x0fc, 0x198, 0x168, 0x1b4, 0x350 };      /* A B C D C' */
static int16_t g_sin[1024 + 256];
static int16_t g_h1[N1] __attribute__((aligned(4)));
static int32_t g_h2[N2];
static int g_n1;
static int32_t g_b[BLK + N1];               /* I below, Q above */
static int g_have, g_skip;

static void window(int32_t *h2, int16_t *h1, int n, double fc)     /* a low-pass, fc in samples; Hamming's window */
{
    double v[N1], s = 0;
    for (int i = 0; i < n; i++) {
        double t = i - (n - 1) / 2.0, a = 2 * M_PI * fc * t;
        v[i] = (fabs(t) < 1e-9 ? 1 : sin(a) / a) * (0.54 + 0.46 * cos(2 * M_PI * t / (n - 1)));
        s += v[i];
    }
    for (int i = 0; i < n; i++) if (h1) h1[i] = (int16_t)lrint(v[i] / s * 16384); else h2[i] = (int32_t)lrint(v[i] / s * 16384);
}

void rds_clear(rds_t *r)
{
    r->pi = 0; r->pty = -1; r->tp = r->ta = r->ms = 0;
    r->psok = r->psnok = 0; r->rtok = 0; r->rta = 2;
    memset(r->ps, 0, sizeof r->ps);
    memset(r->psn, 0, sizeof r->psn);
    memset(r->rt, 0, sizeof r->rt);
    memset(r->rtb, 0, sizeof r->rtb);
    r->name[0] = r->text[0] = r->clock[0] = 0;
    r->groups = r->blocks = r->bad = r->last = r->total = 0;
}

void rds_start(rds_t *r, double r1)
{
    if (!g_sin[256]) for (int i = 0; i < 1024 + 256; i++) g_sin[i] = (int16_t)lrint(32767 * sin(2 * M_PI * i / 1024));
    r->r1 = r1;
    r->ph = 0;
    r->dph = (uint32_t)llrint(57000 / r1 * 4294967296.0);
    r->dec = (int)(r1 / FB + 0.5);
    if (r->dec < 1) r->dec = 1;
    r->k = r->n = 0;
    /* 2.4 kHz stay; what would fold onto them is 45 dB down */
    g_n1 = (int)(3.3 * r->dec * FB / 13000) * 2 + 1;
    if (g_n1 > N1 - 1) g_n1 = N1 - 1;
    if (g_n1 < 3) g_n1 = 3;
    window(NULL, g_h1, g_n1, 7000 / r1);
    while (g_n1 & 3) g_h1[g_n1++] = 0;       /* (fir16.h) */
    window(g_h2, NULL, N2, 2900 / (r1 / r->dec));
    g_have = g_skip = 0;
}

void rds_feed(void *arg, const int16_t *x, int n)
{
    rds_t *r = arg;
    while (n > 0) {
        int m = n < BLK ? n : BLK;
        for (int k = 0; k < m; k++) {
            int32_t v = x[k];
            g_b[g_have + k] = (int32_t)((uint32_t)(-(v * g_sin[r->ph >> 22]) >> 15) << 16 | (uint16_t)(v * g_sin[(r->ph >> 22) + 256] >> 15));
            r->ph += r->dph;
        }
        x += m; n -= m;
        g_have += m;
        int j = g_skip;
        for (; j + g_n1 <= g_have; j += r->dec) {
            int32_t a = 0, b = 0;
            fir16_iq(g_b + j, g_h1, g_n1, &a, &b);
            if (r->n < RDS_BB) { r->i[r->n] = (int16_t)(a >> 12 > 32767 ? 32767 : a >> 12 < -32767 ? -32767 : a >> 12);
                                 r->q[r->n] = (int16_t)(b >> 12 > 32767 ? 32767 : b >> 12 < -32767 ? -32767 : b >> 12); r->n++; }
        }
        g_skip = j > g_have ? j - g_have : 0;
        int keep = j > g_have ? 0 : g_have - j;
        memmove(g_b, g_b + g_have - keep, (size_t)keep * 4);
        g_have = keep;
    }
}

/* ---------------------------------------------------------------- blocks */
static uint32_t crc(uint32_t data)          /* the 10 check bits of 16, without an offset */
{
    uint32_t v = data << 10;
    for (int i = 25; i >= 10; i--) if (v >> i & 1) v ^= 0x5b9u << (i - 10);      /* x10+x8+x7+x5+x4+x3+1 */
    return v & 0x3ff;
}

uint32_t rds_word(uint16_t data, int block) { return (uint32_t)data << 10 | (crc(data) ^ OFFS[block == 4 ? 4 : block]); }

static int which(uint32_t w)                /* the block a 26-bit word is: 0..4, -1 none */
{
    uint32_t o = crc(w >> 10) ^ (w & 0x3ff);
    for (int i = 0; i < 5; i++) if (OFFS[i] == o) return i;
    return -1;
}

/* EBU's letters (IEC 62106) from 0x80 on */
static const char *const HIGH[128] = {
    "á", "à", "é", "è", "í", "ì", "ó", "ò", "ú", "ù", "Ñ", "Ç", "Ş", "ß", "¡", "Ĳ",
    "â", "ä", "ê", "ë", "î", "ï", "ô", "ö", "û", "ü", "ñ", "ç", "ş", "ğ", "ı", "ĳ",
    "ª", "α", "©", "‰", "Ğ", "ě", "ň", "ő", "π", "€", "£", "$", "←", "↑", "→", "↓",
    "º", "¹", "²", "³", "±", "İ", "ń", "ű", "µ", "¿", "÷", "°", "¼", "½", "¾", "§",
    "Á", "À", "É", "È", "Í", "Ì", "Ó", "Ò", "Ú", "Ù", "Ř", "Č", "Š", "Ž", "Đ", "Ŀ",
    "Â", "Ä", "Ê", "Ë", "Î", "Ï", "Ô", "Ö", "Û", "Ü", "ř", "č", "š", "ž", "đ", "ŀ",
    "Ã", "Å", "Æ", "Œ", "ŷ", "Ý", "Õ", "Ø", "Þ", "Ŋ", "Ŕ", "Ć", "Ś", "Ź", "Ŧ", "ð",
    "ã", "å", "æ", "œ", "ŵ", "ý", "õ", "ø", "þ", "ŋ", "ŕ", "ć", "ś", "ź", "ŧ", " " };

static const char PLAIN[129] = "aaeeiioouuNCSs!I" "aaeeiioouuncsgii" "aac%GenopEL$<^>v" "o123+Inuu?/o113S"
                                "AAEEIIOOUURCSZDL" "AAEEIIOOUUrcszdl" "AAAOyYOOTNRCSZTd" "aaaowyootnrcszt ";

/* the same text in plain letters, for a screen whose font has no others */
void rds_plain(const char *s, char *o, size_t n)
{
    size_t k = 0;
    while (*s && k + 1 < n) {
        if (!(*s & 0x80)) { o[k++] = *s++; continue; }
        if (!strncmp(s, "\xe2\x80\xa6", 3)) { if (k + 4 > n) break; memcpy(o + k, s, 3); k += 3; s += 3; continue; }
        int i = 0;
        size_t l = 1;
        for (; i < 128; i++) { l = strlen(HIGH[i]); if ((HIGH[i][0] & 0x80) && !strncmp(s, HIGH[i], l)) break; }
        o[k++] = i < 128 ? PLAIN[i] : '?';
        if (i < 128) s += l; else { s++; while ((*s & 0xc0) == 0x80) s++; }
    }
    o[k] = 0;
}

size_t rds_letter(char *o, int c)
{
    if (c >= 0x80) { size_t n = strlen(HIGH[c - 0x80]); memcpy(o, HIGH[c - 0x80], n); return n; }
    *o = (char)(c < 0x20 || c == 0x7f ? ' ' : c);
    return 1;
}

static void trim(char *s, size_t n)
{
    while (n && s[n - 1] == ' ') n--;
    s[n] = 0;
}

static size_t gap(char *o) { memcpy(o, "\xe2\x80\xa6", 3); return 3; }

static void texts(rds_t *r)
{
    size_t n = 0;
    const uint8_t *p = r->psok == 15 ? r->ps : r->psn;
    int ok = r->psok == 15 ? 15 : r->psnok;
    for (int i = 0; i < 8; i++) {
        if (ok >> (i / 2) & 1) n += rds_letter(r->name + n, p[i]);
        else if (ok && !(i & 1) && !(i && !(ok >> (i / 2 - 1) & 1))) n += gap(r->name + n);
    }
    trim(r->name, n);
    n = 0;
    int end = 64, any = 0;
    for (int i = 0; i < 64; i++) if (r->rtb[i] && r->rt[i] == 0x0d) { end = i; break; }
    for (int i = 0; i < end; i++) if (r->rtb[i]) any = i + 1;
    if (end == 64) end = any;
    for (int i = 0; i < end; i++) {
        if (r->rtb[i]) n += rds_letter(r->text + n, r->rt[i]);
        else if (!i || r->rtb[i - 1]) n += gap(r->text + n);      /* not here yet */
    }
    trim(r->text, n);
}

static void text_at(rds_t *r, int at, const uint8_t *c, int n)
{
    for (int i = 0; i < n; i++)                      /* another text without a change of the flag */
        if (r->rtb[at + i] && r->rt[at + i] != c[i]) { memset(r->rtb, 0, sizeof r->rtb); break; }
    for (int i = 0; i < n; i++) { r->rt[at + i] = c[i]; r->rtb[at + i] = 1; }
}

static void group(rds_t *r, const uint16_t *d, int ok)      /* ok: bit a block; 16: C is a C' */
{
    if (ok & 1) {
        if (r->pi && d[0] != r->pi && (ok & 15) == 15) { rds_clear(r); r->pi = d[0]; }      /* another station */
        else if (!r->pi) r->pi = d[0];
        else if (d[0] != r->pi) return;
    }
    if (!(ok & 2)) return;
    int type = d[1] >> 12, b = d[1] >> 11 & 1;
    r->groups++;
    r->tp = d[1] >> 10 & 1;
    r->pty = d[1] >> 5 & 31;
    if (type == 0) {
        r->ta = d[1] >> 4 & 1;
        r->ms = d[1] >> 3 & 1;
        if (!(ok & 8)) return;
        int s = d[1] & 3;
        uint8_t c[2] = { (uint8_t)(d[3] >> 8), (uint8_t)d[3] };
        if ((r->psnok >> s & 1) && memcmp(r->psn + 2 * s, c, 2)) r->psnok = 0;        /* a name that changes */
        memcpy(r->psn + 2 * s, c, 2);
        r->psnok |= (uint8_t)(1 << s);
        if (r->psok == 15 && memcmp(r->ps + 2 * s, c, 2) && r->psnok != 15) { /* the old one stays until the new one is whole */ }
        if (r->psnok == 15) { memcpy(r->ps, r->psn, 8); r->psok = 15; r->psnok = 0; }
    } else if (type == 2) {
        int f = d[1] >> 4 & 1, s = d[1] & 15;
        if (f != r->rta) { memset(r->rtb, 0, sizeof r->rtb); r->rta = (uint8_t)f; }
        uint8_t c[4] = { (uint8_t)(d[2] >> 8), (uint8_t)d[2], (uint8_t)(d[3] >> 8), (uint8_t)d[3] };
        if (b) { if (ok & 8) text_at(r, 2 * s, c + 2, 2); }
        else {
            if (ok & 4) text_at(r, 4 * s, c, 2);
            if (ok & 8) text_at(r, 4 * s + 2, c + 2, 2);
        }
    } else if (type == 4 && !b && (ok & 12) == 12) {
        long mjd = (long)(d[1] & 3) << 15 | d[2] >> 1;
        int h = (d[2] & 1) << 4 | d[3] >> 12, m = d[3] >> 6 & 63, o = (d[3] & 31) * (d[3] & 32 ? -30 : 30);
        if (mjd > 50000 && h < 24 && m < 60) {
            long t = h * 60 + m + o;
            if (t < 0) { t += 1440; mjd--; }
            if (t >= 1440) { t -= 1440; mjd++; }
            /* the civil date of a Modified Julian Date */
            long a = mjd + 2432045, e = (4 * a + 3) / 146097, c = a - 146097 * e / 4, g = (4 * c + 3) / 1461, k = c - 1461 * g / 4, q = (5 * k + 2) / 153;
            int year = (int)(100 * e + g - 4800 + q / 10), mon = (int)(q + 3 - 12 * (q / 10)), day = (int)(k - (153 * q + 2) / 5 + 1);
            snprintf(r->clock, sizeof r->clock, "%04u-%02u-%02u %02u:%02u", (unsigned)year % 10000, (unsigned)mon % 100, (unsigned)day % 100,
                     (unsigned)(t / 60) % 100, (unsigned)(t % 60) % 100);
        }
    }
}

/* the bits of a piece; weak: the symbols' heights (NULL: no repair). Finds
 * where the groups start from the blocks that are right, then takes them all */
static int take(rds_t *r, const uint8_t *b, const float *high, int n)
{
    int hits[104] = { 0 }, best = 0, at = 0, right = 0;
    uint32_t w = 0;
    r->last = r->total = 0;
    for (int i = 0; i < n; i++) {
        w = (w << 1 | (b[i] & 1)) & 0x3ffffff;
        int k = i < 25 ? -1 : which(w);
        if (k >= 0) hits[((i - 25 - 26 * (k == 4 ? 2 : k)) % 104 + 104) % 104]++;
    }
    for (int i = 0; i < 104; i++) if (hits[i] > best) { best = hits[i]; at = i; }
    if (best < 2) return 0;                          /* one alone may be chance */
    for (int s = at - 104; s < n; s += 104) {
        uint16_t d[4] = { 0 };
        int ok = 0;
        for (int k = 0; k < 4; k++) {
            int o = s + 26 * k;
            if (o < 0 || o + 26 > n) continue;
            w = 0;
            for (int i = 0; i < 26; i++) w = w << 1 | (b[o + i] & 1);
            int t = which(w), good = t == k || (k == 2 && t == 4);
            r->total++; r->blocks++;
            if (!good && high) {
                /* a symbol that was wrong makes two bits wrong, its own and the next: the three weakest are tried */
                int used[3] = { -1, -1, -1 };
                for (int j = 0; j < 3 && !good; j++) {
                    int m = -1;
                    for (int i = 0; i <= 26; i++)    /* (bit i is symbol i against the one before: i - 1 may be it) */
                        if (o + i - 1 >= 0 && i != used[0] && i != used[1] && (m < 0 || high[o + i - 1] < high[o + m - 1])) m = i;
                    used[j] = m;
                    if (m < 0) break;
                    uint32_t v = w;
                    if (m > 0) v ^= 1u << (26 - m);
                    if (m < 26) v ^= 1u << (25 - m);
                    t = which(v);
                    if (t == k || (k == 2 && t == 4)) { good = 1; w = v; }
                }
            }
            if (!good) { r->bad++; continue; }
            right++;
            d[k] = (uint16_t)(w >> 10);
            ok |= 1 << k;
        }
        if (ok) group(r, d, ok);
    }
    r->last = right;
    texts(r);
    return right;
}

int rds_bits(rds_t *r, const uint8_t *b, int n) { return take(r, b, NULL, n); }

int rds_end(rds_t *r)
{
    static int16_t zi[RDS_BB], zq[RDS_BB];
    static float si[RDS_BB / 12], sq[RDS_BB / 12], hi[RDS_BB / 12];
    static uint8_t bits[RDS_BB / 12];
    static int16_t w[16][32];
    double fb = r->r1 / r->dec, T = fb / BAUD;
    int n = r->n - N2 + 1, best = 0;
    r->last = r->total = 0;
    if (n < 110 * T || T > 30) return 0;
    for (int i = 0; i < n; i++) {
        int32_t a = 0, b = 0;
        for (int k = 0; k < N2; k++) { a += g_h2[k] * r->i[i + k]; b += g_h2[k] * r->q[i + k]; }
        a >>= 14; b >>= 14;
        zi[i] = (int16_t)(a > 16383 ? 16383 : a < -16383 ? -16383 : a);
        zq[i] = (int16_t)(b > 16383 ? 16383 : b < -16383 ? -16383 : b);
    }
    /* a bit's shape at 16 places between two samples; the 16 clocks tried */
    int L = (int)ceil(T) + 1;
    for (int f = 0; f < 16; f++)
        for (int i = 0; i < L; i++) {
            double u = (i - f / 16.0) / T;
            w[f][i] = (int16_t)(u >= 0 && u < 1 ? lrint(4096 * sin(2 * M_PI * u)) : 0);
        }
    int ns = (int)((n - L - 1) / T) - 1;
    if (ns > RDS_BB / 12) ns = RDS_BB / 12;
    int64_t most = -1;
    uint32_t step = (uint32_t)lrint(T * 65536);
    for (int p = 0; p <= 16; p++) {                  /* the last round: the best one again, kept */
        int c = p < 16 ? p : best, half = p < 16 ? 1 + ns / 480 : 1;
        uint32_t t = (uint32_t)lrint(c * T / 16 * 65536);
        int64_t e = 0;
        for (int k = 0; k < ns; k += half, t += step * (uint32_t)half) {
            int s0 = (int)((t + 2047) >> 16), f;
            /* the first sample at or after the bit's start is s0; f: how far before it the start is */
            uint32_t early = ((uint32_t)s0 << 16) - t;
            f = (int)((16 - (early >> 12)) & 15);
            if (f) s0--;
            const int16_t *v = w[f];
            int32_t a = 0, b = 0;
            for (int i = 0; i < L; i++) { a += v[i] * (zi[s0 + i] >> 1); b += v[i] * (zq[s0 + i] >> 1); }
            a >>= 10; b >>= 10;
            e += (int64_t)a * a + (int64_t)b * b;
            if (p == 16) { si[k] = (float)a; sq[k] = (float)b; }
        }
        if (p < 16 && e > most) { most = e; best = p; }
    }
    /* the carrier: the angle of the squares over 21 bits (a bit's sign falls
     * out of its square), followed without a jump */
    double cr = 0, ci = 0, was = 0;
    for (int k = 0; k < 10 && k < ns; k++) { cr += si[k] * si[k] - sq[k] * sq[k]; ci += 2.0 * si[k] * sq[k]; }
    int prev = 0;
    for (int k = 0; k < ns; k++) {
        if (k + 10 < ns) { int j = k + 10; cr += si[j] * si[j] - sq[j] * sq[j]; ci += 2.0 * si[j] * sq[j]; }
        if (k - 11 >= 0) { int j = k - 11; cr -= si[j] * si[j] - sq[j] * sq[j]; ci -= 2.0 * si[j] * sq[j]; }
        double a = atan2(ci, cr) / 2;
        if (k) { while (a - was > M_PI / 2) a -= M_PI; while (a - was < -M_PI / 2) a += M_PI; }
        was = a;
        float v = (float)(si[k] * cos(a) + sq[k] * sin(a));
        int s = v < 0;
        bits[k] = (uint8_t)(k ? s ^ prev : 0);
        prev = s;
        hi[k] = v < 0 ? -v : v;
    }
    return take(r, bits, hi, ns);
}

const char *rds_pty(int pty)
{
    static const char *const N[32] = { "", "News", "Current affairs", "Information", "Sport", "Education", "Drama", "Culture", "Science", "Varied",
        "Pop music", "Rock music", "Easy listening", "Light classical", "Classical", "Other music", "Weather", "Finance", "Children's", "Social affairs",
        "Religion", "Phone in", "Travel", "Leisure", "Jazz", "Country", "National music", "Oldies", "Folk music", "Documentary", "Alarm test", "Alarm" };
    return pty >= 0 && pty < 32 ? N[pty] : "";
}
