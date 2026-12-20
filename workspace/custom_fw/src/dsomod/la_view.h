/* la_view.h - looking through a long logic capture without reading all of it
 * each time (la_view.c): a summary of the samples, where something changes,
 * and the decoded bytes of any part of it */
#pragma once
#include "dsomod.h"

#define LAV_BLOCK 256

/* hi[k]: what was 1, lo[k]: what was 0 in samples k * LAV_BLOCK - 1 ..
 * (k + 1) * LAV_BLOCK - 1. Both: the channel changed in this block (the
 * sample before it counts, so that no edge falls between two) */
typedef struct lav_sum { uint32_t nb; uint8_t *hi, *lo; } lav_sum_t;

int  lav_sum_make(lav_sum_t *s, const uint8_t *b, uint32_t n);    /* 0 ok, -1 no memory */
void lav_sum_free(lav_sum_t *s);
uint32_t lav_sum_bytes(uint32_t n);
/* which channels were 1 (*hi) and 0 (*lo) in the samples a .. e - 1 */
void lav_levels(const lav_sum_t *s, const uint8_t *b, uint32_t a, uint32_t e, uint8_t *hi, uint8_t *lo);
/* the first sample >= from that differs from the one before it on one of the
 * channels in mask; the last one < before; -1 none */
long lav_next(const lav_sum_t *s, const uint8_t *b, uint32_t n, uint32_t from, uint8_t mask);
long lav_prev(const lav_sum_t *s, const uint8_t *b, uint32_t n, uint32_t before, uint8_t mask);

/* The decoded items of a whole capture are too many to keep (a 10M capture of
 * a busy bus has some 100,000). Kept is where the decoder stood before every
 * LAV_STEP-th item; the ones in view are decoded again from there. */
#define LAV_STEP 512
typedef struct { la_dst_t st; uint32_t s, e; } lav_cp_t;          /* s, e: first and last sample of its items */
typedef struct {
    lav_cp_t *cp;
    uint32_t n, room;
    uint32_t total;                      /* items in the whole capture */
} lav_dec_t;
/* tell: called now and then with the sample reached, non-zero stops; returns
 * 0, 1 stopped (what was found so far stays), -1 refused (err) */
int  lav_decode(lav_dec_t *d, const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, uint32_t rate, const lav_sum_t *s,
                int (*tell)(void *ctx, uint32_t at), void *ctx, char *err, size_t el);
void lav_dec_free(lav_dec_t *d);
/* the items that reach into samples a .. e, at most max; *more: there are
 * more. Returns how many */
int  lav_items(const lav_dec_t *d, const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, uint32_t rate, const lav_sum_t *s,
               uint32_t a, uint32_t e, la_ann_t *out, int max, int *more);
uint8_t lav_dec_mask(const la_dec_cfg_t *c);                      /* the decoder's channels; 0: off */
