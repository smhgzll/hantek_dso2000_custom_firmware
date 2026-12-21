/* mjpeg.h - pictures of a USB camera (Motion-JPEG) into pixels: a baseline
 * JPEG decoder for a slow processor without floating point (mjpeg.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* where the pixels go, and which of them */
typedef struct {
    void *px;                /* the window's top left pixel */
    int stride;              /* bytes from one line to the next */
    int bpp;                 /* 16 (RGB565, dithered) or 32 (XRGB) */
    int swap;                /* 1: red and blue change places */
    int w, h;                /* the window */
    int x0, y0;              /* the picture's pixel (counted after step) in its top left corner; may be < 0 */
    int step;                /* 1; 2, 4: every 2nd, 4th pixel */
    int zoom;                /* 1; 2, 4: each pixel this large */
    int turn;                /* 1: half a turn (around the window's middle) */
    int bright, contrast, color;     /* -50 .. 50; 0: as the camera sent it. In the tables: nothing extra per pixel */
} mj_view_t;

typedef struct {
    int w, h;                /* the picture */
    int mcus, good;          /* blocks in it, blocks before the first error */
    int left;                /* bytes of the scan that were not used */
} mj_info_t;

/* the size only; 0 ok */
int mj_size(const uint8_t *d, size_t n, int *w, int *h);
/* 0 the whole picture, 1 it breaks off (info->good), -1 not a baseline JPEG */
int mj_decode(const uint8_t *d, size_t n, const mj_view_t *v, mj_info_t *info);
/* the tables that a camera may leave out ("AVI1"): their bytes, a DHT segment;
 * *at: where to put them into d, 0 when it has its own */
const uint8_t *mj_tables(const uint8_t *d, size_t n, size_t *len, size_t *at);
