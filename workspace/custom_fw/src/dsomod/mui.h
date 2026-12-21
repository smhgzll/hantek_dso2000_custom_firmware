/* mui.h - what the screens on the whole LCD share (meter_ui.c has it; the
 * receiver's sdr_ui.c uses it too): the theme's colours, cards, texts, large
 * figures, the soft keys with their lists. Only drawing, on the back buffer
 * of mui_fb(). The short names below are for the files that draw. */
#pragma once
#include "ui.h"
#include "mouse.h"

#define MX 667                           /* the soft keys' column */
#define CX 12                            /* the content: left edge, width */
#define CW 643

#define MENU_ITEMS 5
#define MENU_LIST 13
typedef struct {
    char title[20], page[8];
    struct { char label[20], value[20]; int on, action; } it[MENU_ITEMS];
    int sel;                                                 /* its list is open, -1: none */
    int nlist, cur;
    char list[MENU_LIST][20];
} menu_t;

int  mui_open(void);                                         /* 0 ok */
void mui_close(void);
fb_t *mui_fb(void);
void mui_status(const char *text);                           /* a line in the middle: starting, closing */

const uitheme_t *mui_theme(void);                            /* of this drawing; read again with mui_begin() */
void mui_begin(void);
uint32_t mui_k(int k);                                       /* TC_* */
uint32_t mui_card_bg(void);
uint32_t mui_ink(int k);                                     /* TC_*, readable on a card */
uint32_t mui_dim(void);
void mui_background(int y, int h);
void mui_card(int x, int y, int w, int h);
int  mui_text(int face, int x, int base, const char *s, uint32_t c);
void mui_text_r(int face, int xr, int base, const char *s, uint32_t c);
void mui_text_c(int face, int xm, int base, const char *s, uint32_t c);
int  mui_text_wrap(int face, int x, int base, int w, int dy, int lines, const char *s, uint32_t c);
int  mui_pill(int x, int y, const char *s, uint32_t bg, int right);      /* returns its width */
void mui_menu(const menu_t *m);
int  mui_list_box(const menu_t *m, int *x, int *y, int *w, int *h);     /* the open list (its shadow: 5 pixels more); 0: none is open */
enum { BIG, MID, SML };                                      /* the large figures: 68, 34, 22 pixels */
int  mui_mwidth(int face, const char *s);
int  mui_mtext(int face, int x, int base, const char *s, uint32_t c);
/* the soft keys' and the open list's places: id + 1 .. 5 the keys, id + 10
 * the page, 11 beside the list, 30 .. its entries */
enum { MS_KEY = 1, MS_PAGE = 10, MS_OUT, MS_PUSH, MS_MENU, MS_PLOT, MS_RES = 20, MS_LIST = 30, MS_CARD = 50, MS_CAL = 60 };
void mui_menu_spots(mouse_t *m, const menu_t *q);

#ifdef MUI_SHORT
#define g_fb       (*mui_fb())
#define T          mui_theme()
#define K          mui_k
#define card_bg    mui_card_bg
#define ink        mui_ink
#define dim        mui_dim
#define background mui_background
#define card       mui_card
#define text       mui_text
#define text_r     mui_text_r
#define text_c     mui_text_c
#define text_wrap  mui_text_wrap
#define pill       mui_pill
#define menu       mui_menu
#define mwidth     mui_mwidth
#define mtext      mui_mtext
#endif
