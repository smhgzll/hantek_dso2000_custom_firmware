/* dsomod usbport: what the back USB port offers next to USBTMC.
 *
 *   dsomod usbport                 show the setting and what runs now
 *   dsomod usbport console         USBTMC + USB serial console (10-usb-console)
 *   dsomod usbport ecm|rndis       USBTMC + network (70-network, USB_NET)
 *   dsomod usbport usbtmc          USBTMC only
 *
 * The console and the network cannot be on together: the USB controller has
 * 5 IN endpoints for all functions, and USBTMC, the console (acm) and the
 * network (ecm/rndis) take 2 each. With all three the gadget does not start,
 * and in the emulator the front port stopped working too. So choosing one
 * turns the other off. Both are set up at boot, before phoenix starts the
 * gadget, so a change takes effect after a restart.
 *
 * S30usbnet.sh still refuses the network at boot if the console is on (a
 * file changed by hand), so the port never gets both.
 */
#define _GNU_SOURCE            /* memmem */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CONSOLE_INIT   "/etc/init.d/S30_usb_serial.sh"
#define CONSOLE_SCRIPT "/etc/acm_module/acm_gadget.sh"
#define INITTAB        "/etc/inittab"
#define GETTY_LINE     "console::respawn:/sbin/getty -L ttyGS0 0 linux"
#define NET_TOOL       "/usr/sbin/dsomod-net"
#define NET_CONF       CONF_DIR "/network.conf"
#define GADGET_C1      "/sys/kernel/config/usb_gadget/g1/configs/c.1"

int usbport_console_installed(void) { return file_exists(CONSOLE_SCRIPT); }

/* rcS sources S*.sh scripts, so S30_usb_serial.sh's x bit changes nothing; it
 * starts acm_gadget.sh as a program, and that one's x bit decides whether the
 * console's function goes into the USB gadget */
int usbport_console_enabled(void)
{
    struct stat st;
    return file_exists(CONSOLE_INIT) && stat(CONSOLE_SCRIPT, &st) == 0 && (st.st_mode & S_IXUSR);
}

/* USB_NET from network.conf: "0", "ecm" or "rndis" */
const char *usbport_net_mode(void)
{
    static char v[16];
    conf_t c = {0};
    snprintf(v, sizeof v, "0");
    if (conf_load(&c, NET_CONF) == 0) snprintf(v, sizeof v, "%s", conf_get(&c, "USB_NET", "0"));
    if (strcmp(v, "ecm") && strcmp(v, "rndis")) snprintf(v, sizeof v, "0");
    return v;
}

static int set_x(const char *p, int on)
{
    struct stat st;
    if (stat(p, &st)) return -1;
    mode_t m = on ? (st.st_mode | 0111) : (st.st_mode & ~0111);
    return chmod(p, m & 07777);
}

/* the login on ttyGS0 in /etc/inittab: init reads it at boot */
static int inittab_getty(int on)
{
    char buf[8192];
    int n = read_file(INITTAB, buf, sizeof buf);
    if (n < 0 || n >= (int)sizeof buf - 1) return -1;
    int has = strstr(buf, "ttyGS0") != NULL;
    if (on == has) return 0;
    FILE *f = fopen(INITTAB ".dsomod", "w");
    if (!f) return -1;
    for (char *l = buf, *e; *l; l = e) {
        e = strchr(l, '\n');
        e = e ? e + 1 : l + strlen(l);
        if (!on && memmem(l, e - l, "ttyGS0", 6)) continue;
        fwrite(l, 1, e - l, f);
    }
    if (on) {
        if (n > 0 && buf[n - 1] != '\n') fputc('\n', f);
        fputs(GETTY_LINE "\n", f);
    }
    /* synced before the rename: init must never find an empty inittab */
    int bad = fflush(f) != 0 || ferror(f) || fsync(fileno(f)) != 0;
    if (fclose(f) || bad) { unlink(INITTAB ".dsomod"); return -1; }
    if (rename(INITTAB ".dsomod", INITTAB)) return -1;
    sync();
    return 0;
}

static int console_set(int on)
{
    if (!usbport_console_installed()) return on ? -1 : 0;
    if (set_x(CONSOLE_INIT, on) || set_x(CONSOLE_SCRIPT, on) || inittab_getty(on)) return -1;
    return 0;
}

/* network.conf belongs to dsomod-net (mode 600, its own format) */
static int net_set(const char *mode)
{
    pid_t p = fork();
    if (p == 0) {
        int fd = open("/dev/null", O_WRONLY);
        if (fd >= 0) { dup2(fd, 1); close(fd); }
        execl("/bin/sh", "sh", NET_TOOL, "usb-net", mode, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (p < 0 || waitpid(p, &st, 0) < 0) return -1;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

static const char *label(int console, const char *net)
{
    if (!strcmp(net, "ecm"))   return console ? "USBTMC + console + network (ECM): does not fit"
                                              : "USBTMC + network (ECM)";
    if (!strcmp(net, "rndis")) return console ? "USBTMC + console + network (RNDIS): does not fit"
                                              : "USBTMC + network (RNDIS)";
    return console ? "USBTMC + serial console" : "USBTMC only";
}

/* what the gadget holds now (as set up at boot) */
static const char *running(void)
{
    int console = 0;
    const char *net = "0";
    DIR *d = opendir(GADGET_C1);
    struct dirent *e;
    if (!d) return NULL;
    while ((e = readdir(d))) {
        if (!strncmp(e->d_name, "acm.", 4)) console = 1;
        else if (!strncmp(e->d_name, "ecm.", 4)) net = "ecm";
        else if (!strncmp(e->d_name, "rndis.", 6)) net = "rndis";
    }
    closedir(d);
    return label(console, net);
}

/* short lines: the dsomod menu shows them without wrapping */
static void show(const char *done)
{
    const char *want = label(usbport_console_enabled(), usbport_net_mode());
    const char *now = running();
    if (done) printf("%s.\n", done);
    if (!now || !strcmp(now, want)) printf("Back USB port: %s\n", want);
    else printf("Back USB port after a restart: %s\nNow: %s\n", want, now);
}

int cmd_usbport(int argc, char **argv)
{
    /* main() passes argv from the command name: argv[0] == "usbport" */
    const char *m = argc > 1 ? argv[1] : "show";
    int quiet = argc > 2 && !strcmp(argv[2], "--quiet");
    int net_ok = file_exists(NET_TOOL);
    char done[128] = "";

    if (!strcmp(m, "show")) { show(NULL); return 0; }

    if (!strcmp(m, "console")) {
        if (!usbport_console_installed()) { puts("The USB serial console (mod 10-usb-console) is not installed"); return 1; }
        if (net_ok && strcmp(usbport_net_mode(), "0")) {
            if (net_set("0")) { puts("Could not change the network settings"); return 1; }
            snprintf(done, sizeof done, "Network over the back port turned off");
        }
        if (console_set(1)) { puts("Could not turn the USB serial console on"); return 1; }
    } else if (!strcmp(m, "ecm") || !strcmp(m, "rndis")) {
        if (!net_ok) { puts("The network mod (70-network) is not installed"); return 1; }
        if (!file_exists("/proc/sys/net/ipv4")) {
            puts("No TCP/IP in this kernel: install the network kernel first");
            return 1;
        }
        if (usbport_console_enabled()) {
            if (console_set(0)) { puts("Could not turn the USB serial console off"); return 1; }
            snprintf(done, sizeof done, "USB serial console turned off");
        }
        if (net_set(m)) { puts("Could not change the network settings"); return 1; }
    } else if (!strcmp(m, "usbtmc")) {
        if (usbport_console_enabled() && console_set(0)) { puts("Could not turn the USB serial console off"); return 1; }
        if (net_ok && strcmp(usbport_net_mode(), "0") && net_set("0")) {
            puts("Could not change the network settings");
            return 1;
        }
    } else {
        fprintf(stderr, "usage: dsomod usbport [show|console|ecm|rndis|usbtmc] [--quiet]\n");
        return 2;
    }
    sync();
    klog("usbport: %s", m);
    if (!quiet) show(done[0] ? done : NULL);
    else if (done[0]) puts(done);
    return 0;
}
