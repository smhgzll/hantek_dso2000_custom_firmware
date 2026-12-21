/* pcopy.h - nograb.so: which parts of the wave area have to be copied (pcopy.c) */
#ifndef PCOPY_H
#define PCOPY_H
#ifndef HIDDEN
#define HIDDEN __attribute__((visibility("hidden")))
#endif
void pcopy_start(void) HIDDEN;
void pcopy_frame(const void *plot) HIDDEN;      /* a frame begins (the background hook, every time) */
int  pcopy_back(const void *plot) HIDDEN;       /* the background picture into the frame; 0: not done */
int  pcopy_screen(const void *plot, void *fb, const int *dst, const int *src) HIDDEN;   /* to the LCD; 0: not done */
/* something was drawn into the frame of the plot being drawn (all: anywhere) */
void pcopy_mark(int x, int y, int w, int h) HIDDEN;
void pcopy_mark_all(void) HIDDEN;
void pcopy_mark_panels(const void *plot) HIDDEN;
/* the LCD's wave area is not what was copied last (any thread) */
void pcopy_lost(void) HIDDEN;
/* a sample of a picture of n pixels, one of 8 (k), to see that it changed */
uint32_t pcopy_sample(const uint16_t *p, int n, int k) HIDDEN;
#endif
