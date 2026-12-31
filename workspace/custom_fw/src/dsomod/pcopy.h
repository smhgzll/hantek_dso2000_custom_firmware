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
/* A light frame: only the traces are new, and they have a layer of their own
 * (phwl.c). The background, the texts and the boxes stay as they are in the frame. */
int  pcopy_light(void) HIDDEN;                  /* this frame is one */
void pcopy_whole(const void *plot) HIDDEN;      /* no: the traces go into the frame after all */
void pcopy_mark_traces(void) HIDDEN;            /* dsomod's traces are drawn all over the frame */
int  pcopy_fft(void) HIDDEN;                    /* the FFT's view: 1 before the channels' traces, 2 before Math's; 0: the other one */
void pcopy_fft_keep(void) HIDDEN;               /* before the first trace: the frame is the FFT view's background */
void pcopy_fft_next(void) HIDDEN;               /* traces are drawn */
void pcopy_fft_grid(void) HIDDEN;               /* its graticule and labels go into the frame now */
void pcopy_same_view(const void *plot) HIDDEN;  /* a light frame needs what the last whole one of this view left */
void pcopy_fore(int on) HIDDEN;                 /* from here on, or up to here, it is the foreground that draws */
int  pcopy_light_ms(void) HIDDEN;               /* the usual time between two whole frames while there are light ones; 0: none now */
/* the LCD's wave area is not what was copied last (any thread) */
void pcopy_lost(void) HIDDEN;
/* a sample of a picture of n pixels, one of 8 (k), to see that it changed */
uint32_t pcopy_sample(const uint16_t *p, int n, int k) HIDDEN;
#endif
