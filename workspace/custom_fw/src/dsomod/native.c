/* native.c - "dsomod native ...": what dsomod's items in phoenix's own menus
 * do (nograb.so menuext.c runs these and shows their output as phoenix's
 * toast message). They must return within a second or two and print one
 * line of up to ~60 characters: the toast shows one line. Also usable from
 * a console.
 *
 *   dsomod native open-menu     ask the watcher ("dsomod watch") to open the
 *                               dsomod menu (it stops phoenix)
 *   dsomod native open-la       the same for the Logic Analyzer screen
 *   dsomod native open-boot     and for the boot menu (bootkey.c)
 *   dsomod native open-cam      and for the Camera screen (cam_job.c)
 *                               (dsomod la screen, la_ui.c)
 *   dsomod native usb           USB devices on the front port
 *   dsomod native net-info      network state, address, web page
 *   dsomod native network 0|1   network off / on (dsomod-net disable / enable)
 *   dsomod native web-server 0|1  web server off / on (dsomod-net web)
 *   dsomod native usb-beep 0|1  the beep when a USB stick comes or goes: never / with Utility > Sound
 *   dsomod native adapters      what is plugged in at the USB port, for a report:
 *                               dsomod_adapters.txt on the USB stick
 *   dsomod native time-sync     ask dsomod-net to set the clock from NTP now;
 *                               a toast gives the result (ntp.c)
 *   dsomod native quick-save    the waveform record -> USB stick, in the
 *                               background (wave.c); a toast says when done
 *   dsomod native flash [-v]    NAND health: bad blocks, ECC errors since
 *                               boot, UBI erase counts (-v: per partition)
 *   dsomod native logger 0|1    Measure > Logger: measurements -> CSV on the
 *                               USB stick (logger.c)
 *   dsomod native logger-every N  Measure > Log Every: seconds between rows
 *   dsomod native bode 0|1      Wave Gen > Bode Plot: sweep / take the plot away
 *   dsomod native bode-range N  Wave Gen > Bode Range (bode.c)
 *   dsomod native curve 0|1     Wave Gen > Curve Tracer (curve.c)
 *   dsomod native meter lcr|sweep|part|volt  Utility > Apps > LCR Meter, Impedance, Part Tester, Voltmeter (meter.c)
 *   dsomod native curve-r OHMS  Wave Gen > Curve R
 *   dsomod native segments 0|N  Acquire > Segments (seg.c)
 *   dsomod native harmonics 0|1|2  Math > Harmonics: off, CH1, CH2 (harm.c)
 *   dsomod native arb-slot N    Wave Gen > Arb Slot: ARB1-ARB4 (arb.c)
 *   dsomod native arb-shape S   Wave Gen > Arb Shape: a shape into the slot
 *   dsomod native arb-capture   Wave Gen > CH1 to Arb
 *   dsomod native arb-usb       Wave Gen > USB to Arb: /mnt/udisk/arbN.csv
 */
#include "dsomod.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define NET_TOOL   "/usr/sbin/dsomod-net"
#define NET_STATUS "/tmp/dsomod-net/status"
#define NET_CONF   CONF_DIR "/network.conf"
#define SOUND_CONF CONF_DIR "/sound.conf"

/* is "dsomod watch" running? */
static int watcher_running(void)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char p[300], cmd[128];
        snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
        int fd = open(p, O_RDONLY);
        if (fd < 0) continue;
        ssize_t n = read(fd, cmd, sizeof cmd - 1);
        close(fd);
        if (n <= 0) continue;
        cmd[n] = 0;
        /* argv[0] ends in "dsomod", argv[1] == "watch" */
        size_t l0 = strlen(cmd);
        if (l0 >= 6 && !strcmp(cmd + l0 - 6, "dsomod") && (ssize_t)l0 + 1 < n &&
            !strcmp(cmd + l0 + 1, "watch"))
            found = 1;
    }
    closedir(d);
    return found;
}

static int open_screen(const char *req, const char *what)
{
    if (!watcher_running()) {
        puts("dsomod is not running (/etc/init.d/S97dsomod.sh)");
        return 1;
    }
    int fd = open(req, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { printf("dsomod: cannot open the %s\n", what); return 1; }
    close(fd);
    printf("Opening the %s ...\n", what);
    return 0;
}

static int read_line(const char *path, char *out, size_t n)
{
    out[0] = 0;
    if (read_file(path, out, n) < 0) return -1;
    out[strcspn(out, "\r\n")] = 0;
    return 0;
}

/* USB trouble in the kernel log (the newest 64 KB of the ring buffer):
 * enumeration failures, over-current, transfer errors */
static int usb_errors(char *last, size_t n)
{
    static char buf[1 << 16];
    int len = klogctl(3, buf, sizeof buf - 1);      /* SYSLOG_ACTION_READ_ALL */
    if (len <= 0) return 0;
    buf[len] = 0;
    int count = 0;
    for (char *l = buf, *e; *l; l = e + (*e != 0)) {
        e = l + strcspn(l, "\n");
        char c = *e; *e = 0;
        if ((strstr(l, "usb ") || strstr(l, "hub ")) &&
            (strstr(l, "error") || strstr(l, "not accepting address") || strstr(l, "unable to enumerate") ||
             strstr(l, "over-current") || strstr(l, "babble"))) {
            count++;
            const char *m = strstr(l, "usb ") ? strstr(l, "usb ") : strstr(l, "hub ");
            snprintf(last, n, "%s", m);
        }
        *e = c;
    }
    return count;
}

static int usb_list(void)
{
    DIR *d = opendir("/sys/bus/usb/devices");
    if (!d) { puts("No USB host port (USB is in device mode?)"); return 0; }
    char names[16][256]; int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 16) {
        /* devices are "1-1", "1-1.2"; "usb1" are root hubs, "1-1:1.0" interfaces */
        if (e->d_name[0] < '0' || e->d_name[0] > '9' || strchr(e->d_name, ':')) continue;
        snprintf(names[n++], sizeof names[0], "%s", e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof names[0], (int (*)(const void *, const void *))strcmp);
    /* one line: "2 devices: AR9271 (0cf3:9271), Flash Disk (058f:6387)" */
    char line[512]; size_t len = 0; int shown = 0;
    for (int i = 0; i < n; i++) {
        char base[320], vid[16], pid[16], prod[64], cls[8], p[360];
        snprintf(base, sizeof base, "/sys/bus/usb/devices/%.63s", names[i]);
        snprintf(p, sizeof p, "%s/idVendor", base);  read_line(p, vid, sizeof vid);
        snprintf(p, sizeof p, "%s/idProduct", base); read_line(p, pid, sizeof pid);
        snprintf(p, sizeof p, "%s/product", base);   read_line(p, prod, sizeof prod);
        snprintf(p, sizeof p, "%s/bDeviceClass", base); read_line(p, cls, sizeof cls);
        const char *what = prod[0] ? prod : !strcmp(cls, "09") ? "USB hub" : "device";
        int w = snprintf(line + len, sizeof line - len, "%s%.24s (%s:%s)", shown ? ", " : "",
                         what, vid, pid);
        if (w > 0 && (size_t)w < sizeof line - len) len += w;
        shown++;
    }
    char last[96] = "";
    int errs = usb_errors(last, sizeof last);
    char head[64] = "";                          /* first: the toast may be cut */
    if (errs) snprintf(head, sizeof head, "%d USB error%s in the kernel log; ", errs, errs == 1 ? "" : "s");
    if (!shown) printf("%sNo USB devices\n", head);
    else printf("%s%d device%s: %s\n", head, shown, shown == 1 ? "" : "s", line);
    if (errs && isatty(1)) printf("last: %s\n", last);
    return 0;
}

/* -1 if the file is missing or empty */
static long sys_num(const char *dir, const char *name)
{
    char p[160], b[32];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (read_line(p, b, sizeof b) || !b[0]) return -1;
    return strtol(b, NULL, 10);
}

/* NAND health from the MTD and UBI counters of the kernel. bad_blocks: the
 * bad block table (factory + grown); ecc_failures / corrected_bits: reads
 * since boot that could not be / were corrected. */
static int flash_info(int verbose)
{
    long bad = 0, ecc = 0, fixed = 0;
    int parts = 0, missing = 0;
    for (int i = 0; i < 16; i++) {
        char d[48], p[64], name[32];
        snprintf(d, sizeof d, "/sys/class/mtd/mtd%d", i);
        snprintf(p, sizeof p, "%s/name", d);
        if (read_line(p, name, sizeof name)) continue;
        long b = sys_num(d, "bad_blocks"), e = sys_num(d, "ecc_failures"), c = sys_num(d, "corrected_bits");
        long sz = sys_num(d, "size");
        if (b < 0 || e < 0 || c < 0) missing = 1;
        if (b > 0) bad += b;
        if (e > 0) ecc += e;
        if (c > 0) fixed += c;
        parts++;
        if (verbose)
            printf("mtd%d %-8.16s %6ld KB  bad blocks %ld  ECC errors %ld  corrected bits %ld\n",
                   i, name, sz / 1024, b, e, c);
    }
    const char *u = "/sys/class/ubi/ubi0";
    long ubad = sys_num(u, "bad_peb_count"), resv = sys_num(u, "reserved_for_bad");
    long maxec = sys_num(u, "max_ec"), total = sys_num(u, "total_eraseblocks");
    if (verbose && total >= 0)
        printf("ubi0 (rootfs): %ld erase blocks, %ld bad, %ld kept for bad blocks, highest erase count %ld\n",
               total, ubad, resv, maxec);
    if (!parts) { puts("No NAND information (no /sys/class/mtd)"); return 1; }
    char tail[48] = "";
    if (maxec >= 0) snprintf(tail, sizeof tail, ", max erases %ld", maxec);
    if (ecc)
        printf("NAND WARNING: %ld uncorrectable read%s since boot, bad blocks %ld%s\n",
               ecc, ecc == 1 ? "" : "s", bad, tail);
    else
        printf("NAND %s: bad blocks %ld, ECC errors 0, fixed bits %ld%s\n",
               missing ? "(some counters missing)" : "OK", bad, fixed, tail);
    return 0;
}

/* ask dsomod-net for a fresh status file (as the dsomod menu does) */
static void net_poke(void)
{
    int fd = open("/tmp/dsomod-net/want_status", O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) close(fd);
    fd = open("/tmp/dsomod-net/tick", O_RDWR | O_NONBLOCK);   /* never blocks */
    if (fd >= 0) { if (write(fd, "x\n", 2) < 0) {} close(fd); }
}

static time_t mtime(const char *p)
{
    struct stat st;
    return stat(p, &st) ? 0 : st.st_mtime;
}

static int net_info(void)
{
    if (!file_exists(NET_TOOL)) { puts("Network mod (70-network) not installed"); return 0; }
    if (!file_exists("/proc/sys/net/ipv4")) {
        puts("No TCP/IP in this kernel: install the network kernel");
        return 0;
    }
    if (!file_exists(NET_CONF)) {
        puts("No network settings: turn on Network, or use dsomod_wifi.txt");
        return 0;
    }
    /* a status file older than 10 s: ask for a fresh one, wait up to 0.6 s
     * (phoenix's screen stands still meanwhile) */
    time_t before = mtime(NET_STATUS);
    if (time(NULL) - before > 10) {
        net_poke();
        for (int i = 0; i < 6 && mtime(NET_STATUS) == before; i++) usleep(100000);
    }

    conf_t st = {0}, nc = {0};
    if (conf_load(&st, NET_STATUS)) { puts("Network service not running"); return 0; }
    conf_load(&nc, NET_CONF);
    const char *s = conf_get(&st, "STATE", "?");
    const char *ip = conf_get(&st, "IP", "");
    const char *eth = conf_get(&st, "ETH", "");      /* "usb0 10.0.2.15" */
    const char *usbnet = conf_get(&st, "USBNET", ""); /* "usb0 192.168.7.1", back port */
    if (!strcmp(s, "disabled")) { puts("Network is off"); return 0; }
    /* one line: "WiFi Home -52 dBm | http://192.168.1.20/ | SSH on" */
    char what[80];
    if (!strcmp(s, "connected"))
        snprintf(what, sizeof what, "WiFi %.20s %s", conf_get(&nc, "SSID", ""), conf_get(&st, "SIGNAL", ""));
    else if (!strcmp(s, "ap"))
        snprintf(what, sizeof what, "AP %.20s, %s client(s)", conf_get(&nc, "SSID", ""),
                 conf_get(&st, "CLIENTS", "0"));
    else if (!strcmp(s, "wired"))
        snprintf(what, sizeof what, "Wired %.*s", (int)strcspn(eth, " "), eth);
    else if (!strcmp(s, "waiting-device"))
        snprintf(what, sizeof what, "%s", usbnet[0] ? "USB cable network" : "No network adapter plugged in");
    else
        snprintf(what, sizeof what, "WiFi %s", s);
    char addr[40] = "";
    const char *a = ip[0] ? ip : strchr(eth, ' ') ? strchr(eth, ' ') + 1 :
                    strchr(usbnet, ' ') ? strchr(usbnet, ' ') + 1 : "";
    snprintf(addr, sizeof addr, "%s", a);
    addr[strcspn(addr, "/ (")] = 0;
    if (!addr[0]) { puts(what); return 0; }
    /* HTTPS on: its address, the one to give out */
    int https = !strcmp(conf_get(&st, "HTTPS", "off"), "on");
    const char *port = https ? conf_get(&st, "HTTPS_PORT", "443") : conf_get(&st, "WEB_PORT", "80");
    const char *defp = https ? "443" : "80";
    if (!strcmp(conf_get(&st, "WEB", "off"), "on"))
        printf("%s | %s://%s%s%s/ | SSH %s\n", what, https ? "https" : "http", addr, strcmp(port, defp) ? ":" : "",
               strcmp(port, defp) ? port : "", conf_get(&st, "SSH", "off"));
    else
        printf("%s | %s | SSH %s\n", what, addr, conf_get(&st, "SSH", "off"));
    return 0;
}

/* dsomod-net ON or OFF (a command of one or two words), its message is the toast */
static int network(const char *v, const char *cmd, const char *on, const char *off)
{
    if (!file_exists(NET_TOOL)) { puts("Network mod (70-network) not installed"); return 1; }
    /* On makes the first settings by itself: enough for a cable or a phone */
    if (!file_exists(NET_CONF) && cmd) {
        puts("No network settings: turn on Network, or use dsomod_wifi.txt");
        return 1;
    }
    const char *arg = !strcmp(v, "1") || !strcmp(v, "on") ? on :
                      !strcmp(v, "0") || !strcmp(v, "off") ? off : NULL;
    if (!arg) { puts("usage: dsomod native network|web-server 0|1"); return 2; }
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        if (cmd) execl(NET_TOOL, "dsomod-net", cmd, arg, (char *)NULL);
        else execl(NET_TOOL, "dsomod-net", arg, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (p < 0 || waitpid(p, &st, 0) < 0) return 1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

/* what is plugged in, its driver and the kernel's messages, for somebody who
 * helps from far away: without serial numbers and addresses (dsomod-net) */
static int adapter_report(void)
{
    if (!file_exists(NET_TOOL)) { puts("Network mod (70-network) not installed"); return 0; }
    if (!usb_mounted()) { puts("Adapter report: no USB stick"); return 1; }
    int r = system(NET_TOOL " adapters /mnt/udisk/dsomod_adapters.txt > /dev/null 2>&1");
    puts(r ? "Adapter report: cannot write to the USB stick" : "Adapter report saved: dsomod_adapters.txt");
    return r != 0;
}

static int time_sync(void)
{
    if (!file_exists(NET_TOOL)) { puts("Network mod (70-network) not installed"); return 0; }
    if (!file_exists("/proc/sys/net/ipv4")) {
        puts("No TCP/IP in this kernel: install the network kernel");
        return 0;
    }
    conf_t nc = {0}, st = {0};
    if (conf_load(&nc, NET_CONF)) { puts("No network settings: turn on Network, or use dsomod_wifi.txt"); return 0; }
    if (conf_load(&st, NET_STATUS)) { puts("Network service not running"); return 0; }
    const char *s = conf_get(&st, "STATE", "?");
    if (strcmp(s, "connected") && strcmp(s, "wired")) { puts("Time sync needs a network connection"); return 0; }
    int fd = open("/tmp/dsomod-net/ntp_now", O_WRONLY | O_CREAT, 0644);
    if (fd < 0) { puts("Network service not running"); return 0; }
    close(fd);
    net_poke();
    const char *srv = conf_get(&nc, "NTP_SERVER", "");
    if (srv[0]) printf("Time sync with %.40s started\n", srv);
    else puts("Time sync started");
    return 0;
}

/* System > USB Beep: pbeep.c in phoenix reads the file at every beep */
static int usb_beep(const char *v)
{
    conf_t c = { 0 };
    conf_load(&c, SOUND_CONF);
    if (!strcmp(v, "0") || !strcmp(v, "1")) {
        conf_set(&c, "USB_BEEP", v);
        if (conf_save(&c, SOUND_CONF, "# dsomod: beeps (dsomod native usb-beep)\n")) { puts("USB beep: cannot save the setting"); return 1; }
    } else if (*v) { fputs("usage: dsomod native usb-beep [0|1]\n", stderr); return 2; }
    puts(!strcmp(conf_get(&c, "USB_BEEP", "1"), "0") ? "USB beep: off" : "USB beep: with Utility > Sound");
    return 0;
}

int cmd_native(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "open-menu")) return open_screen(MENU_REQUEST, "dsomod menu");
    if (!strcmp(c, "open-la")) return open_screen(LA_REQUEST, "Logic Analyzer");
    if (!strcmp(c, "open-boot")) return open_screen(BOOT_REQUEST, "boot menu");
    if (!strcmp(c, "open-cam")) return open_screen(CAM_REQUEST, "Camera");
    if (!strcmp(c, "usb"))       return usb_list();
    if (!strcmp(c, "net-info"))  return net_info();
    if (!strcmp(c, "network"))   return network(argc > 2 ? argv[2] : "", NULL, "enable", "disable");
    if (!strcmp(c, "web-server")) return network(argc > 2 ? argv[2] : "", "web", "1", "0");
    if (!strcmp(c, "time-sync")) return time_sync();
    if (!strcmp(c, "usb-beep"))  return usb_beep(argc > 2 ? argv[2] : "");
    if (!strcmp(c, "adapters"))  return adapter_report();
    if (!strcmp(c, "quick-save")) return wave_save_bg(0);
    if (!strcmp(c, "save-wav"))   return wave_save_bg(1);
    if (!strcmp(c, "flash"))     return flash_info(argc > 2 && !strcmp(argv[2], "-v"));
    if (!strcmp(c, "logger")) {
        const char *v = argc > 2 ? argv[2] : "";
        if (!strcmp(v, "1")) return logger_start();
        if (!strcmp(v, "0")) return logger_stop();
    }
    if (!strcmp(c, "logger-every")) return logger_set_every(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "bode"))      return bode_switch(argc > 2 ? argv[2] : "");
    if (!strcmp(c, "bode-range")) return bode_set_range(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "meter"))     return meter_start(argc > 2 ? argv[2] : "lcr");
    if (!strcmp(c, "sdr"))       return sdr_start(0);
    if (!strcmp(c, "rtl"))       return sdr_start(1);
    if (!strcmp(c, "tv"))        return tv_start();
    if (!strcmp(c, "dab"))       return dab_start();
    if (!strcmp(c, "curve"))     return curve_switch(argc > 2 ? argv[2] : "");
    if (!strcmp(c, "curve-r"))   return curve_set_r(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "segments"))  return seg_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "ext"))       return ext_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "plugin-meas")) return plugin_meas_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "harmonics")) return harm_switch(argc > 2 ? argv[2] : "");
    if (!strcmp(c, "arb-slot"))  return arb_native("slot", argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "arb-shape")) return arb_native("shape", argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "arb-capture")) return arb_native("capture", NULL);
    if (!strcmp(c, "arb-usb"))   return arb_native("usb", NULL);
    fprintf(stderr, "dsomod native open-menu | open-la | open-cam | open-boot | usb | net-info | network 0|1 | adapters | usb-beep 0|1 | time-sync | quick-save | save-wav | flash [-v] | logger 0|1 | logger-every N | bode 0|1 | bode-range N | curve 0|1 | curve-r OHMS | meter lcr|sweep|part|volt | segments 0|N | ext 0|1 | plugin-meas 0|1 | harmonics 0|1|2 | arb-slot N | arb-shape S | arb-capture | arb-usb\n");
    return 2;
}
