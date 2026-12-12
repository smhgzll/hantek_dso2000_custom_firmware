/* pdraw.h - nograb.so: anti-aliased drawing on libanolis's 32-bit
 * pictures (0xAARRGGBB, framebuffer order), for the presentation layer
 * (pui.c). Fixed point only (no FPU on the scope). */
#pragma once
#include <stdint.h>

#ifndef HIDDEN
#define HIDDEN __attribute__((visibility("hidden")))
#endif

/* a picture and the box drawing stays in (x0 <= x < x1, y0 <= y < y1) */
typedef struct {
    uint32_t *px;
    int stride;
    int x0, y0, x1, y1;
} surf_t;

/* colours are 0xRRGGBB in framebuffer order; alpha 0..256 */
HIDDEN uint32_t pd_mix(uint32_t a, uint32_t b, unsigned t);
HIDDEN void pd_rrect(const surf_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha);
HIDDEN void pd_rrect_line(const surf_t *s, int x, int y, int w, int h, int r, uint32_t c, unsigned alpha);
/* a polyline, points in 1/16 pixel from (ox, oy), width in 1/16 pixel */
HIDDEN void pd_poly(const surf_t *s, const int16_t *pts, int n, int ox, int oy, int width_q4, uint32_t c, unsigned alpha);
/* text with dfonts.h's face (DFACE_*): returns its width, -1 if the face
 * lacks a character; pd_text_w only measures */
HIDDEN int pd_text(const surf_t *s, int face, const char *t, int x, int base, uint32_t c);
HIDDEN int pd_text_w(int face, const char *t);
/* ptheme.c: dsomod's logo, about 100 x 16, in the theme's colours; 0: the
 * theme keeps phoenix's own */
HIDDEN int theme_logo(const surf_t *s, int x, int y);
