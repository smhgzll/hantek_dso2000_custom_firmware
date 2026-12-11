/* resp.c - the arithmetic of `dsomod cal resp` (resp.h, calcheck.c) */
#include "resp.h"
#include <math.h>
#include <stddef.h>

void resp_sort(resp_pt_t *p, int n)
{
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && p[j].f < p[j - 1].f; j--) {
            resp_pt_t t = p[j];
            p[j] = p[j - 1];
            p[j - 1] = t;
        }
}

int resp_near(const resp_pt_t *p, int n, double f, double tol)
{
    for (int i = 0; i < n; i++)
        if (fabs(p[i].f - f) <= tol * p[i].f) return i;
    return -1;
}

int resp_step(double vpp, const double *steps, int n, double hi)
{
    for (int i = 0; i < n; i++)
        if (vpp / steps[i] <= hi) return i;
    return -1;
}

double resp_cross(const resp_pt_t *p, int n, double drop_db)
{
    if (n < 2) return 0;
    double lim = p[0].db - drop_db;
    for (int i = 1; i < n; i++) {
        if (p[i].db >= lim) continue;
        double a = p[i - 1].db, b = p[i].db;
        double t = a > b ? (a - lim) / (a - b) : 0;
        double la = log(p[i - 1].f), lb = log(p[i].f);
        return exp(la + t * (lb - la));
    }
    return 0;
}

void resp_gain(resp_pt_t *p, int n, double ref)
{
    if (n <= 0) return;
    if (ref <= 0) ref = p[0].vpp;
    for (int i = 0; i < n; i++)
        p[i].db = ref > 0 && p[i].vpp > 0 ? 20 * log10(p[i].vpp / ref) : -INFINITY;
}
