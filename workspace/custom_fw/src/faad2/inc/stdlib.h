#pragma once
#include <stddef.h>
void *malloc(size_t n); void *calloc(size_t n, size_t m); void free(void *p); int abs(int v);
void qsort(void *a, size_t n, size_t w, int (*less)(const void *, const void *));
#define labs(v) __builtin_labs(v)
