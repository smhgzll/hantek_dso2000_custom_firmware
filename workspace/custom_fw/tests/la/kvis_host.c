/* kvis_host.c - kvis.c on a PC: kvis_host FILE TMPDIR OUTDIR
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "kvis.h"
static void tell(void *c, const char *w, int p) { (void)c; if (getenv("TELL")) fprintf(stderr, "%s %d%%\n", w, p); }
int main(int argc, char **argv)
{
    char msg[200];
    if (argc != 4) return 9;
    int r = kvis_extract(argv[1], argv[2], argv[3], tell, NULL, msg, sizeof msg);
    printf("%d %s\n", r, msg);
    return r > 0 ? 0 : r < 0 ? 2 : 1;
}
