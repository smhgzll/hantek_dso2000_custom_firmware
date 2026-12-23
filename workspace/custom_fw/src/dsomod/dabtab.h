/* dabtab.h - DAB, transmission mode I (EN 300 401, 14.3.2 and 14.6.1): the
 * phase reference symbol in quarter turns by carrier (& 2047; 4: none), and
 * the carriers in the order of the bits. For the decoder (dab.c), and for the
 * made-up transmitter of the tests and the emulator (tests/dab/dabgen.h). */
#pragma once
#include <stdint.h>

static inline void dab_tab(int16_t *car, uint8_t *ref)
{
    static const uint8_t H[4][16] = { { 0, 2, 0, 0, 0, 0, 1, 1, 2, 0, 0, 0, 2, 2, 1, 1 }, { 0, 3, 2, 3, 0, 1, 3, 0, 2, 1, 2, 3, 2, 3, 3, 0 },
                                      { 0, 0, 0, 2, 0, 2, 1, 3, 2, 2, 0, 2, 2, 0, 1, 3 }, { 0, 1, 2, 1, 0, 3, 3, 2, 2, 3, 2, 1, 2, 1, 3, 2 } };
    /* 32 carriers each from -768 on, then from 1 on: which row, and what is added */
    static const uint8_t R[48][2] = {
        { 0, 1 }, { 1, 2 }, { 2, 0 }, { 3, 1 }, { 0, 3 }, { 1, 2 }, { 2, 2 }, { 3, 3 }, { 0, 2 }, { 1, 1 }, { 2, 2 }, { 3, 3 }, { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 3 },
        { 0, 2 }, { 1, 2 }, { 2, 2 }, { 3, 1 }, { 0, 1 }, { 1, 3 }, { 2, 1 }, { 3, 2 },
        { 0, 3 }, { 3, 1 }, { 2, 1 }, { 1, 1 }, { 0, 2 }, { 3, 2 }, { 2, 1 }, { 1, 0 }, { 0, 2 }, { 3, 2 }, { 2, 3 }, { 1, 3 }, { 0, 0 }, { 3, 2 }, { 2, 1 }, { 1, 3 },
        { 0, 3 }, { 3, 3 }, { 2, 3 }, { 1, 0 }, { 0, 3 }, { 3, 0 }, { 2, 1 }, { 1, 1 } };
    for (int i = 0; i < 2048; i++) ref[i] = 4;
    for (int i = 0; i < 48; i++)
        for (int j = 0; j < 32; j++) ref[((i < 24 ? i * 32 - 768 : (i - 24) * 32 + 1) + j) & (2048 - 1)] = (H[R[i][0]][j & 15] + R[i][1]) & 3;
    int p = 0, n = 0;
    for (int i = 0; i < 2048; i++) {
        if (p >= 256 && p <= 1792 && p != 1024) car[n++] = (int16_t)(p - 1024);
        p = (13 * p + 511) & (2048 - 1);
    }
}
