/* kvis.c - takes the LA1010's files out of KingstVIS, Kingst's program for
 * its analyzers, on the scope: the user copies the download to a USB stick,
 * nothing has to be run on a PC. (dsomod cannot ship the files: they are
 * Kingst's. They are read, never executed here.)
 *
 * KingstVIS is a Qt program, and the files are in it as Qt resources:
 * "fwusb/fw01A2" (the FX2's firmware) and "fwfpga/LA1010A2" and so on. A
 * set of Qt resources is three tables in the program (the layout is Qt's,
 * written by its tool rcc):
 *   names    u16 length, u32 hash of the name, the name in UTF-16
 *   tree     per node: u32 name offset, u16 flags, then for a directory u32
 *            count and u32 first child; for a file u16, u16, u32 data
 *            offset; since format 2 also a u64 time
 *   data     per file: u32 length, the bytes (flag 1: u32 real length and
 *            a zlib stream)
 * all big-endian, without a header. The tables are found by what is in
 * them, not by symbols or addresses, so that the version of KingstVIS, the
 * kind of program file and a stripped symbol table do not matter:
 *   names    the entry "fwfpga" with its hash is there; from it the
 *            entries before and after, as long as length and hash fit
 *   tree     a root directory whose whole tree has names from that table
 *   data     the place where every file's length leads to the next file
 *
 * The file comes from a USB stick: every offset is checked.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include "kvis.h"

#define CHUNK      65536
#define NAMES_MAX  (512 * 1024)     /* the names table, each way from fwfpga */
#define NODES_MAX  20000
#define NEAR       (8u << 20)       /* the tables are close together: looked for here first */
#define FILE_MAX   (4 << 20)        /* one of Kingst's files */

/* --------------------------------------------------- inflate (RFC 1951) */

typedef struct {
    int (*more)(void *ctx, uint8_t *buf, size_t n);         /* > 0 bytes read */
    int (*out)(void *ctx, const uint8_t *buf, size_t n);    /* 0: go on */
    void *ctx;
    uint8_t in[8192], win[32768];
    size_t inpos, inlen, wpos;
    uint32_t bits;
    int nbits, pad, err;        /* pad: made-up bits after the input's end; err 1: data, 2: the sink stopped */
    uint64_t total;
} inf_t;

#define FAST 9                  /* codes up to this long come from a table */
typedef struct { uint16_t count[16], sym[288], fast[1 << FAST]; } huff_t;    /* fast: symbol * 16 + length */

/* at least n (<= 16) bits in s->bits, zeros after the end of the input */
static void need(inf_t *s, int n)
{
    while (s->nbits < n) {
        uint32_t b = 0;
        if (s->inpos == s->inlen) {
            int r = s->pad ? 0 : s->more(s->ctx, s->in, sizeof s->in);
            s->inpos = 0;
            s->inlen = r > 0 ? (size_t)r : 0;
        }
        if (s->inpos < s->inlen) b = s->in[s->inpos++];
        else s->pad += 8;
        s->bits |= b << s->nbits;
        s->nbits += 8;
    }
}

static void drop(inf_t *s, int n)
{
    s->bits >>= n;
    s->nbits -= n;
    if (s->nbits < s->pad && !s->err) s->err = 1;       /* used bits that were not there */
}

static unsigned bits_in(inf_t *s, int n)
{
    need(s, n);
    unsigned v = s->bits & ((1u << n) - 1);
    drop(s, n);
    return s->err ? 0 : v;
}

/* a whole byte, after the rest of the one begun */
static int byte_in(inf_t *s)
{
    if (s->nbits & 7) drop(s, s->nbits & 7);
    return (int)bits_in(s, 8);
}

static void flush_win(inf_t *s)
{
    if (s->wpos && !s->err && s->out(s->ctx, s->win, s->wpos)) s->err = 2;
    s->wpos = 0;
}

static void put(inf_t *s, uint8_t b)
{
    s->win[s->wpos++] = b;
    s->total++;
    if (s->wpos == sizeof s->win) flush_win(s);
}

/* code lengths -> canonical code; -1: more codes than the lengths allow */
static int huff_make(huff_t *h, const uint8_t *len, int n)
{
    uint16_t at[16];
    int left = 1;
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int i = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return -1; }
    at[1] = 0;
    for (int i = 1; i < 15; i++) at[i + 1] = (uint16_t)(at[i] + h->count[i]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[at[len[i]]++] = (uint16_t)i;
    memset(h->fast, 0, sizeof h->fast);
    for (int l = 1, code = 0, k = 0; l <= FAST; l++, code <<= 1)
        for (int c = h->count[l]; c--; code++, k++) {
            unsigned r = 0;                             /* the code comes first bit first */
            for (int b = 0; b < l; b++) r |= ((unsigned)(code >> b) & 1) << (l - 1 - b);
            for (; r < 1u << FAST; r += 1u << l) h->fast[r] = (uint16_t)(h->sym[k] << 4 | l);
        }
    return 0;
}

static int huff_get(inf_t *s, const huff_t *h)
{
    need(s, 15);
    unsigned e = h->fast[s->bits & ((1u << FAST) - 1)];
    if (e) { drop(s, (int)(e & 15)); return (int)(e >> 4); }
    int code = 0, first = 0, idx = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)(s->bits >> (l - 1) & 1);
        int c = h->count[l];
        if (code - c < first) { drop(s, l); return h->sym[idx + code - first]; }
        idx += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    s->err = s->err ? s->err : 1;
    return 0;
}

/* one deflate stream; 0 ok. The input's next byte is the one after it */
static int inflate_run(inf_t *s)
{
    static const uint16_t lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const uint8_t lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const uint16_t dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const uint8_t dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    int last;
    do {
        last = (int)bits_in(s, 1);
        unsigned type = bits_in(s, 2);
        if (s->err) return -1;
        if (type == 0) {
            unsigned n = (unsigned)byte_in(s);
            n |= (unsigned)byte_in(s) << 8;
            unsigned c = (unsigned)byte_in(s);
            c |= (unsigned)byte_in(s) << 8;
            if (s->err || (n ^ c) != 0xffff) { s->err = s->err ? s->err : 1; return -1; }
            while (n-- && !s->err) { uint8_t b = (uint8_t)byte_in(s); if (!s->err) put(s, b); }
            continue;
        }
        if (type == 3) { s->err = 1; return -1; }
        uint8_t len[320];
        huff_t lit, dist;
        if (type == 1) {
            for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            huff_make(&lit, len, 288);
            memset(len, 5, 30);
            huff_make(&dist, len, 30);
        } else {
            int nl = (int)bits_in(s, 5) + 257, nd = (int)bits_in(s, 5) + 1, nc = (int)bits_in(s, 4) + 4, i = 0;
            if (s->err || nl > 286 || nd > 30) { s->err = s->err ? s->err : 1; return -1; }
            memset(len, 0, sizeof len);
            for (; i < nc; i++) len[order[i]] = (uint8_t)bits_in(s, 3);
            if (huff_make(&lit, len, 19)) { s->err = 1; return -1; }
            uint8_t l2[320];
            for (i = 0; i < nl + nd && !s->err;) {
                int sym = huff_get(s, &lit), rep = 1;
                uint8_t v = (uint8_t)sym;
                if (sym == 16) { if (!i) { s->err = 1; break; } v = l2[i - 1]; rep = 3 + (int)bits_in(s, 2); }
                else if (sym == 17) { v = 0; rep = 3 + (int)bits_in(s, 3); }
                else if (sym == 18) { v = 0; rep = 11 + (int)bits_in(s, 7); }
                if (i + rep > nl + nd) { s->err = 1; break; }
                while (rep--) l2[i++] = v;
            }
            if (s->err) return -1;
            if (huff_make(&lit, l2, nl) || huff_make(&dist, l2 + nl, nd)) { s->err = 1; return -1; }
        }
        for (;;) {
            int sym = huff_get(s, &lit);
            if (s->err) return -1;
            if (sym < 256) { put(s, (uint8_t)sym); continue; }
            if (sym == 256) break;
            if ((sym -= 257) >= 29) { s->err = 1; return -1; }
            unsigned n = lbase[sym] + bits_in(s, lext[sym]);
            int d = huff_get(s, &dist);
            if (s->err || d >= 30) { s->err = s->err ? s->err : 1; return -1; }
            unsigned back = dbase[d] + bits_in(s, dext[d]);
            if (s->err || back > s->total) { s->err = s->err ? s->err : 1; return -1; }
            while (n-- && !s->err) put(s, s->win[(s->wpos - back) & (sizeof s->win - 1)]);
        }
    } while (!last && !s->err);
    flush_win(s);
    return s->err ? -1 : 0;
}

/* --------------------------------------------------------------- reading */

typedef struct {
    int fd;
    uint64_t size;
    kvis_tell_t tell;
    void *ctx;
} kf_t;

static int rd(const kf_t *f, uint64_t off, void *buf, size_t n)
{
    if (off > f->size || n > f->size - off) return -1;
    for (size_t got = 0; got < n;) {
        ssize_t r = pread(f->fd, (uint8_t *)buf + got, n - got, (off_t)(off + got));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

typedef int (*hit_t)(const kf_t *f, uint64_t at, void *ctx);

/* every place of pat from off to end, until hit() returns nonzero (returned) */
static int scan(const kf_t *f, uint64_t off, uint64_t end, const uint8_t *pat, size_t pn,
                const char *what, hit_t hit, void *ctx)
{
    uint8_t *buf = malloc(CHUNK);
    uint64_t start = off;
    int rc = 0, told = -1;
    if (!buf) return -1;
    while (!rc && off + pn <= end) {
        size_t n = end - off < CHUNK ? (size_t)(end - off) : CHUNK;
        if (rd(f, off, buf, n)) { rc = -1; break; }
        int pc = (int)((off - start) * 100 / (end - start));
        if (f->tell && pc / 10 != told) { told = pc / 10; f->tell(f->ctx, what, pc); }
        for (uint8_t *p = buf; !rc && (p = memmem(p, n - (size_t)(p - buf), pat, pn)); p++)
            rc = hit(f, off + (uint64_t)(p - buf), ctx);
        if (n < CHUNK) break;
        off += n - (pn - 1);
    }
    free(buf);
    return rc;
}

/* the same in the whole file, the part around mid first */
static int scan_near(const kf_t *f, uint64_t mid, const uint8_t *pat, size_t pn,
                     const char *what, hit_t hit, void *ctx)
{
    uint64_t lo = mid > NEAR ? mid - NEAR : 0, hi = f->size - mid > NEAR ? mid + NEAR : f->size;
    int r = scan(f, lo, hi, pat, pn, what, hit, ctx);
    return r || (!lo && hi == f->size) ? r : scan(f, 0, f->size, pat, pn, what, hit, ctx);
}

/* ------------------------------------------------------------ the tables */

/* Qt's hash of a name in its resources */
static uint32_t name_hash(const uint8_t *u16be, unsigned n)
{
    uint32_t h = 0;
    for (unsigned i = 0; i < n; i++) {
        h = (h << 4) + be16(u16be + 2 * i);
        h ^= (h & 0xf0000000u) >> 23;
        h &= 0x0fffffffu;
    }
    return h;
}

typedef struct {
    uint8_t *names;                 /* a piece of the file with the names table */
    size_t from, to;                /* the table in it */
    uint64_t at;                    /* where in the file "fwfpga" is */
    uint32_t fpga;                  /* the offset of "fwfpga" in the table */
    uint8_t *tree;
    unsigned es, nodes;             /* bytes per node, nodes */
    uint64_t data;                  /* the data table's place in the file */
    uint64_t data_end;              /* after the last file */
    uint32_t *off;                  /* the files' data offsets, rising */
    unsigned noff, anchor;          /* anchor: the file searched for (its length) */
} qres_t;

/* the length of the entry at p if it is one, else 0; room: bytes there */
static size_t entry(const uint8_t *p, size_t room)
{
    if (room < 8) return 0;
    unsigned n = be16(p);
    if (!n || n > 1024 || 6 + 2 * (size_t)n > room) return 0;
    return name_hash(p + 6, n) == be32(p + 2) ? 6 + 2 * (size_t)n : 0;
}

static int names_hit(const kf_t *f, uint64_t at, void *ctx)
{
    qres_t *q = ctx;
    uint64_t lo = at > NAMES_MAX ? at - NAMES_MAX : 0;
    uint64_t hi = f->size - at > NAMES_MAX ? at + NAMES_MAX : f->size;
    size_t len = (size_t)(hi - lo), p = (size_t)(at - lo);
    uint8_t *b = malloc(len);
    if (!b) return -1;
    if (rd(f, lo, b, len)) { free(b); return -1; }
    q->from = q->to = p;
    for (size_t e; (e = entry(b + q->to, len - q->to)); ) q->to += e;
    /* backwards: the length that makes an entry end here */
    for (;;) {
        size_t found = 0;
        for (size_t e = 8; e <= 6 + 2 * 1024 && e <= q->from; e += 2)
            if (be16(b + q->from - e) * 2u + 6 == e && entry(b + q->from - e, e) == e) { found = e; break; }
        if (!found) break;
        q->from -= found;
    }
    q->names = b;
    q->at = at;
    q->fpga = (uint32_t)(p - q->from);
    return 1;
}

/* the name at offset o: lower case ASCII in out; 0: no name there */
static int name_at(const qres_t *q, uint32_t o, char *out, size_t n)
{
    if (o >= q->to - q->from) return 0;
    const uint8_t *p = q->names + q->from + o;
    if (!entry(p, q->to - q->from - o)) return 0;
    unsigned len = be16(p), k = 0;
    for (; k < len && k + 1 < n; k++) {
        unsigned c = be16(p + 6 + 2 * k);
        out[k] = c < 128 && c > 32 && c != '/' ? (char)tolower((int)c) : '_';
    }
    out[k] = 0;
    return 1;
}

static int is_dir(const uint8_t *e) { return (be16(e + 4) & 2) != 0; }

/* the whole tree below the root: every name in the table, every child there;
 * the nodes in use, 0: not a tree of these names */
static unsigned tree_ok(const qres_t *q, const uint8_t *t, unsigned es, unsigned avail)
{
    unsigned end = 1, fpga = 0;
    /* children come after their directory, so one pass reaches all */
    for (unsigned i = 0; i < end; i++) {
        const uint8_t *e = t + (size_t)i * es;
        char nm[8];
        if (i && !name_at(q, be32(e), nm, sizeof nm)) return 0;
        if (is_dir(e)) {
            uint32_t cnt = be32(e + 6), first = be32(e + 10);
            if (cnt > avail || first > avail - cnt || (cnt && first <= i)) return 0;
            if (cnt && first + cnt > end) end = first + cnt;
            if (i && be32(e) == q->fpga) fpga = 1;
        } else if (!i) return 0;
        /* time (format 2 on): 0 or a date after 1970 and before 2243 */
        if (es == 22 && be32(e + 14) > 0x7d8u) return 0;
    }
    return fpga ? end : 0;
}

static int tree_hit(const kf_t *f, uint64_t at, void *ctx)
{
    qres_t *q = ctx;
    uint8_t h[14];
    if (rd(f, at, h, sizeof h)) return 0;
    uint32_t cnt = be32(h + 6);
    if (be32(h + 10) != 1 || !cnt || cnt > NODES_MAX) return 0;
    uint64_t room = f->size - at;
    size_t len = room < NODES_MAX * 22u ? (size_t)room : NODES_MAX * 22u;
    uint8_t *t = malloc(len);
    if (!t) return -1;
    if (rd(f, at, t, len)) { free(t); return -1; }
    for (unsigned es = 14; es <= 22; es += 8) {
        unsigned n = tree_ok(q, t, es, (unsigned)(len / es));
        if (n) { q->tree = t; q->es = es; q->nodes = n; return 1; }
    }
    free(t);
    return 0;
}

static int cmp32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static int data_hit(const kf_t *f, uint64_t at, void *ctx)
{
    qres_t *q = ctx;
    uint8_t l[4];
    if (at < q->off[q->anchor]) return 0;
    uint64_t base = at - q->off[q->anchor];
    for (unsigned i = 0; i + 1 < q->noff; i++)
        if (rd(f, base + q->off[i], l, 4) || be32(l) != q->off[i + 1] - q->off[i] - 4) return 0;
    if (rd(f, base + q->off[q->noff - 1], l, 4)) return 0;
    uint64_t end = base + q->off[q->noff - 1] + 4 + be32(l);
    if (end > f->size) return 0;
    q->data = base;
    q->data_end = end;
    return 1;
}

static void qres_free(qres_t *q) { free(q->names); free(q->tree); free(q->off); }

/* 1: the tables are found, 0: no such resources, -1: cannot read; msg */
static int qres_find(const kf_t *f, qres_t *q, char *msg, size_t n)
{
    static const char dir[] = "fwfpga";
    uint8_t pat[6 + 12];
    memset(q, 0, sizeof *q);
    pat[0] = 0;
    pat[1] = 6;
    for (int i = 0; i < 6; i++) { pat[6 + 2 * i] = 0; pat[7 + 2 * i] = (uint8_t)dir[i]; }
    uint32_t h = name_hash(pat + 6, 6);
    for (int i = 0; i < 4; i++) pat[2 + i] = (uint8_t)(h >> (24 - 8 * i));
    int r = scan(f, 0, f->size, pat, sizeof pat, "looking for Kingst's files", names_hit, q);
    if (r == 0) { snprintf(msg, n, "there are no analyzer files in it"); return 0; }
    static const uint8_t root[6] = { 0, 0, 0, 0, 0, 2 };
    if (r > 0) r = scan_near(f, q->at, root, sizeof root, "reading their list", tree_hit, q);
    if (r == 0) { snprintf(msg, n, "its list of files is not understood (another KingstVIS version?)"); return 0; }
    if (r > 0) {
        q->off = malloc(q->nodes * sizeof *q->off);
        if (!q->off) r = -1;
        for (unsigned i = 0; r > 0 && i < q->nodes; i++)
            if (!is_dir(q->tree + (size_t)i * q->es)) q->off[q->noff++] = be32(q->tree + (size_t)i * q->es + 10);
    }
    if (r > 0) {
        unsigned k = 0;
        uint32_t best = 0;
        qsort(q->off, q->noff, sizeof *q->off, cmp32);
        for (unsigned i = 0; i < q->noff; i++) if (!k || q->off[i] != q->off[k - 1]) q->off[k++] = q->off[i];
        q->noff = k;
        /* the longest file's length is the rarest number to look for */
        for (unsigned i = 0; i + 1 < k; i++) {
            if (q->off[i + 1] - q->off[i] < 4) { best = 0; break; }
            if (q->off[i + 1] - q->off[i] > best) { best = q->off[i + 1] - q->off[i]; q->anchor = i; }
        }
        r = 0;
        if (best > 4 && q->off[0] == 0) {
            uint8_t len[4];
            for (int i = 0; i < 4; i++) len[i] = (uint8_t)((best - 4) >> (24 - 8 * i));
            r = scan_near(f, q->at, len, 4, "finding their bytes", data_hit, q);
        }
        if (r == 0) { snprintf(msg, n, "its files are not where its list says (another KingstVIS version?)"); return 0; }
    }
    if (r < 0) snprintf(msg, n, "cannot read it: %s", errno ? strerror(errno) : "out of memory");
    return r;
}

/* ------------------------------------------------------- one file's bytes */

typedef struct { const kf_t *f; uint64_t at, left; uint8_t *buf; size_t n, max; } piece_t;

static int piece_more(void *ctx, uint8_t *buf, size_t n)
{
    piece_t *p = ctx;
    if (n > p->left) n = (size_t)p->left;
    if (!n || rd(p->f, p->at, buf, n)) return -1;
    p->at += n;
    p->left -= n;
    return (int)n;
}

static int piece_out(void *ctx, const uint8_t *buf, size_t n)
{
    piece_t *p = ctx;
    if (n > p->max - p->n) return 1;
    memcpy(p->buf + p->n, buf, n);
    p->n += n;
    return 0;
}

/* the node's bytes, malloc'd; NULL: msg */
static uint8_t *node_bytes(const kf_t *f, const qres_t *q, const uint8_t *e, size_t *len, char *msg, size_t n)
{
    uint64_t at = q->data + be32(e + 10);
    unsigned flags = be16(e + 4);
    uint8_t h[6];
    if (rd(f, at, h, 4)) { snprintf(msg, n, "cannot read it"); return NULL; }
    uint32_t raw = be32(h);
    at += 4;
    if (flags & ~3u) { snprintf(msg, n, "packed in a way dsomod does not know (flags %u)", flags); return NULL; }
    if (!raw || raw > FILE_MAX || at + raw > q->data_end) { snprintf(msg, n, "%u bytes: too long", (unsigned)raw); return NULL; }
    if (!(flags & 1)) {
        uint8_t *b = malloc(raw);
        if (b && !rd(f, at, b, raw)) { *len = raw; return b; }
        free(b);
        snprintf(msg, n, "cannot read it");
        return NULL;
    }
    /* u32 real length, zlib header, deflate, Adler-32 */
    if (raw < 10 || rd(f, at, h, 6)) { snprintf(msg, n, "damaged"); return NULL; }
    uint32_t want = be32(h);
    if (!want || want > FILE_MAX || (h[4] & 15) != 8 || be16(h + 4) % 31 || (h[5] & 32)) { snprintf(msg, n, "damaged"); return NULL; }
    inf_t *s = malloc(sizeof *s);
    uint8_t *b = malloc(want);
    piece_t p = { f, at + 6, raw - 6, b, 0, want };
    int bad = !s || !b;
    if (!bad) {
        memset(s, 0, offsetof(inf_t, in));
        s->inpos = s->inlen = s->wpos = 0;
        s->bits = 0;
        s->nbits = s->pad = s->err = 0;
        s->total = 0;
        s->more = piece_more;
        s->out = piece_out;
        s->ctx = &p;
        bad = inflate_run(s) != 0 || p.n != want;
        uint32_t sum = 0, a = 1, c = 0;
        for (int i = 0; i < 4 && !bad; i++) sum = sum << 8 | (uint32_t)byte_in(s);
        for (size_t i = 0; i < want && !bad; i++) { a = (a + b[i]) % 65521; c = (c + a) % 65521; }
        if (!bad && (s->err || sum != (c << 16 | a))) bad = 1;
    }
    free(s);
    if (bad) { free(b); snprintf(msg, n, "damaged"); return NULL; }
    *len = want;
    return b;
}

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

/* Intel HEX text -> the bytes from address 0 on, in place; 0 ok */
static int from_hex(uint8_t *b, size_t *len)
{
    uint8_t *img = calloc(1, 65536);
    size_t top = 0, i = 0, n = *len;
    int end = 0;
    if (!img) return -1;
    while (i < n && !end) {
        uint8_t rec[260];
        unsigned k = 0, sum = 0;
        while (i < n && isspace(b[i])) i++;
        if (i == n) break;
        if (b[i++] != ':') goto bad;
        for (; i + 1 < n && hexv(b[i]) >= 0 && hexv(b[i + 1]) >= 0 && k < sizeof rec; i += 2) {
            rec[k] = (uint8_t)(hexv(b[i]) << 4 | hexv(b[i + 1]));
            sum += rec[k++];
        }
        if (k < 5 || k != rec[0] + 5u || (sum & 255)) goto bad;
        unsigned at = be16(rec + 1);
        if (rec[3] == 1) end = 1;
        else if (rec[3] == 0) {
            if (at + rec[0] > 65536) goto bad;
            memcpy(img + at, rec + 4, rec[0]);
            if (at + rec[0] > top) top = at + rec[0];
        } else goto bad;
    }
    if (!end || !top || top > n) goto bad;      /* the text is longer than its bytes */
    memcpy(b, img, top);
    *len = top;
    free(img);
    return 0;
bad:
    free(img);
    return -1;
}

static int save(const char *dir, const char *name, const uint8_t *b, size_t len, char *msg, size_t n)
{
    char to[PATH_MAX], tmp[PATH_MAX];
    snprintf(to, sizeof to, "%s/%s", dir, name);
    snprintf(tmp, sizeof tmp, "%s/.%s.new", dir, name);
    FILE *o = fopen(tmp, "wb");
    int bad = !o || fwrite(b, 1, len, o) != len;
    if (o && fclose(o)) bad = 1;
    if (bad || rename(tmp, to)) { snprintf(msg, n, "cannot write %s: %s", name, strerror(errno)); unlink(tmp); return -1; }
    return 0;
}

/* the program file: the LA1010's files out of it; the firmware last, so that
 * it is there only when all is (la.c looks for it) */
static int from_program(const kf_t *f, const char *outdir, char *msg, size_t n)
{
    qres_t q;
    char why[96];
    int done = 0, fw = 0, r = qres_find(f, &q, msg, n);
    for (unsigned j = 0; r > 0 && j < 2 * q.nodes; j++) {
        unsigned i = j % q.nodes, last = j >= q.nodes;
        const uint8_t *d = q.tree + (size_t)i * q.es;
        if (last && !done) break;
        char dir[16], nm[40], out[96];
        if (!i || !is_dir(d) || !name_at(&q, be32(d), dir, sizeof dir)) continue;
        int usb = last && !strcmp(dir, "fwusb"), fpga = !last && !strcmp(dir, "fwfpga");
        for (uint32_t k = 0; (usb || fpga) && r > 0 && k < be32(d + 6); k++) {
            const uint8_t *e = q.tree + (size_t)(be32(d + 10) + k) * q.es;
            if (is_dir(e) || !name_at(&q, be32(e), nm, sizeof nm)) continue;
            if (usb && !strcmp(nm, "fw01a2")) snprintf(out, sizeof out, "kingst-la-01a2.fw");
            else if (fpga && !strncmp(nm, "la1010", 6)) snprintf(out, sizeof out, "kingst-%s-fpga.bitstream", nm);
            else continue;
            size_t len = 0;
            uint8_t *b = node_bytes(f, &q, e, &len, why, sizeof why);
            if (b && usb && b[0] == ':' && from_hex(b, &len)) { free(b); b = NULL; snprintf(why, sizeof why, "damaged"); }
            if (!b) { snprintf(msg, n, "%s: %s", out, why); r = -1; break; }
            if (save(outdir, out, b, len, msg, n)) r = -1;
            else { done++; fw |= usb; }
            free(b);
        }
    }
    qres_free(&q);
    if (r <= 0) return r;
    if (!fw || done < 2) { snprintf(msg, n, "it has no files for the LA1010 (another KingstVIS version?)"); return -1; }
    return done;
}

/* ------------------------------------------------- the download (.tar.gz) */

typedef struct {
    const kf_t *f;
    uint64_t at;
    FILE *out;
    uint8_t hd[512];
    size_t nhd;
    uint64_t left, pad;             /* of the member being read */
    uint64_t need, room;            /* need: more than the stick has room for */
    int take, found, wrerr, told;
} untar_t;

static int tar_more(void *ctx, uint8_t *buf, size_t n)
{
    untar_t *t = ctx;
    if (n > t->f->size - t->at) n = (size_t)(t->f->size - t->at);
    if (!n || rd(t->f, t->at, buf, n)) return -1;
    t->at += n;
    int pc = (int)(t->at * 100 / t->f->size);
    if (t->f->tell && pc / 5 != t->told) { t->told = pc / 5; t->f->tell(t->f->ctx, "unpacking KingstVIS", pc); }
    return (int)n;
}

static uint64_t octal(const uint8_t *p, int n)
{
    uint64_t v = 0;
    while (n && *p == ' ') p++, n--;
    for (; n && *p >= '0' && *p <= '7'; p++, n--) v = v * 8 + (uint64_t)(*p - '0');
    return v;
}

/* the member "KingstVIS" (in any folder) goes to t->out */
static int tar_out(void *ctx, const uint8_t *b, size_t n)
{
    untar_t *t = ctx;
    while (n) {
        if (t->left || t->pad) {
            size_t k = t->left ? (t->left < n ? (size_t)t->left : n) : (t->pad < n ? (size_t)t->pad : n);
            if (t->left) {
                if (t->take && fwrite(b, 1, k, t->out) != k) { t->wrerr = errno ? errno : EIO; return 1; }
                t->left -= k;
                if (!t->left && t->take) { t->found = 1; return 1; }        /* all that is needed */
            } else t->pad -= k;
            b += k;
            n -= k;
            continue;
        }
        size_t k = 512 - t->nhd < n ? 512 - t->nhd : n;
        memcpy(t->hd + t->nhd, b, k);
        t->nhd += k;
        b += k;
        n -= k;
        if (t->nhd < 512) break;
        t->nhd = 0;
        if (!t->hd[0]) continue;
        if (memcmp(t->hd + 257, "ustar", 5)) return 1;                      /* not a tar */
        char name[101];
        memcpy(name, t->hd, 100);
        name[100] = 0;
        const char *base = strrchr(name, '/');
        base = base ? base + 1 : name;
        t->left = octal(t->hd + 124, 12);
        t->pad = (512 - t->left % 512) % 512;
        t->take = (t->hd[156] == '0' || !t->hd[156]) && t->left > 100000 && t->left < (512u << 20) && !strcasecmp(base, "KingstVIS");
        struct statvfs v;
        if (t->take && !fstatvfs(fileno(t->out), &v) && (t->room = (uint64_t)v.f_bavail * v.f_frsize) < t->left) {
            t->need = t->left;
            return 1;
        }
    }
    return 0;
}

static int untar(const kf_t *f, const char *to, char *msg, size_t n)
{
    untar_t t;
    uint8_t h[10];
    memset(&t, 0, sizeof t);
    t.f = f;
    t.told = -1;
    if (rd(f, 0, h, 10) || h[2] != 8) { snprintf(msg, n, "damaged"); return -1; }
    t.at = 10;
    inf_t *s = calloc(1, sizeof *s);
    if (!s) { snprintf(msg, n, "out of memory"); return -1; }
    s->more = tar_more;
    s->out = tar_out;
    s->ctx = &t;
    if (h[3] & 4) { int k = byte_in(s); k |= byte_in(s) << 8; while (k-- > 0 && !s->err) byte_in(s); }
    for (int bit = 8; bit <= 16; bit *= 2) if (h[3] & bit) while (!s->err && byte_in(s)) { }
    if (h[3] & 2) { byte_in(s); byte_in(s); }
    t.out = fopen(to, "wb");
    if (!t.out) { snprintf(msg, n, "cannot unpack it onto the stick: %s", strerror(errno)); free(s); return -1; }
    inflate_run(s);
    int werr = t.wrerr, err = s->err;
    free(s);
    if (fclose(t.out) && !werr) werr = errno;
    if (t.found && !werr) return 1;
    if (t.need) {
        snprintf(msg, n, "unpacking it needs %u MB free on the stick, there are %u", (unsigned)(t.need / 1000000 + 1), (unsigned)(t.room / 1000000));
        return -1;
    }
    if (werr) snprintf(msg, n, "cannot unpack it onto the stick: %s", strerror(werr));
    else if (err == 1) snprintf(msg, n, "the download is damaged or not complete");
    else { snprintf(msg, n, "there is no program KingstVIS in it (the Linux download has it)"); return 0; }
    return -1;
}

int kvis_extract(const char *file, const char *tmpdir, const char *outdir,
                 kvis_tell_t tell, void *ctx, char *msg, size_t n)
{
    char tmp[PATH_MAX];
    struct stat st;
    uint8_t h[4];
    kf_t f = { .fd = open(file, O_RDONLY), .tell = tell, .ctx = ctx };
    int r;
    errno = 0;
    msg[0] = 0;
    if (f.fd < 0 || fstat(f.fd, &st) || !S_ISREG(st.st_mode)) {
        if (f.fd >= 0) close(f.fd);
        snprintf(msg, n, "cannot open it");
        return -1;
    }
    f.size = (uint64_t)st.st_size;
    if (f.size < 1024 || rd(&f, 0, h, 4)) { close(f.fd); snprintf(msg, n, "too short"); return 0; }
    if (h[0] != 0x1f || h[1] != 0x8b) {
        r = from_program(&f, outdir, msg, n);
        close(f.fd);
        return r;
    }
    snprintf(tmp, sizeof tmp, "%s/dsomod_kvis.tmp", tmpdir);
    r = untar(&f, tmp, msg, n);
    close(f.fd);
    if (r > 0) {
        f.fd = open(tmp, O_RDONLY);
        if (f.fd < 0 || fstat(f.fd, &st)) { snprintf(msg, n, "cannot read it back: %s", strerror(errno)); r = -1; }
        else { f.size = (uint64_t)st.st_size; r = from_program(&f, outdir, msg, n); }
        if (f.fd >= 0) close(f.fd);
    }
    unlink(tmp);
    sync();                         /* the stick is pulled out next */
    return r;
}
