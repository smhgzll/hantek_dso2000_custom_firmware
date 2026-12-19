/* menuxml_test.c - menuxml.h: the items of made-up menu files, and of real
 * ones (arguments: FILE COUNT, from menuxml_test.py) counted as an XML
 * parser counts them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "menuxml.h"

static int checks, wrong;
static void is(const char *what, const char *src, int want, const char *starts)
{
    const char *at[64], *end = src;
    for (const char *p = src; (p = strstr(p, "</menu>")); p++) end = p;
    int n = stock_items(src, end, at, 64);
    char got[65] = "";
    for (int i = 0; i < n && i < 64; i++) got[i] = strstr(at[i], "id=\"") ? strstr(at[i], "id=\"")[4] : '?';
    checks += 2;
    if (n != want) { wrong++; printf("WRONG: %s: %d items, want %d\n", what, n, want); }
    if (starts && strcmp(got, starts)) { wrong++; printf("WRONG: %s: they start at \"%s\", want \"%s\"\n", what, got, starts); }
}

int main(int argc, char **argv)
{
    is("items only", "<?xml version=\"1.0\"?>\n<menu text=\"t\">\n<item id=\"a\"/>\n<item id=\"b\" text=\"x\">\n<unit text=\"1\"/></item></menu>\n", 2, "ab");
    is("item and sub_menu (Decode)", "<menu>\n\t<sub_menu id=\"a\" type=\"radio\"><unit text=\"x\"/></sub_menu><item id=\"b\"/>\n<sub_menu id=\"c\">\n</sub_menu>\n<item id=\"d\"><unit/></item></menu>", 4, "abcd");
    is("items in items", "<menu><sub_menu id=\"a\"><item id=\"x\"/><item id=\"y\"><unit/></item></sub_menu><item id=\"b\"><item id=\"z\"/></item></menu>", 2, "ab");
    is("comments", "<menu><!--item id=\"x\"/--><item id=\"a\"><!-- <unit/>\n<item> --></item><!-- </item> --></menu>", 1, "a");
    is("> and < in texts", "<menu text='a>b'><item id=\"a\" text=\">1 </item>\"/><item id=\"b\" text='\"/>'/></menu>", 2, "ab");
    is("empty", "<menu>\n</menu>", 0, "");
    is("not a menu", "hello </menu>", 0, "");
    is("cut off", "<menu><item id=\"a\"/><item id=\"b", 0, "");         /* no </menu>: menuext.c leaves the file alone */
    for (int i = 1; i + 1 < argc; i += 2) {
        static char b[65536];
        FILE *f = fopen(argv[i], "rb");
        size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0;
        if (f) fclose(f);
        b[n] = 0;
        is(argv[i], b, atoi(argv[i + 1]), NULL);
    }
    printf("menuxml: %d checks, %d wrong\n", checks, wrong);
    return wrong != 0;
}
