/* jitter.h - where a trace crosses a level near the trigger point, to a
 * fraction of a sample (jitter.c; `dsomod segments jitter`, seg.c). */
#ifndef DSOMOD_JITTER_H
#define DSOMOD_JITTER_H
#include <stddef.h>
#include <stdint.h>

/* the middle of the lowest and highest sample, and their distance (codes) */
int  jit_level(const int8_t *x, size_t n, double *level, int *span);
/* the crossing of level nearest to sample position at, no further than win
 * samples: rising, or falling with fall. *t = sample index + fraction,
 * linear between the two samples around the crossing. 0 found, -1 none */
int  jit_cross(const int8_t *x, size_t n, double level, double at, int fall, double win, double *t);
/* mean, standard deviation (n - 1) and peak to peak of n values */
void jit_stats(const double *v, int n, double *mean, double *sd, double *pp);

#endif
