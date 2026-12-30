// SPDX-License-Identifier: GPL-2.0-or-later
/* psetup.h - is a file of phoenix's setups whole? (psafe.c, tests/safety)
 *
 * Save > Setup, last.pho and the setups phoenix puts aside for Auto Scale and
 * the calibration are one file each: for every file of etc/aslf
 *   u32 length of the name with its 0, name, u32 size, data.
 * A *.set ends with the CRC-16 (0x1021, start 0) of what is before it.
 */
#ifndef DSOMOD_PSETUP_H
#define DSOMOD_PSETUP_H
#include <stdint.h>
#include <string.h>

#define PSETUP_FILES 48                 /* phoenix has 14 */
#define PSETUP_MAX   (128u << 10)       /* the largest file taken; phoenix's have 2 KB */

typedef struct { const char *name; const uint8_t *data; uint32_t size; } psetup_file_t;

static inline uint16_t psetup_crc(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1;
    }
    return (uint16_t)c;
}

static inline uint32_t psetup_u32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* the files in it, or 0: damaged (*why: in what way) */
static inline int psetup_read(const uint8_t *b, uint32_t n, psetup_file_t *f, const char **why)
{
    int k = 0;
    uint32_t p = 0;
    *why = "is empty";
    while (p < n) {
        *why = "ends too early";
        if (n - p < 4) return 0;
        uint32_t len = psetup_u32(b + p);
        p += 4;
        *why = "holds no setups";
        if (len < 2 || len > 64 || k == PSETUP_FILES) return 0;
        *why = "ends too early";
        if (n - p < len) return 0;
        const char *name = (const char *)b + p;
        *why = "holds no setups";
        if (name[len - 1] || strlen(name) != len - 1 || name[0] == '.') return 0;
        for (const char *c = name; *c; c++) if (*c <= ' ' || *c > '~' || *c == '/') return 0;
        p += len;
        *why = "ends too early";
        if (n - p < 4) return 0;
        uint32_t size = psetup_u32(b + p);
        p += 4;
        if (n - p < size) return 0;
        if (len > 5 && !strcmp(name + len - 5, ".set")) {
            *why = "is damaged";
            if (size < 2 || psetup_crc(b + p, size - 2) != (b[p + size - 2] | b[p + size - 1] << 8)) return 0;
        }
        f[k].name = name; f[k].data = b + p; f[k].size = size;
        k++;
        p += size;
    }
    return k;
}
#endif
