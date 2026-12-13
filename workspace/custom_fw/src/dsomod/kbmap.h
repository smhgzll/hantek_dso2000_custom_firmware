/* kbmap.h - USB keyboard events to what a terminal sends (kbmap.c) */
#pragma once
#include <stdint.h>

typedef struct {
    int layout;                      /* index into kb_layout_id() */
    unsigned mod;                    /* modifier keys that are down, KM_* */
    int caps, num;                   /* locks */
    uint8_t down[32];                /* keys whose press was seen */
} kbmap_t;
enum { KM_LCTRL = 1, KM_RCTRL = 2, KM_LSHIFT = 4, KM_RSHIFT = 8, KM_LALT = 16, KM_RALT = 32 };

/* kb_key: what a key means here instead of bytes for the program */
enum { KB_NONE, KB_BACK, KB_FORWARD, KB_LAYOUT, KB_CLOSE };
#define KB_OUT 16                    /* bytes kb_key may write */

extern const int kb_layouts;
const char *kb_layout_id(int i);     /* "us", "tr", ...; NULL after the last */
const char *kb_layout_name(int i);
int  kb_layout_find(const char *id); /* -1: not known */
void kb_init(kbmap_t *k, int layout);
/* one EV_KEY event (value 0 up, 1 down, 2 repeat): the bytes for the program
 * in out, their number returned; *act: KB_*. appkeys: the program asked for
 * the cursor keys' "application" codes (vt_t.appkeys) */
int  kb_key(kbmap_t *k, int code, int value, int appkeys, char out[KB_OUT], int *act);
