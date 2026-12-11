/* resp.h - the arithmetic of `dsomod cal resp` (calcheck.c): the points of a
 * frequency response, kept apart from the scope so that a host test can
 * check it (tests/cal/resp_test.c). */
#ifndef DSOMOD_RESP_H
#define DSOMOD_RESP_H

#define RESP_MAX 64                      /* points; a spectrum profile holds 64 */

typedef struct {
    double f;                            /* Hz */
    double vpp;                          /* V, at the probe tip */
    double db;                           /* against the reference */
    double spread_db;                    /* largest - smallest of the reads */
    int clipped;
} resp_pt_t;

/* sorts by frequency */
void resp_sort(resp_pt_t *p, int n);

/* the index of a point within tol (relative: 0.01 = 1 %) of f, or -1 */
int resp_near(const resp_pt_t *p, int n, double f, double tol);

/* the smallest of the n steps (V/div, rising) on which vpp is at most hi
 * divisions high, or -1 */
int resp_step(double vpp, const double *steps, int n, double hi);

/* points sorted by frequency: the frequency, going up from the first
 * point, at which the gain first falls drop_db below the first point's,
 * interpolated in log f; 0 if it never does */
double resp_cross(const resp_pt_t *p, int n, double drop_db);

/* 20 log10 (vpp / ref) for every point; ref <= 0: the lowest frequency's
 * vpp (points sorted by frequency) */
void resp_gain(resp_pt_t *p, int n, double ref);

#endif
