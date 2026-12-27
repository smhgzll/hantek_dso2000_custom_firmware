/* usbcd.c - network adapters that show themselves as a CD with a Windows
 * driver first ("dsomod usb-eject", called by dsomod-net). They become the
 * adapter once the CD is ejected, which is all this does: two standard SCSI
 * commands (allow medium removal; stop the unit and eject). Realtek's 0bda:1a2b
 * and MediaTek's 0e8d:2870 are such devices.
 *
 *   dsomod usb-eject [--any]   every USB CD of a maker of network chips or
 *                              adapters; --any: of any maker (tests)
 * 0 = something was ejected, 1 = nothing to do or it failed */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <scsi/sg.h>
#include "dsomod.h"

/* a USB CD writer of these does not exist, or it opens its tray once */
static const unsigned short makers[] = {
    0x0bda, 0x0e8d, 0x148f, 0x0cf3, 0x0b95,     /* Realtek, MediaTek, Ralink, Atheros, ASIX */
    0x2357, 0x2604, 0x2001, 0x7392, 0x0846,     /* TP-Link, Tenda, D-Link, Edimax, Netgear */
    0x20f4, 0x0586, 0x3823, 0x35bc,             /* TRENDnet, Zyxel, Mercusys, TP-Link (new) */
};

static int read_num(const char *dir, const char *name, int base)
{
    char p[PATH_MAX + 32], b[32] = "";
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    char *r = fgets(b, sizeof b, f);
    fclose(f);
    return r ? (int)strtol(b, NULL, base) : -1;
}

static int scsi(int fd, const unsigned char *cdb, int n)
{
    unsigned char sense[32];
    sg_io_hdr_t h = { .interface_id = 'S', .dxfer_direction = SG_DXFER_NONE, .cmd_len = n,
                      .cmdp = (unsigned char *)cdb, .sbp = sense, .mx_sb_len = sizeof sense, .timeout = 5000 };
    return ioctl(fd, SG_IO, &h) < 0 ? -1 : (h.info & SG_INFO_OK_MASK) == SG_INFO_OK ? 0 : 1;
}

int cmd_usb_eject(int argc, char **argv)
{
    int any = argc > 1 && !strcmp(argv[1], "--any"), done = 0;
    DIR *d = opendir("/sys/class/scsi_generic");
    struct dirent *e;
    if (!d) return 1;
    while ((e = readdir(d))) {
        char p[PATH_MAX], q[PATH_MAX];
        if (strncmp(e->d_name, "sg", 2)) continue;
        snprintf(p, sizeof p, "/sys/class/scsi_generic/%s/device", e->d_name);
        if (read_num(p, "type", 10) != 5 || !realpath(p, q)) continue;      /* 5 = CD */
        int v = -1, id = -1;                    /* up to the USB device it belongs to */
        for (char *s = q + strlen(q); v < 0 && s > q; s = strrchr(q, '/')) {
            *s = 0;
            if (strlen(q) < 5) break;
            v = read_num(q, "idVendor", 16); id = read_num(q, "idProduct", 16);
        }
        if (v < 0) continue;
        int ok = any;
        for (size_t i = 0; i < sizeof makers / sizeof makers[0]; i++) ok |= makers[i] == v;
        if (!ok) continue;
        snprintf(p, sizeof p, "/dev/%s", e->d_name);
        int fd = open(p, O_RDWR | O_NONBLOCK);
        if (fd < 0) { fprintf(stderr, "usb-eject: %s: cannot open\n", p); continue; }
        static const unsigned char allow[6] = { 0x1e }, eject[6] = { 0x1b, 0, 0, 0, 2, 0 };
        scsi(fd, allow, 6);
        int r = scsi(fd, eject, 6);
        close(fd);
        /* many are gone before they answer: that is what is wanted */
        printf("usb-eject: %04x:%04x shows a driver CD: ejected%s\n", v, id, r ? " (no answer)" : "");
        done = 1;
    }
    closedir(d);
    return !done;
}
