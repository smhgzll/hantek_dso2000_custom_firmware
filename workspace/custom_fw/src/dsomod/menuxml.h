/* menuxml.h - where the items of one of phoenix's menu files start
 * (menuext.c; tests/menu/menuxml_test.c).
 *
 * phoenix numbers what stands directly in <menu>, whatever its tag is:
 * <item> and <sub_menu>. Those can hold <unit>s and more <item>s, which are
 * not items of this menu.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MENUXML_H
#define MENUXML_H
#include <string.h>

/* the tags directly in <menu>, in file order, between src and end: where they
 * start (the first max in at[]); how many there are */
static int stock_items(const char *src, const char *end, const char **at, int max)
{
    int n = 0, depth = 0;
    for (const char *p = src; p < end; p++) {
        if (*p != '<') continue;
        if (!strncmp(p, "<!--", 4)) {
            const char *e = strstr(p + 4, "-->");
            if (!e || e >= end) break;
            p = e + 2;
            continue;
        }
        const char *e = p + 1;                  /* the tag's '>', one in a text does not count */
        for (char q = 0; e < end && (q || *e != '>'); e++) {
            if (q) { if (*e == q) q = 0; }
            else if (*e == '"' || *e == '\'') q = *e;
        }
        if (e >= end) break;
        if (p[1] == '/') depth--;
        else if (p[1] != '?' && p[1] != '!') {
            if (depth == 1) { if (n < max) at[n] = p; n++; }
            if (e[-1] != '/') depth++;
        }
        p = e;
    }
    return n;
}
#endif
