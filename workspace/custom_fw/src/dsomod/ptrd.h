/* ptrd.h - the mouse pointer's side in dsomod usbkeys (ptrd.c) */
#pragma once
#include <poll.h>
#include "ptr.h"

#define PTRD_FDS 5
void ptrd_init(int debug, void (*press)(int code, int value), void (*step)(int code));   /* a panel key; one detent of a knob */
void ptrd_mice(int n);                         /* so many mice are plugged in now */
void ptrd_move(int dx, int dy);                /* counts of a mouse */
void ptrd_place(int x, int y);                 /* a tablet or a touch screen: 0 .. 65535 */
void ptrd_button(int btn, int down);           /* PTR_LEFT ... */
void ptrd_wheel(int wheel, int hwheel);
void ptrd_sync(void);                          /* the report is complete: draw, tell */
int  ptrd_screen(void);                        /* 1: one of dsomod's own screens has the LCD, not phoenix */
int  ptrd_polls(struct pollfd *pf);            /* adds what it waits for, returns how many */
void ptrd_polled(const struct pollfd *pf, int n);
int  ptrd_timeout(void);                       /* ms until ptrd_tick() has something to do, -1: nothing */
void ptrd_tick(void);
