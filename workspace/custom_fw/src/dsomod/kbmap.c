/* kbmap.c - keyboard layouts for the scope's Terminal screen (term_ui.c).
 *
 * The scope's kernel has only the US layout, and the screen reads the
 * keyboard's events itself, so the layouts are here: for each key its
 * character alone, with Shift and with AltGr. Keys that put an accent on the
 * next letter ("dead" keys) type their accent at once.
 */
#include "kbmap.h"
#include "vt.h"
#include <string.h>
#include <stdio.h>
#include <linux/input-event-codes.h>

/* the keys of a layout's three strings, in this order */
static const uint8_t CODES[48] = {
    KEY_GRAVE, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0, KEY_MINUS, KEY_EQUAL,
    KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P, KEY_LEFTBRACE, KEY_RIGHTBRACE,
    KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L, KEY_SEMICOLON, KEY_APOSTROPHE, KEY_BACKSLASH,
    KEY_102ND, KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M, KEY_COMMA, KEY_DOT, KEY_SLASH };

/* a space: nothing on this key. The three strings have 48 characters each
 * (make test-term checks that). */
static const struct { const char *id, *name, *plain, *shift, *altgr; } LAYOUTS[] = {
    { "us", "US",
      "`1234567890-=" "qwertyuiop[]" "asdfghjkl;'\\" "<zxcvbnm,./",
      "~!@#$%^&*()_+" "QWERTYUIOP{}" "ASDFGHJKL:\"|" ">ZXCVBNM<>?",
      NULL },
    { "tr", "Turkish Q",
      "\"1234567890*-" "qwertyuıopğü" "asdfghjklşi," "<zxcvbnmöç.",
      "é!'^+%&/()=?_" "QWERTYUIOPĞÜ" "ASDFGHJKLŞİ;" ">ZXCVBNMÖÇ:",
      "<>£#$½ {[]}\\|" "@ € ₺     ¨~" "âß       ''`" "|          " },
    { "de", "German",
      "^1234567890ß´" "qwertzuiopü+" "asdfghjklöä#" "<yxcvbnm,.-",
      "°!\"§$%&/()=?`" "QWERTZUIOPÜ*" "ASDFGHJKLÖÄ'" ">YXCVBNM;:_",
      "  ²³   {[]}\\ " "@ €        ~" "            " "|      µ   " },
    { "fr", "French",
      "²&é\"'(-è_çà)=" "azertyuiop^$" "qsdfghjklmù*" "<wxcvbn,;:!",
      "~1234567890°+" "AZERTYUIOP¨£" "QSDFGHJKLM%µ" ">WXCVBN?./§",
      "  ~#{[|`\\^@]}" "  €        ¤" "            " "           " },
    { "uk", "UK",
      "`1234567890-=" "qwertyuiop[]" "asdfghjkl;'#" "\\zxcvbnm,./",
      "¬!\"£$%^&*()_+" "QWERTYUIOP{}" "ASDFGHJKL:@~" "|ZXCVBNM<>?",
      "|   €        " "            " "            " "           " },
};
const int kb_layouts = sizeof LAYOUTS / sizeof *LAYOUTS;

const char *kb_layout_id(int i) { return i >= 0 && i < kb_layouts ? LAYOUTS[i].id : NULL; }
const char *kb_layout_name(int i) { return i >= 0 && i < kb_layouts ? LAYOUTS[i].name : ""; }
int kb_layout_find(const char *id)
{
    for (int i = 0; i < kb_layouts; i++) if (!strcmp(LAYOUTS[i].id, id)) return i;
    return -1;
}

void kb_init(kbmap_t *k, int layout)
{
    memset(k, 0, sizeof *k);
    k->layout = layout >= 0 && layout < kb_layouts ? layout : 0;
    k->num = 1;
}

/* the n-th character of a UTF-8 string; 0 past its end */
static unsigned nth(const char *s, int n)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int len = *p < 0x80 ? 1 : *p < 0xe0 ? 2 : 3;
        if (n-- == 0)
            return len == 1 ? *p : len == 2 ? (*p & 0x1fu) << 6 | (p[1] & 0x3fu)
                 : (*p & 0x0fu) << 12 | (p[1] & 0x3fu) << 6 | (p[2] & 0x3fu);
        p += len;
    }
    return 0;
}

static unsigned pick(const char *row, int i)
{
    unsigned c = row ? nth(row, i) : 0;
    return c == ' ' ? 0 : c;
}

static int letter(unsigned c)                      /* one that Caps Lock changes */
{
    return (c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7) || (c >= 0x100 && c < 0x180);
}

static int seq(char *o, const char *s) { int n = (int)strlen(s); memcpy(o, s, (size_t)n); return n; }

/* cursor and editing keys; m: xterm's modifier number, 1 = none */
static int special(char *o, int code, int m, int app)
{
    static const struct { uint8_t code; char kind; uint8_t v; } T[] = {
        { KEY_UP, 'c', 'A' }, { KEY_DOWN, 'c', 'B' }, { KEY_RIGHT, 'c', 'C' }, { KEY_LEFT, 'c', 'D' },
        { KEY_HOME, 'c', 'H' }, { KEY_END, 'c', 'F' },
        { KEY_F1, 'f', 'P' }, { KEY_F2, 'f', 'Q' }, { KEY_F3, 'f', 'R' }, { KEY_F4, 'f', 'S' },
        { KEY_INSERT, '~', 2 }, { KEY_DELETE, '~', 3 }, { KEY_PAGEUP, '~', 5 }, { KEY_PAGEDOWN, '~', 6 },
        { KEY_F5, '~', 15 }, { KEY_F6, '~', 17 }, { KEY_F7, '~', 18 }, { KEY_F8, '~', 19 }, { KEY_F9, '~', 20 },
        { KEY_F10, '~', 21 }, { KEY_F11, '~', 23 }, { KEY_F12, '~', 24 } };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        if (T[i].code != code) continue;
        if (T[i].kind == '~')
            return m > 1 ? snprintf(o, KB_OUT, "\033[%d;%d~", T[i].v, m) : snprintf(o, KB_OUT, "\033[%d~", T[i].v);
        if (m > 1) return snprintf(o, KB_OUT, "\033[1;%d%c", m, T[i].v);
        return snprintf(o, KB_OUT, "\033%c%c", T[i].kind == 'f' || app ? 'O' : '[', T[i].v);
    }
    return 0;
}

static int keypad(int *code, int num)              /* a digit or sign, or the key it is without Num Lock */
{
    static const struct { uint8_t code; char ch; uint8_t other; } K[] = {
        { KEY_KP7, '7', KEY_HOME }, { KEY_KP8, '8', KEY_UP }, { KEY_KP9, '9', KEY_PAGEUP },
        { KEY_KP4, '4', KEY_LEFT }, { KEY_KP5, '5', 0 }, { KEY_KP6, '6', KEY_RIGHT },
        { KEY_KP1, '1', KEY_END }, { KEY_KP2, '2', KEY_DOWN }, { KEY_KP3, '3', KEY_PAGEDOWN },
        { KEY_KP0, '0', KEY_INSERT }, { KEY_KPDOT, '.', KEY_DELETE },
        { KEY_KPMINUS, '-', KEY_KPMINUS }, { KEY_KPPLUS, '+', KEY_KPPLUS },
        { KEY_KPSLASH, '/', KEY_KPSLASH }, { KEY_KPASTERISK, '*', KEY_KPASTERISK } };
    for (size_t i = 0; i < sizeof K / sizeof *K; i++)
        if (K[i].code == *code) {
            if (num || K[i].other == K[i].code) return K[i].ch;
            *code = K[i].other;
            return 0;
        }
    return 0;
}

int kb_key(kbmap_t *k, int code, int value, int appkeys, char out[KB_OUT], int *act)
{
    static const struct { uint8_t code, bit; } MODS[] = {
        { KEY_LEFTCTRL, KM_LCTRL }, { KEY_RIGHTCTRL, KM_RCTRL }, { KEY_LEFTSHIFT, KM_LSHIFT },
        { KEY_RIGHTSHIFT, KM_RSHIFT }, { KEY_LEFTALT, KM_LALT }, { KEY_RIGHTALT, KM_RALT } };
    *act = KB_NONE;
    if (code <= 0 || code > 255) return 0;
    for (size_t i = 0; i < sizeof MODS / sizeof *MODS; i++)
        if (MODS[i].code == code) {
            if (value) k->mod |= MODS[i].bit; else k->mod &= ~(unsigned)MODS[i].bit;
            return 0;
        }
    uint8_t bit = (uint8_t)(1 << (code & 7));
    if (value == 0) { k->down[code >> 3] &= (uint8_t)~bit; return 0; }
    /* a key that was already down when the screen opened repeats: not ours */
    if (value == 2 && !(k->down[code >> 3] & bit)) return 0;
    k->down[code >> 3] |= bit;
    if (code == KEY_CAPSLOCK) { if (value == 1) k->caps ^= 1; return 0; }
    if (code == KEY_NUMLOCK) { if (value == 1) k->num ^= 1; return 0; }

    const char *ag = LAYOUTS[k->layout].altgr;
    int shift = !!(k->mod & (KM_LSHIFT | KM_RSHIFT)), ctrl = !!(k->mod & (KM_LCTRL | KM_RCTRL));
    int altgr = ag && (k->mod & KM_RALT), alt = !!(k->mod & KM_LALT) || (!ag && (k->mod & KM_RALT));
    if (ctrl && alt && code == KEY_K) { if (value == 1) *act = KB_LAYOUT; return 0; }
    if (ctrl && alt && code == KEY_T) { if (value == 1) *act = KB_CLOSE; return 0; }
    if (shift && code == KEY_PAGEUP) { *act = KB_BACK; return 0; }
    if (shift && code == KEY_PAGEDOWN) { *act = KB_FORWARD; return 0; }

    int n = 0;
    unsigned c = 0;
    switch (code) {
    case KEY_ENTER: case KEY_KPENTER: c = '\r'; break;
    case KEY_ESC: c = 27; break;
    case KEY_BACKSPACE: c = ctrl ? 8 : 127; break;
    case KEY_TAB: if (shift) return seq(out, "\033[Z"); c = '\t'; break;
    case KEY_SPACE: if (ctrl) { out[0] = 0; return 1; } c = ' '; break;
    default:
        if ((c = (unsigned)keypad(&code, k->num))) break;
        if ((n = special(out, code, 1 + shift + 2 * alt + 4 * ctrl, appkeys))) return n;
        for (int i = 0; i < 48 && !c; i++) {
            if (CODES[i] != code) continue;
            unsigned lo = pick(LAYOUTS[k->layout].plain, i), up = pick(LAYOUTS[k->layout].shift, i);
            c = altgr ? pick(ag, i) : shift != (k->caps && letter(lo) && lo != 0xdf) ? up : lo;
            if (ctrl && c >= 0x80) c = pick(LAYOUTS[0].plain, i);    /* Ctrl+ı and the like: the US key */
            if (!c) return 0;
        }
        if (!c) return 0;
        if (ctrl) {
            if ((c >= '@' && c <= '_') || (c >= 'a' && c <= 'z')) c &= 0x1f;
            else if (c == '2') c = 0;
            else if (c == '/') c = 0x1f;
            else if (c == '?') c = 0x7f;
        }
    }
    if (alt) out[n++] = 27;
    return n + vt_utf8(out + n, c);
}
