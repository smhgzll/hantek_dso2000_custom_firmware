/* kvis.h - Kingst's two files for the LA1010 out of Kingst's own program,
 * KingstVIS (kvis.c). SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KVIS_H
#define KVIS_H
#include <stddef.h>

/* told now and then while it works: what it does, percent done (or -1) */
typedef void (*kvis_tell_t)(void *ctx, const char *what, int percent);

/* file: KingstVIS for Linux as Kingst offers it (.tar.gz), or the program
 * file itself. tmpdir: room for the unpacked program (some 10 MB), used
 * only for a .tar.gz. outdir: gets kingst-la-01a2.fw and each
 * kingst-la1010*-fpga.bitstream. Returns the count of files written, 0 if
 * this is not KingstVIS, -1 on an error; msg says why (0 and -1) */
int kvis_extract(const char *file, const char *tmpdir, const char *outdir,
                 kvis_tell_t tell, void *ctx, char *msg, size_t n);
#endif
