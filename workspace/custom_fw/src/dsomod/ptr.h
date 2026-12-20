/* ptr.h - the mouse pointer on the LCD (docs/USB_INPUT.md, "Mouse").
 *
 * dsomod usbkeys reads the mice and draws the pointer straight into the
 * framebuffer (ptrd.c). So it moves smoothly over everything, also over
 * phoenix and while a program is busy. What paints the LCD shares this
 * memory with it: dsomod's own screens (fb.c) and nograb.so inside phoenix
 * (pptr.c). They take the lock while they write pixels, and put the pointer
 * on top again before they let go (ptr_over).
 *
 * Who gets the clicks: a program that connects to PTR_SOCK says which part of
 * the LCD is its own and is sent what happens there (ptr_ev_t); the newest
 * one first. Where nobody is, the click presses the key of the front panel
 * that belongs to the place (ptrd.c: phoenix's side menu, the boxes).
 */
#pragma once
#include <stdint.h>

#ifndef PTR_DIR                      /* (a test has its own) */
#define PTR_DIR   "/tmp/dsomod-usbkeys"
#define PTR_FB    "/dev/fb0"
#endif
#define PTR_SHM   PTR_DIR "/ptr.shm"
#define PTR_SOCK  PTR_DIR "/ptr"
#define PTR_MAGIC 0x34525450u        /* "PTR4" */
#define PTR_W     13
#define PTR_H     20
#define PTR_WINS  8
#define PTR_ROW   25                 /* a list of phoenix's: the height of a line; the first one is empty */

typedef struct {
    uint32_t magic, size;
    volatile int32_t lock;           /* the process that is at the pixels; 0: nobody */
    /* ptrd.c */
    volatile int32_t on;             /* the pointer is on the LCD, its tip at x, y */
    volatile int32_t x, y;
    volatile int32_t mice;           /* so many are plugged in */
    int32_t pid;                     /* of dsomod usbkeys */
    int32_t w, h, bytes, stride;     /* the framebuffer: pixels, bytes a pixel and a line */
    uint32_t col[2];                 /* pixel values: the outline, the inside */
    uint32_t under[PTR_W * PTR_H];   /* what the LCD shows without it */
    /* pptr.c, phoenix's UI thread */
    volatile int32_t plot[4];        /* the wave area on the LCD: x, y, w, h; w 0: not known */
    volatile int32_t nwin;           /* phoenix's windows, the topmost one last */
    volatile int32_t win[PTR_WINS][4];
    volatile int32_t cards;          /* phoenix is drawn with a theme's cards: the boxes have other places */
    volatile int32_t rows;           /* the topmost window is the list of a menu item, with so many values; 0: it is not */
    volatile int32_t pick;           /* ptrd.c: the value that was clicked, from 1 (plist.c takes it); 0: none */
} ptr_shm_t;

/* 0 nothing, 1 outline, 2 inside */
static inline int ptr_shape(int x, int y)
{
    static const char S[PTR_H][PTR_W + 1] = {
        "X            ", "XX           ", "XoX          ", "XooX         ", "XoooX        ",
        "XooooX       ", "XoooooX      ", "XooooooX     ", "XoooooooX    ", "XooooooooX   ",
        "XoooooooooX  ", "XooooooooooX ", "XoooooooooooX", "XoooooooXXXXX", "XoooXooX     ",
        "XooX XooX    ", "XoX  XooX    ", "XX    XooX   ", "X     XooX   ", "       XX    " };
    char c = S[y][x];
    return c == 'X' ? 1 : c == 'o' ? 2 : 0;
}

static inline uint32_t ptr_get(const uint8_t *p, int bytes)
{
    return bytes == 2 ? *(const uint16_t *)(const void *)p : bytes == 4 ? *(const uint32_t *)(const void *)p
         : (uint32_t)(p[0] | p[1] << 8 | p[2] << 16);
}
static inline void ptr_put(uint8_t *p, int bytes, uint32_t v)
{
    if (bytes == 2) *(uint16_t *)(void *)p = (uint16_t)v;
    else if (bytes == 4) *(uint32_t *)(void *)p = v;
    else { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); }
}

/* the lines y0 .. y1 - 1 of the framebuffer were written: what is new there
 * lies under the pointer now. A pixel that still has the pointer's colour was
 * not written */
static inline void ptr_over(ptr_shm_t *p, uint8_t *fb, int y0, int y1)
{
    if (!p->on) return;
    int px = p->x, py = p->y, b = p->bytes;
    for (int j = 0; j < PTR_H; j++) {
        int y = py + j;
        if (y < y0 || y >= y1 || y < 0 || y >= p->h) continue;
        for (int i = 0; i < PTR_W; i++) {
            int k = ptr_shape(i, j), x = px + i;
            if (!k || x < 0 || x >= p->w) continue;
            uint8_t *d = fb + (long)y * p->stride + x * b;
            uint32_t v = ptr_get(d, b);
            if (v == p->col[k - 1]) continue;
            p->under[j * PTR_W + i] = v;
            ptr_put(d, b, p->col[k - 1]);
        }
    }
}

/* to a client: what happened in its part of the LCD */
enum { PTR_DOWN = 1, PTR_UP, PTR_MOVE,       /* PTR_MOVE: only while a button that went down there is held */
       PTR_WHEEL };
enum { PTR_LEFT = 1, PTR_RIGHT = 2, PTR_MID = 4 };
typedef struct {
    uint8_t type, btn;                       /* PTR_DOWN, PTR_UP: the button; PTR_MOVE: those that are down */
    int8_t wheel, hwheel;                    /* steps: wheel < 0 towards you, hwheel > 0 to the right */
    int16_t x, y;                            /* from the part's corner; a drag can leave the part */
} ptr_ev_t;

/* from a client, when it connects and whenever that changes */
enum { PTR_PLOT = 1,                         /* phoenix's wave area, where no menu is over it (x .. h not used) */
       PTR_NORIGHT = 2 };                    /* the right button stays the Menu key */
typedef struct { int16_t x, y, w, h; uint16_t flags, pad; } ptr_part_t;
