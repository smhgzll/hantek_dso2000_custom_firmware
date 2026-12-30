/* saveset.c - `dsomod save`: how the Save to USB key and Save > Picture write the
 * screen. nograb.so in phoenix does it (psave.c) and reads the file for every
 * picture. docs/PHOENIX_HOOKS.md, "Saving".
 *
 *   dsomod save                     the setting
 *   dsomod save picture png|bmp     png: some 20 KB; bmp: 1.1 MB, as Hantek writes them, and
 *                                   the BMP files on the stick stay BMP (mods/20-bmp2png)
 */
#include <stdio.h>
#include <string.h>
#include "dsomod.h"
#include "instr.h"

#define SAVE_CONF "/etc/dsomod/save.conf"

int cmd_save(int argc, char **argv)
{
    conf_t c = { 0 };
    conf_load(&c, SAVE_CONF);
    if (argc < 2 || !strcmp(argv[1], "status")) {
        printf("Pictures: %s\n", !strcmp(conf_get(&c, "PICTURE", "png"), "bmp") ? "BMP" : "PNG");
        return 0;
    }
    if (argc != 3 || strcmp(argv[1], "picture") || (strcmp(argv[2], "bmp") && strcmp(argv[2], "png"))) {
        fputs("usage: dsomod save [picture png|bmp]\n", stderr);
        return 2;
    }
    conf_set(&c, "PICTURE", argv[2]);
    if (conf_save(&c, SAVE_CONF, "# dsomod: files the scope saves (dsomod save; docs/FIXES.md)\n")) {
        puts("Pictures: cannot save the setting");
        return 1;
    }
    printf("Pictures: %s\n", argv[2][0] == 'p' ? "PNG" : "BMP");
    return 0;
}
