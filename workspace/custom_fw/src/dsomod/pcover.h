/* pcover.h - nograb.so: what covers the wave area in this frame (pcover.c) */
#ifndef PCOVER_H
#define PCOVER_H
#ifndef HIDDEN
#define HIDDEN __attribute__((visibility("hidden")))
#endif

enum { COVER_NONE,
       COVER_GRAPH,                 /* a Bode plot or the curve tracer: all but a margin */
       COVER_ALL };                 /* the spectrum screen */

void pcover_start(void) HIDDEN;
int  pcover_frame(const void *plot) HIDDEN;   /* once a frame, before anything is drawn */
int  pcover_hidden(void) HIDDEN;               /* the last answer, for other threads */
int  pcover(const void *plot) HIDDEN;         /* the same answer, for the hooks after it */
void pcover_spoil(const void *plot) HIDDEN;   /* phoenix writes into this covered frame all the same */
int  pcover_spoilt(const void *plot) HIDDEN;
#endif
