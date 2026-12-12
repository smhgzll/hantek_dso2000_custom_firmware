/* brand.h - dsomod's mark and wordmark on dsomod's own screens (brand.c,
 * docs/BRAND.md) */
#pragma once
#include "dsomod.h"

/* the mark and the wordmark at their place on the 800 x 480 splash (centred
 * on a larger screen), in the active theme's colours, blended over what is
 * there (splash.c draws the background first). -1: the screen is too small
 * (nothing drawn). */
int brand_splash_art(fb_t *fb);

/* the small mark (BRAND_MARK_SMALL_PX square: tile and trace, no
 * graticule or glow) with its corner at x, y, blended over what is there,
 * in the active theme's colours; returns its size. For title bars. */
#define BRAND_MARK_SMALL_PX 28
int brand_mark_small(fb_t *fb, int x, int y);

/* where the art sits on the 800 x 480 screen: the wordmark's left edge and
 * width, the baseline for a line of text under it, the mark's top and size */
void brand_art_geometry(int *word_x, int *word_w, int *tag_base, int *mark_y, int *mark_size);
