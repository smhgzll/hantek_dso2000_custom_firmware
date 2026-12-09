/* Protocol decoders for dsomod la captures: UART, I2C, SPI.
 *
 *   dsomod la decode FILE [-r RATE] uart:CH[:BAUD]
 *                                    i2c:SCL:SDA
 *                                    spi:CLK:MOSI[:CS[:MODE]]
 *
 * FILE is a capture of dsomod la: .sr written by dsomod la (stored, not
 * compressed; the rate comes from its metadata) or raw samples (.bin, one
 * byte per sample, D0 = bit 0, needs -r). CS "-" = no chip select.
 *
 * UART: 8 data bits, no parity, 1 stop bit, idle high, LSB first; each bit
 * is read in its middle. I2C: START/STOP from SDA while SCL is high, bits
 * at SCL rising, the 9th bit is ACK (low) or NAK. SPI: mode 0..3 (CPOL,
 * CPHA), MSB first, CS low = selected.
 */
#include "dsomod.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIT(buf, i, ch) (((buf)[i] >> (ch)) & 1)

static int add(la_ann_t *out, int max, int *n, uint32_t s, uint32_t e, int row, int kind,
               const char *fmt, unsigned v)
{
    if (*n >= max) return -1;
    la_ann_t *a = &out[(*n)++];
    a->s = s; a->e = e > s ? e : s + 1; a->row = (uint8_t)row; a->kind = (uint8_t)kind;
    a->value = (uint16_t)v;
    snprintf(a->text, sizeof a->text, fmt, v);
    return 0;
}

static int uart(const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, uint32_t rate,
                la_ann_t *out, int max, char *err, size_t el)
{
    double bit = (double)rate / c->baud;
    int ch = c->uart_ch, k = 0;
    if (bit < 3.0) {
        snprintf(err, el, "%u samples/s is too slow for %u baud (want 3 or more samples per bit)",
                 (unsigned)rate, (unsigned)c->baud);
        return -1;
    }
    /* in sync only after the line was idle (high) for a whole frame: a
     * capture that begins inside a byte would otherwise be read from a data
     * edge, and give wrong bytes until a pause; the same after a bad stop bit */
    uint32_t high = 0, need = (uint32_t)(bit * 10);
    int sync = 0;
    for (uint32_t i = 1; i < n; i++) {
        if (BIT(b, i, ch)) { high++; continue; }
        int edge = BIT(b, i - 1, ch) == 1;
        uint32_t was_high = high;
        high = 0;
        if (!edge) continue;                                            /* start bit edge */
        if (!sync && was_high < need) continue;
        uint32_t s = i;
        double mid = s + bit / 2;
        if ((uint32_t)mid >= n) break;
        if (BIT(b, (uint32_t)mid, ch)) continue;                        /* glitch */
        double stop = s + bit * 9.5;
        if ((uint32_t)stop >= n) break;
        unsigned v = 0;
        for (int j = 0; j < 8; j++) v |= (unsigned)BIT(b, (uint32_t)(s + bit * (1.5 + j)), ch) << j;
        int ok = BIT(b, (uint32_t)stop, ch);
        if (add(out, max, &k, s, (uint32_t)(s + bit * 10), ch, ok ? LA_ANN_DATA : LA_ANN_ERROR,
                ok ? "%02X" : "%02X!", v)) break;
        sync = ok;
        i = (uint32_t)stop;                  /* look for the next start after the stop bit */
        high = 1;                            /* the stop bit */
    }
    return k;
}

static int i2c(const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, la_ann_t *out, int max)
{
    int scl = c->scl, sda = c->sda, k = 0;
    int state = 0;                           /* 0 idle, 1 address byte, 2 data bytes */
    int bits = 0;
    unsigned v = 0;
    uint32_t bstart = 0;
    for (uint32_t i = 1; i < n; i++) {
        int c0 = BIT(b, i - 1, scl), c1 = BIT(b, i, scl);
        int d0 = BIT(b, i - 1, sda), d1 = BIT(b, i, sda);
        if (c0 && c1 && d0 != d1) {          /* SDA moves while SCL is high */
            if (d0 && !d1) {
                if (add(out, max, &k, i, i + 1, sda, LA_ANN_START, "S", 0)) break;
                state = 1; bits = 0; v = 0;
            } else {
                if (add(out, max, &k, i, i + 1, sda, LA_ANN_STOP, "P", 0)) break;
                state = 0;
            }
            continue;
        }
        if (!state || c0 || !c1) continue;  /* bits at SCL rising */
        if (bits < 8) {
            if (bits == 0) bstart = i;
            v = (v << 1) | (unsigned)d1;
            bits++;
            continue;
        }
        /* 9th bit: ACK (SDA low) or NAK */
        int ack = !d1;
        if (state == 1) {
            if (add(out, max, &k, bstart, i, sda, ack ? LA_ANN_ADDR : LA_ANN_ERROR,
                    (v & 1) ? "@%02X R" : "@%02X W", v >> 1)) break;
            out[k - 1].value = (uint16_t)v;
            state = 2;
        } else if (add(out, max, &k, bstart, i, sda, ack ? LA_ANN_DATA : LA_ANN_ERROR,
                       ack ? "%02X" : "%02X!", v)) break;
        bits = 0; v = 0;
    }
    return k;
}

static int spi(const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, la_ann_t *out, int max)
{
    int cpol = c->spi_mode >> 1 & 1, cpha = c->spi_mode & 1, k = 0;
    int rising = (cpol ^ cpha) == 0;         /* mode 0 and 3: data read at the rising edge */
    int bits = 0;
    unsigned v = 0;
    uint32_t bstart = 0;
    for (uint32_t i = 1; i < n; i++) {
        if (c->cs >= 0) {
            int s0 = BIT(b, i - 1, c->cs), s1 = BIT(b, i, c->cs);
            if (s0 != s1) { bits = 0; v = 0; }    /* selected or released: a new word */
            if (s1) continue;
        }
        int k0 = BIT(b, i - 1, c->clk), k1 = BIT(b, i, c->clk);
        if (k0 == k1 || k1 != rising) continue;
        if (bits == 0) bstart = i;
        v = (v << 1) | (unsigned)BIT(b, i, c->mosi);
        if (++bits == 8) {
            if (add(out, max, &k, bstart, i, c->mosi, LA_ANN_DATA, "%02X", v)) break;
            bits = 0; v = 0;
        }
    }
    return k;
}

int la_decode(const la_dec_cfg_t *c, const uint8_t *buf, uint32_t n, uint32_t rate,
              la_ann_t *out, int max, char *err, size_t el)
{
    err[0] = 0;
    switch (c->proto) {
    case LA_DEC_UART: return uart(c, buf, n, rate, out, max, err, el);
    case LA_DEC_I2C:  return i2c(c, buf, n, out, max);
    case LA_DEC_SPI:  return spi(c, buf, n, out, max);
    }
    return 0;
}

/* "uart:2:115200", "i2c:3:4", "spi:5:6:7:0" (CS "-" = none) */
int la_parse_decoder(const char *s, la_dec_cfg_t *c)
{
    char tmp[64], *f[6] = {0};
    int nf = 0;
    memset(c, 0, sizeof *c);
    c->baud = 115200; c->cs = -1; c->miso = -1;
    snprintf(tmp, sizeof tmp, "%s", s);
    for (char *p = strtok(tmp, ":"); p && nf < 6; p = strtok(NULL, ":")) f[nf++] = p;
    if (nf < 2) return -1;
    for (int i = 1; i < nf; i++) {
        if (!strcmp(f[0], "uart") && i == 2) continue;          /* the baud rate */
        if (!strcmp(f[0], "spi") && i == 4) continue;           /* the mode */
        if (!strcmp(f[i], "-")) continue;
        if (f[i][0] < '0' || f[i][0] > '7' || f[i][1]) return -1;
    }
    if (!strcmp(f[0], "uart")) {
        c->proto = LA_DEC_UART;
        c->uart_ch = atoi(f[1]);
        if (nf > 2) c->baud = (uint32_t)strtoul(f[2], NULL, 10);
        return c->baud >= 50 ? 0 : -1;
    }
    if (!strcmp(f[0], "i2c") && nf == 3) {
        c->proto = LA_DEC_I2C;
        c->scl = atoi(f[1]); c->sda = atoi(f[2]);
        return c->scl != c->sda ? 0 : -1;
    }
    if (!strcmp(f[0], "spi") && nf >= 3) {
        c->proto = LA_DEC_SPI;
        c->clk = atoi(f[1]); c->mosi = atoi(f[2]);
        if (nf > 3 && strcmp(f[3], "-")) c->cs = atoi(f[3]);
        if (nf > 4) c->spi_mode = atoi(f[4]);
        return c->spi_mode >= 0 && c->spi_mode <= 3 && c->clk != c->mosi ? 0 : -1;
    }
    return -1;
}

/* the decoder the Logic Analyzer screen set (la.conf); the lanes use it too */
void la_dec_from_conf(const conf_t *c, la_dec_cfg_t *d)
{
    memset(d, 0, sizeof *d);
    d->miso = -1;
    d->uart_ch = (int)conf_int(c, "UART_CH", 2) & 7;
    d->baud = (uint32_t)conf_int(c, "BAUD", 115200);
    if (d->baud < 50) d->baud = 115200;
    d->scl = (int)conf_int(c, "SCL", 3) & 7;
    d->sda = (int)conf_int(c, "SDA", 4) & 7;
    d->clk = (int)conf_int(c, "CLK", 5) & 7;
    d->mosi = (int)conf_int(c, "MOSI", 6) & 7;
    d->cs = (int)conf_int(c, "CS", 7);
    if (d->cs < -1 || d->cs > 7) d->cs = -1;
    d->spi_mode = (int)conf_int(c, "SPI_MODE", 0) & 3;
    d->proto = (int)conf_int(c, "PROTO", 0);
    if (d->proto < 0 || d->proto > LA_DEC_SPI) d->proto = LA_DEC_OFF;
}

/* our own .sr (stored entries) or raw samples */
static uint8_t *load(const char *path, uint32_t *n, uint32_t *rate, char *err, size_t el)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, el, "%s: %s", path, strerror(errno)); return NULL; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = len > 0 ? malloc((size_t)len) : NULL;
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) {
        fclose(f); free(d);
        snprintf(err, el, "%s: cannot read", path);
        return NULL;
    }
    fclose(f);
    const char *x = strrchr(path, '.');
    if (!x || strcmp(x, ".sr")) { *n = (uint32_t)len; return d; }
    /* walk the local file headers */
    uint8_t *data = NULL;
    uint32_t dlen = 0;
    for (long o = 0; o + 30 <= len && d[o] == 'P' && d[o + 1] == 'K' && d[o + 2] == 3 && d[o + 3] == 4;) {
        unsigned method = d[o + 8] | d[o + 9] << 8;
        uint32_t csz = d[o + 18] | d[o + 19] << 8 | (uint32_t)d[o + 20] << 16 | (uint32_t)d[o + 21] << 24;
        unsigned nl = d[o + 26] | d[o + 27] << 8, xl = d[o + 28] | d[o + 29] << 8;
        const char *name = (const char *)d + o + 30;
        uint8_t *body = d + o + 30 + nl + xl;
        if (body + csz > d + len) break;
        if (method != 0) { free(d); snprintf(err, el, "%s: compressed .sr (only dsomod's own)", path); return NULL; }
        if (nl == 8 && !memcmp(name, "metadata", 8)) {
            char meta[1024];
            snprintf(meta, sizeof meta, "%.*s", (int)(csz < sizeof meta - 1 ? csz : sizeof meta - 1), (char *)body);
            char *r = strstr(meta, "samplerate=");
            if (r) {
                double v = strtod(r + 11, &r);
                while (*r == ' ') r++;
                *rate = (uint32_t)(v * (*r == 'M' ? 1e6 : *r == 'k' ? 1e3 : *r == 'G' ? 1e9 : 1));
            }
        } else if (nl == 9 && !memcmp(name, "logic-1-1", 9)) {
            data = body; dlen = csz;
        }
        o = (long)(body - d) + csz;
    }
    if (!data) { free(d); snprintf(err, el, "%s: no logic-1-1 in it", path); return NULL; }
    memmove(d, data, dlen);
    *n = dlen;
    return d;
}

int cmd_la_decode(int argc, char **argv)
{
    /* argv[0] == "decode" */
    const char *file = NULL, *dec = NULL;
    uint32_t rate = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) rate = (uint32_t)strtod(argv[++i], NULL);
        else if (!file) file = argv[i];
        else dec = argv[i];
    }
    la_dec_cfg_t c;
    if (!file || !dec || la_parse_decoder(dec, &c)) {
        fprintf(stderr, "usage: dsomod la decode FILE [-r RATE] uart:CH[:BAUD] | i2c:SCL:SDA | "
                        "spi:CLK:MOSI[:CS|-[:MODE]]\n");
        return 2;
    }
    char err[160];
    uint32_t n = 0, frate = 0;
    uint8_t *buf = load(file, &n, &frate, err, sizeof err);
    if (!buf) { printf("%s\n", err); return 1; }
    if (!rate) rate = frate;
    if (!rate) { printf("give the sample rate (-r) for a raw file\n"); free(buf); return 2; }
    int max = 20000;
    la_ann_t *a = calloc((size_t)max, sizeof *a);
    int k = a ? la_decode(&c, buf, n, rate, a, max, err, sizeof err) : -1;
    if (k < 0) { printf("%s\n", err[0] ? err : "out of memory"); free(buf); free(a); return 1; }
    for (int i = 0; i < k; i++) {
        const char *kind = a[i].kind == LA_ANN_ERROR ? (c.proto == LA_DEC_UART ? " (stop bit missing)" : " NAK") :
                           c.proto == LA_DEC_I2C && a[i].kind != LA_ANN_START && a[i].kind != LA_ANN_STOP ? " ACK" : "";
        printf("%12.6f  %s%s", (double)a[i].s / rate, a[i].text, kind);
        if (c.proto == LA_DEC_UART && a[i].kind == LA_ANN_DATA) {
            unsigned v = a[i].value;
            if (v >= 32 && v < 127) printf("  '%c'", v);
            else if (v == '\r') printf("  '\\r'");
            else if (v == '\n') printf("  '\\n'");
        }
        printf("\n");
    }
    printf("%d %s\n", k, k == 1 ? "item" : "items");
    free(buf); free(a);
    return 0;
}
