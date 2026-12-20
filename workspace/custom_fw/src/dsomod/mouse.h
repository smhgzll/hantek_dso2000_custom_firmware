/* mouse.h - the mouse in dsomod's own screens (mouse.c; ptr.h). A screen names
 * its spots while it draws itself: places that do something when they are
 * clicked. A spot named later lies over an earlier one. */
#pragma once
#include "ptr.h"

typedef struct { int16_t x, y, w, h; int32_t id; } mspot_t;
typedef struct mouse {
    int fd;                               /* 0: no pointer */
    ptr_part_t part;
    int n;
    mspot_t s[72];
    int drag;                             /* the spot that was clicked, as long as the button is down */
    long long down_ms;                    /* of the last click */
    int last_id, last_x, last_y;
} mouse_t;

int  mouse_open(mouse_t *m, int x, int y, int w, int h, int flags);   /* ptr.h's PTR_PLOT ...; 0 ok */
void mouse_close(mouse_t *m);
void mouse_clear(mouse_t *m);             /* at the start of a drawing */
void mouse_spot(mouse_t *m, int x, int y, int w, int h, int id);      /* id > 0 */
int  mouse_at(const mouse_t *m, int x, int y);                        /* the spot's id, 0 none */
/* the next event: its spot's id in *id (a PTR_MOVE or PTR_UP belongs to the
 * spot where the button went down), *twice: the second click of a double
 * one. 0: none waits */
int  mouse_read(mouse_t *m, ptr_ev_t *e, int *id, int *twice);

ptr_shm_t *mouse_shm(void);               /* NULL: dsomod usbkeys has not made it */
int  mouse_there(void);                   /* 1: a mouse is plugged in */
void mouse_lock(ptr_shm_t *p);            /* while pixels are written to the LCD */
void mouse_unlock(ptr_shm_t *p);
