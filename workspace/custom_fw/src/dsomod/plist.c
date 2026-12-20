/* plist.c - a list to choose from, in place of "press for the next value"
 * (nograb.so).
 *
 * phoenix has two kinds of side menu items with several values. "radio"
 * (Coupling, Probe) opens a list beside the menu; "choose_button" steps to
 * the next value at every press, which phoenix uses for Off/On. dsomod's
 * choice items are choose_buttons with up to 16 values, and each step runs a
 * command: ten presses and ten commands to reach the tenth theme.
 *
 * Here a choose_button with three values or more (dsomod's, and phoenix's own
 * Language) opens phoenix's list as well:
 *   its F key          opens the list; again: one value down, from the last to the first
 *   V0 knob            moves the mark
 *   V0 knob pressed    takes the marked value and closes the list
 *   any other key      closes the list, nothing changes
 * phoenix closes an open list 3 s after the last key, which is short for
 * twelve themes: these lists stay for 10 s (plist_holds). phoenix's own ones
 * close as before.
 * In phoenix's own lists the value changes while the knob turns. Here it must
 * not: a value can be a theme (phoenix starts again) or a generator sweep.
 * Items with two values stay as they are: the second press switches.
 *
 * With a mouse (pptr.c) a value can be clicked, in phoenix's lists too: the
 * next step of the knob goes to the clicked value, wherever the mark was, and
 * a press of the knob follows it. dsomod usbkeys sends both.
 *
 * How: libanolis gives every choose_button the event and paint functions
 * on_event_menu_item_choose_button() and on_paint_menu_item_choose_button()
 * through its GOT, so the functions below take their place. The list itself is
 * opened by libanolis's on_event_menu_item_radio(), which needs the item's
 * place on the screen; only a radio's paint function notes that, so ours does it
 * too. The menu and item fields used are those of phoenix 20250418's libanolis;
 * the functions that were read for them are checked first (FNV-1a), and with
 * any other libanolis every item steps as before.
 */
#include <stdint.h>
#include <stddef.h>
#include <sys/time.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

int pptr_pick(void) HIDDEN;               /* pptr.c: the value that was clicked, from 0; -1 none */

/* a menu item */
#define IT_TYPE(it)       (*(int *)((char *)(it) + 0x18))
#define TYPE_RADIO        4
#define IT_STATUS(it)     (*(int *)((char *)(it) + 0x1c))           /* 3: greyed out */
#define IT_RECT(it)       ((int *)((char *)(it) + 0x4c))            /* x, y, width, height */
#define IT_NUNITS(it)     (*(int16_t *)((char *)(it) + 0x60))
#define IT_UNIT(it)       (*(int16_t *)((char *)(it) + 0x62))       /* the value shown */
#define IT_UNIT_OFF(it,u) (*(int *)((char *)(it) + 0x8a8 + 4 * (u)) == 1)
/* the menu window's data */
#define MN_ACTIVE(m)      (*(void **)((char *)(m) + 0x54))
#define MN_LIST(m)        (*(void **)((char *)(m) + 0x68))          /* the open list, or NULL */
#define MN_SELECTED(m)    (*(sel_t *)((char *)(m) + 0x80))          /* on_options_item_selected */
#define ROW_UNIT(r)       (*(int *)((char *)(r) + 8))               /* -1: the list's head */

#define HOLD_S         10              /* an untouched list stays this long */
#define MAX_LIST_UNITS 16              /* as many as an item can hold */
#define EV_KEY_DOWN    2
#define K_F1           0xffbe
#define K_F5           0xffc2
#define K_PUSH         0xff0d
#define K_UP           0xff52
#define K_DOWN         0xff54

typedef int   (*item_fn)(void *win, void *item, int *ev);
typedef int   (*sel_t)(void *activity, void *item);

static struct {
    item_fn choose, paint, radio;
    void *(*priv)(void *);
    int   (*total)(void *);
    int   (*selected)(void *);
    void *(*row)(void *, int);
    void  (*select)(void *, int);
    void *(*view)(void *);
    int   (*event)(void *, int *);
    void  (*redraw)(void *);
    int   (*quit)(void *, int);
    void *(*manager)(void);
    void *(*activity)(void *);
} L;
static int g_on = -1;                  /* -1 not checked yet */
static void *g_menu;                   /* the menu's data, after a list was opened here */

static uint32_t fnv1a(const void *at, uint32_t n)
{
    const volatile uint8_t *p = at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int ready(void)
{
    if (g_on >= 0) return g_on;
    g_on = 0;
    L.choose   = (item_fn)phook_real_fn("libanolis", "on_event_menu_item_choose_button");
    L.paint    = (item_fn)phook_real_fn("libanolis", "on_paint_menu_item_choose_button");
    L.radio    = (item_fn)phook_real_fn("libanolis", "on_event_menu_item_radio");
    L.priv     = (void *(*)(void *))phook_real_fn("libanolis", "anolis_window_priv_data");
    L.total    = (int (*)(void *))phook_real_fn("libanolis", "anolis_popup_menu_get_total");
    L.selected = (int (*)(void *))phook_real_fn("libanolis", "anolis_popup_menu_get_selected");
    L.row      = (void *(*)(void *, int))phook_real_fn("libanolis", "anolis_popup_get_item_info");
    L.select   = (void (*)(void *, int))phook_real_fn("libanolis", "anolis_popup_menu_set_selected");
    L.view     = (void *(*)(void *))phook_real_fn("libanolis", "anolis_popup_menu_get_list_view");
    L.event    = (int (*)(void *, int *))phook_real_fn("libanolis", "anolis_widget_event");
    L.redraw   = (void (*)(void *))phook_real_fn("libanolis", "anolis_widget_invalidate_immediately");
    L.quit     = (int (*)(void *, int))phook_real_fn("libanolis", "anolis_dialog_quit");
    L.manager  = (void *(*)(void))phook_real_fn("libanolis", "anolis_default_activity_manager");
    L.activity = (void *(*)(void *))phook_real_fn("libanolis", "anolis_activity_manager_get_active_activity");
    if (!phook_in_phoenix()) return 0;
    if (!L.choose || !L.paint || !L.radio || !L.priv || !L.total || !L.selected || !L.row || !L.select ||
        !L.view || !L.event || !L.redraw || !L.quit || !L.manager || !L.activity) {
        phook_report("lists", "stock", "libanolis list functions missing");
        return 0;
    }
    if (fnv1a(L.choose, 424) != 0x25805dc1u || fnv1a(L.radio, 440) != 0xcde5e93cu || fnv1a(L.paint, 912) != 0x37ecc321u) {
        phook_report("lists", "stock", "libanolis menu item code differs (FNV-1a)");
        return 0;
    }
    phook_report("lists", "on", "items with 3 values or more open a list");
    g_on = 1;
    return 1;
}

static int has_list(void *item)
{
    return item && ready() && IT_NUNITS(item) >= 3 && IT_NUNITS(item) <= MAX_LIST_UNITS;
}

/* the value the list's mark is on; its head counts as none (-1) */
static int marked(void *list)
{
    int at = L.selected(list);
    void *r = at >= 0 && at < L.total(list) ? L.row(list, at) : NULL;
    return r ? ROW_UNIT(r) : -1;
}

static void mark(void *list, int unit)
{
    for (int i = 0, n = L.total(list); i < n; i++) {
        void *r = L.row(list, i);
        if (r && ROW_UNIT(r) == unit) { L.select(list, i); return; }
    }
}

static int first_unit(void *item)
{
    for (int u = 0; u < IT_NUNITS(item); u++) if (!IT_UNIT_OFF(item, u)) return u;
    return 0;
}

int on_paint_menu_item_choose_button(void *win, void *item, int *rect)
{
    if (has_list(item) && rect) for (int i = 0; i < 4; i++) IT_RECT(item)[i] = rect[i];
    return ready() || L.paint ? L.paint(win, item, rect) : 0;
}

/* from ptrig.c, when phoenix asks for the last key (its 200 ms timer), which
 * was at tv: 1 while a list opened here waits for the next one */
HIDDEN int plist_holds(const struct timeval *tv)
{
    if (!g_menu) return 0;
    if (!MN_LIST(g_menu)) { g_menu = NULL; return 0; }
    struct timeval now;
    gettimeofday(&now, NULL);
    long s = now.tv_sec - tv->tv_sec;
    return s >= 0 && s < HOLD_S;
}

/* for the mouse: how many values the open list of the side menu menu has, when
 * it is the window top and one that can be clicked; else 0 */
HIDDEN int plist_rows(void *menu, void *top);
int plist_rows(void *menu, void *top)
{
    void *m = menu && top && ready() ? L.priv(menu) : NULL, *list = m ? MN_LIST(m) : NULL, *item = m ? MN_ACTIVE(m) : NULL;
    if (!list || list != top || !item || (IT_TYPE(item) != TYPE_RADIO && (!has_list(item) || g_menu != m))) return 0;
    int n = L.total(list) - 1;                           /* (its first line is the head) */
    return n == IT_NUNITS(item) ? n : 0;
}

/* phoenix's own lists: only a clicked value is for us */
int on_event_menu_item_radio(void *win, void *item, int *ev)
{
    if (item && ready() && IT_STATUS(item) != 3 && ev[0] == EV_KEY_DOWN && (ev[4] == K_UP || ev[4] == K_DOWN)) {
        void *list = MN_LIST(L.priv(win));
        int u = list ? pptr_pick() : -1;
        if (u >= 0) {
            if (u >= IT_NUNITS(item) || IT_UNIT_OFF(item, u)) return 1;
            L.select(list, u);                           /* the line above it (the head is line 0) ... */
            ev[4] = K_UP;                                /* ... and one step: clockwise goes down the lines */
        }
    }
    return L.radio ? L.radio(win, item, ev) : 0;
}

int on_event_menu_item_choose_button(void *win, void *item, int *ev)
{
    if (!has_list(item)) return L.choose ? L.choose(win, item, ev) : 0;
    if (IT_STATUS(item) == 3 || ev[0] != EV_KEY_DOWN) return 0;
    int key = ev[4];
    void *m = L.priv(win), *list = MN_LIST(m);
    if (key >= K_F1 && key <= K_F5) {
        if (!list) { g_menu = m; return L.radio(win, item, ev); }   /* opens it, the mark on the present value */
        int n = IT_NUNITS(item), u = marked(list);
        for (int k = 0; k < n; k++) {
            u = u + 1 < n ? u + 1 : 0;
            if (!IT_UNIT_OFF(item, u)) break;
        }
        mark(list, u);
        L.redraw(L.view(list));
        return 1;
    }
    if (!list) return 0;
    if (key == K_UP || key == K_DOWN) {
        int pick = pptr_pick();
        if (pick < 0) L.event(L.view(list), ev);
        else if (pick < IT_NUNITS(item) && !IT_UNIT_OFF(item, pick)) mark(list, pick);
        if (marked(list) < 0) mark(list, first_unit(item));
        L.redraw(L.view(list));
        return 1;
    }
    if (key != K_PUSH) return 0;
    int u = marked(list);
    g_menu = NULL;
    L.quit(list, 0);
    MN_LIST(m) = NULL;
    if (u < 0 || u >= IT_NUNITS(item) || IT_UNIT_OFF(item, u) || u == IT_UNIT(item)) return 1;
    IT_UNIT(item) = (int16_t)u;
    if (MN_SELECTED(m)) MN_SELECTED(m)(L.activity(L.manager()), item);
    return 1;
}
