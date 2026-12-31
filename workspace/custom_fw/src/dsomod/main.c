/* dsomod - multi-call tool for the Hantek DSO2x1x custom firmware */
#include "dsomod.h"
#include "cam.h"
#include "instr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmd_eeprom(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "-";
    const char *bus = argc > 2 ? argv[2] : "/dev/i2c-0";
    int addr = argc > 3 ? (int)strtol(argv[3], NULL, 0) : 0x50;
    int n = eeprom_dump(bus, addr, out, 256);
    if (n < 0) return 1;
    fprintf(stderr, "%d bytes from %s@0x%02x -> %s\n", n, bus, addr, out);
    return 0;
}

/* dsomod eeprom-write FILE [--check]: only this scope's own image (hw.c) */
static int cmd_eeprom_write(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: dsomod eeprom-write FILE [--check]\n"); return 1; }
    int check = argc > 2 && !strcmp(argv[2], "--check");
    if (!check && pkg_lock("eeprom-write")) return 1;
    unsigned char img[257];
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    int n = (int)fread(img, 1, sizeof img, f);
    fclose(f);
    return eeprom_write("/dev/i2c-0", 0x50, img, n, check);
}

static int cmd_info(void)
{
    char m[32], s[32];
    sysinf_get("Model", m, sizeof m); sysinf_get("Serial", s, sizeof s);
    printf("dsomod %s\nmodel=%s serial=%s\nsuniv_hw=%d\n", DSOMOD_VERSION, m, s, hw_is_suniv());
    char *a[] = { "oc", "status" };
    return cmd_oc(2, a);
}

static void usage(void)
{
    fprintf(stderr,
        "dsomod %s - Hantek DSO2x1x custom firmware tool\n\n"
        "  dsomod menu [--no-stop]   on-screen menu (stops phoenix unless --no-stop)\n"
        "  dsomod term [--no-stop]   a shell on the scope's screen, with a USB keyboard\n"
        "                            (docs/TERMINAL.md; also Ctrl+Alt+T)\n"
        "  dsomod watch              daemon: opens the menu on hotkey / USB trigger file\n"
        "  dsomod display on|off|status   the scope's display, whatever is on it; any key: on\n"
        "  dsomod usbkeys            daemon: USB keyboards and mice work the front panel\n"
        "  dsomod usbport [console|ecm|rndis|usbtmc]\n"
        "                            back USB port: serial console OR network (not both)\n"
        "  dsomod la [screen | capture -r RATE -n N -t TRIG -o FILE|--usb]\n"
        "                            USB logic analyzer (FX2, Kingst LA1010, SLogic8 U2), D0..D7\n"
        "  dsomod overlay [text LINE...|clear|show|selftest]\n"
        "                            text and graphs in phoenix's wave area\n"
        "  dsomod logger [start|stop|status|every N|run]\n"
        "                            the screen's measurements -> CSV on the USB stick\n"
        "  dsomod bode [start|stop|status|range N|run [-f F1] [-t F2] [-n PPD]]\n"
        "                            Bode plot with the generator: CH1 in, CH2 out\n"
        "  dsomod meter lcr|sweep|part|volt|off|status|set NAME VALUE|do save|again|zoom-in|zoom-out\n"
        "                            LCR meter, impedance graph, part tester (generator and one resistor), voltmeter\n"
        "  dsomod sdr on|off|status|set NAME VALUE|do best|next|prev|scan\n"
        "  dsomod rtl ...  (the same with an RTL-SDR stick)|test [SECONDS]\n"
        "                            a receiver: FM with RDS, AM, SSB, CW; the sound on the web page\n"
        "  dsomod dab on|off|status|set NAME VALUE\n"
        "                            the digital radio stations (DAB, DAB+) that are on the air, a station's sound\n"
        "                            on the web page (docs/DAB.md)\n"
        "  dsomod saver show|off|status|city NAME|set NAME VALUE\n"
        "                            screen savers: clocks, weather, a winter night (docs/SCREENSAVER.md)\n"
        "  dsomod tv on|off|status|set NAME VALUE|play FILE|bench FILE\n"
        "                            an analog PAL TV (VHF E2-E12) at CH1 or CH2, the picture on the LCD,\n"
        "                            the sound on the web page\n"
        "  dsomod cam screen|off|status|log|do freeze|live|save|zoom1|zoom2|zoom4|turn|close\n"
        "                            a USB microscope camera on the front port, live on the LCD\n"
        "  dsomod harmonics [ch1|ch2|off|status|run [-c 1|2] [-n COUNT]]\n"
        "                            THD, THD+N and harmonics 2-10 of a channel, live\n"
        "  dsomod spectrum on|ch1|ch2|both|off | status | keys | set KEY VALUE ... | get KEY | do ACTION\n"
        "                            spectrum analyzer (feature SPECTRUM, docs/SPECTRUM_ARCHITECTURE.md)\n"
        "  dsomod arb [status|shapes|write N SHAPE|-e EXPR|-f FILE|capture N|export N FILE|show N]\n"
        "                            arbitrary waveforms for the generator's ARB1-ARB4\n"
        "  dsomod oc [status|profile [NAME [boot]]|test [SECS]|boot|stock|cpu N|ddr N]\n"
        "                            overclock: profiles stock/mild/strong, stability test\n"
        "  dsomod keytest [secs] [--stop]  print input key codes (for dsomod.conf);\n"
        "                            --stop: pause phoenix, which grabs the keypad\n"
        "  dsomod eeprom-dump [out|-] [bus] [addr]\n"
        "  dsomod eeprom-write FILE [--check]  put this scope's own EEPROM image back\n"
        "  dsomod gencal [show] | compute REF HI LO | set A B | reset\n"
        "                            signal generator calibration (docs/GENCAL.md)\n"
        "  dsomod cal [show|short]   channel calibration: cali.dat, gnd.dat, EEPROM gains;\n"
        "                            read only (docs/CALIBRATION.md)\n"
        "  dsomod cal check CH REF [sine] [--limit PCT]\n"
        "                            the channel against a known DC, sine or 0 V at each V/div\n"
        "  dsomod cal resp CH [VPP] [--points N] [--profile NAME]\n"
        "                            the channel's frequency response: an external generator's sine,\n"
        "                            its frequency changed by hand (docs/CALIBRATION.md)\n"
        "  dsomod showlog [title]    show stdin as a log on the screen\n"
        "  dsomod kernel info|check FILE|backup FILE|flash FILE [--backup F]... [--backup-once F]\n"
        "  dsomod dtb info|check FILE|backup FILE|flash FILE [--backup F]...   device tree partition\n"
        "  dsomod part info | compare NAME FILE   flash partitions (read only)\n"
        "  dsomod rootfs check|apply [--list F] [--extras|--remove-extras] < TAR\n"
        "                            root file system from a backup (docs/RESTORE.md)\n"
        "  dsomod colors [show | set CH1|CH2|MATH|GRID|BG RRGGBB|stock | reset]\n"
        "                            display colours (phoenix shows them after a restart)\n"
        "  dsomod theme [list] | set ID | wave W | grid G | perf P | engine E | check FILE | ...\n"
        "                            display themes (docs/THEME_SPECIFICATION.md)\n"
        "  dsomod splash [status] | on | off | show   the boot splash (docs/SPLASH.md)\n"
        "  dsomod web [-p PORT] [-P PIDFILE]\n"
        "                            web page: live screen, front panel, colours\n"
        "                            (dsomod-net starts it when the network is up)\n"
        "  dsomod ssh-user           SSH login \"admin\" with the web page's password\n"
        "  dsomod password [NEW|-]   login of the web page and SSH user admin: state, or set it\n"
        "  dsomod ntp [--set] [--server HOST] [--tz TZ]\n"
        "                            time from an NTP server; --set sets the clock\n"
        "  dsomod mqtt run|info|status|switch 0|1|set KEY VALUE|import FILE\n"
        "                            MQTT client (experimental feature MQTT, docs/MQTT.md)\n"
        "  dsomod scpi ['CMD'...]    SCPI to the scope app (no args: commands from stdin)\n"
        "  dsomod net-allow [ADDR...]  NET_ALLOW: who may use the web page, SCPI and SSH\n"
        "  dsomod scpi-password [status] | set NEW|- | random | web | off\n"
        "                            password for SCPI over the network (port 5025)\n"
        "  dsomod phoenix-restart    restart the scope app (reloads colours, menu items)\n"
        "  dsomod phoenix-stop|phoenix-start   stop it (the watchdog leaves it stopped) / start it\n"
        "  dsomod watchdog           phoenix watchdog settings and its log\n"
        "  dsomod crash [old|clear]  where phoenix crashed the last time (the time before; forget both)\n"
        "  dsomod toast 'TEXT'       show TEXT as phoenix's message (one line, ~60 chars)\n"
        "  dsomod wave [--wav] [FILE|-]|--usb  the waveform record, fast (docs/QUICK_FETCH.md);\n"
        "                            --wav: as a WAV file (CH1 left, CH2 right)\n"
        "  dsomod feature [list] | on NAME | off NAME\n"
        "                            experimental features (docs/EXPERIMENTAL.md)\n"
        "  dsomod curve start|stop|status|r OHMS|run [-r OHMS] [-n N] [-o FILE]\n"
        "                            curve tracer (experimental feature CURVE)\n"
        "  dsomod segments start N|stop|status|save|run N\n"
        "                            one record per trigger (experimental feature SEGMENTS)\n"
        "  dsomod segments jitter [1|2] [--fall] [--at SAMPLE] [-v]\n"
        "                            how far the edge moves between those records (docs/TRIGGER.md)\n"
        "  dsomod trig pattern [1|2 X|H|L|R|F|D] | qualify zin|zout|m5|m20|off | vdiv [band|volts|stock] | status\n"
        "                            trigger additions (docs/TRIGGER.md)\n"
        "  dsomod smooth [1|2 off|low|peak|edge [1-5] | 1|2 level N | 1|2 spikes off|low|medium|high]\n"
        "                            smoothing of a channel's trace (docs/SMOOTHING.md)\n"
        "  dsomod fft [average off|2|4|8|16|32|64|128 | math integer|phoenix]\n"
        "                            the FFT of the Math menu: average of several frames (docs/FIXES.md)\n"
        "  dsomod save [picture png|bmp]\n"
        "                            the format of the pictures on the USB stick (docs/FIXES.md)\n"
        "  dsomod ext status|read|ask COMMAND...|devices|show 0|1|run\n"
        "                            an ESP32/RP2040 module (experimental feature EXT)\n"
        "  dsomod plugin [list]|info|install|remove|enable|disable|event|scpi|measure\n"
        "                            plugins (experimental feature PLUGINS)\n"
        "  dsomod clock [tz [ZONE]|save|set MS [ZONE]]\n"
        "                            the clock, its time zone and an RTC module (docs/CLOCK.md)\n"
        "  dsomod native open-menu|usb|net-info|network 0|1|web-server 0|1|time-sync|quick-save|save-wav|flash [-v]\n"
        "                            what dsomod's items in phoenix's menus run\n"
        "  dsomod report [-v|short]   which of nograb.so's hooks are on in phoenix, and why\n"
        "                            not (docs/PHOENIX_HOOKS.md)\n"
        "  dsomod safe [status|on|off|once]   safe mode: no dsomod in phoenix, no services\n"
        "  dsomod boot [status|log|...]       boot counter, safe mode, recovery (dsomod-boot)\n"
        "  dsomod lock take WHO [PID] [--wait SECS] | drop [PID] | status\n"
        "                            one package or recovery command at a time\n"
        "  dsomod preflight [--model-optional] [--room PATH KB]...\n"
        "                            what the packages check first (docs/RECOVERY.md B14)\n"
        "  dsomod bench [renderer|now|spectrum] [SECONDS]\n"
        "                            phoenix's CPU time and memory with each renderer,\n"
        "                            or with the spectrum analyzer off and on\n"
        "  dsomod top [-d SECONDS | -b [-n TIMES]]\n"
        "                            what runs on the scope: processor, memory, end a program\n"
        "  dsomod fetch              the dsomod mark and a few lines about this scope\n"
        "  dsomod info\n", DSOMOD_VERSION);
}

/* The commands dsomod runs need sbin (reboot, ifconfig, the flash tools), and
 * phoenix, the web server and the packages inherit dsomod's PATH. An SSH
 * session's (dropbear) is only /usr/bin:/bin. The caller's order stays. */
static void full_path(void)
{
    static const char *const dirs[] = { "/sbin", "/usr/sbin", "/bin", "/usr/bin" };
    const char *old = getenv("PATH");
    char p[1024], probe[1060], want[16];
    if (!old || strlen(old) > sizeof p - 64) old = "";
    snprintf(p, sizeof p, "%s", old);
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        snprintf(probe, sizeof probe, ":%s:", p);
        snprintf(want, sizeof want, ":%s:", dirs[i]);
        if (strstr(probe, want)) continue;
        size_t n = strlen(p);
        snprintf(p + n, sizeof p - n, "%s%s", n ? ":" : "", dirs[i]);
    }
    setenv("PATH", p, 1);
}

int main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 2; }
    full_path();
    const char *c = argv[1];
    argc--; argv++;
    /* inside the Terminal the screen is taken */
    if (getenv("DSOMOD_TERM") && !strcmp(getenv("DSOMOD_TERM"), "screen") &&
        (!strcmp(c, "menu") || !strcmp(c, "term") || (!strcmp(c, "la") && argc > 1 && !strcmp(argv[1], "screen")))) {
        fprintf(stderr, "dsomod %s needs the screen: leave the Terminal first (exit)\n", c);
        return 1;
    }
    if (!strcmp(c, "menu"))        return cmd_menu(argc, argv);
    if (!strcmp(c, "term"))        return cmd_term(argc, argv);
    if (!strcmp(c, "watch"))       return cmd_watch(argc, argv);
    if (!strcmp(c, "oc"))          return cmd_oc(argc, argv);
    if (!strcmp(c, "keytest"))     return cmd_keytest(argc, argv);
    if (!strcmp(c, "eeprom-dump")) return cmd_eeprom(argc, argv);
    if (!strcmp(c, "eeprom-write")) return cmd_eeprom_write(argc, argv);
    if (!strcmp(c, "lock") || !strcmp(c, "preflight")) return cmd_pkgguard(argc, argv);
    if (!strcmp(c, "gencal"))      return cmd_gencal(argc, argv);
    if (!strcmp(c, "cal"))         return cmd_cal(argc, argv);
    if (!strcmp(c, "ntp"))         return cmd_ntp(argc, argv);
    if (!strcmp(c, "usb-eject"))   return cmd_usb_eject(argc, argv);
    if (!strcmp(c, "clock"))       return cmd_clock(argc, argv);
    if (!strcmp(c, "mqtt"))        return cmd_mqtt(argc, argv);
    if (!strcmp(c, "display"))     return cmd_display(argc, argv);
    if (!strcmp(c, "usbkeys"))     return cmd_usbkeys(argc, argv);
    if (!strcmp(c, "usbport"))     return cmd_usbport(argc, argv);
    if (!strcmp(c, "la"))          return cmd_la(argc, argv);
    if (!strcmp(c, "overlay"))     return cmd_overlay(argc, argv);
    if (!strcmp(c, "logger"))      return cmd_logger(argc, argv);
    if (!strcmp(c, "bode"))        return cmd_bode(argc, argv);
    if (!strcmp(c, "meter"))       return cmd_meter(argc, argv);
    if (!strcmp(c, "sdr") || !strcmp(c, "rtl")) return cmd_sdr(argc, argv);
    if (!strcmp(c, "tv"))          return cmd_tv(argc, argv);
    if (!strcmp(c, "dab"))         return cmd_dab(argc, argv);
    if (!strcmp(c, "saver"))       return cmd_saver(argc, argv);
    if (!strcmp(c, "cam"))         return cmd_cam(argc, argv);
    if (!strcmp(c, "harmonics"))   return cmd_harmonics(argc, argv);
    if (!strcmp(c, "spectrum"))    return cmd_spectrum(argc, argv);
    if (!strcmp(c, "arb"))         return cmd_arb(argc, argv);
    if (!strcmp(c, "info"))        return cmd_info();
    if (!strcmp(c, "top"))         return cmd_top(argc, argv);
    if (!strcmp(c, "fetch"))       return cmd_fetch(argc, argv);
    if (!strcmp(c, "showlog"))     return cmd_showlog(argc, argv);
    if (!strcmp(c, "kernel"))      return cmd_kernel(argc, argv);
    if (!strcmp(c, "dtb"))         return cmd_dtb(argc, argv);
    if (!strcmp(c, "part"))        return cmd_part(argc, argv);
    if (!strcmp(c, "rootfs"))      return cmd_rootfs(argc, argv);
    if (!strcmp(c, "colors"))      return cmd_colors(argc, argv);
    if (!strcmp(c, "theme"))       return cmd_theme(argc, argv);
    if (!strcmp(c, "bench"))       return cmd_bench(argc, argv);
    if (!strcmp(c, "splash"))      return cmd_splash(argc, argv);
    if (!strcmp(c, "web"))         return cmd_web(argc, argv);
    if (!strcmp(c, "ssh-user"))    return cmd_ssh_user(argc, argv);
    if (!strcmp(c, "password"))    return cmd_password(argc, argv);
    if (!strcmp(c, "scpi"))        return cmd_scpi(argc, argv);
    if (!strcmp(c, "net-allow"))   return cmd_net_allow(argc, argv);
    if (!strcmp(c, "net-gate"))    return cmd_net_gate(argc, argv);
    if (!strcmp(c, "scpi-password")) return cmd_scpi_password(argc, argv);
    if (!strcmp(c, "native"))      return cmd_native(argc, argv);
    if (!strcmp(c, "report"))      return cmd_report(argc, argv);
    if (!strcmp(c, "phoenix-restart")) { phoenix_stop(); phoenix_start(); return 0; }
    if (!strcmp(c, "phoenix-stop"))    { phoenix_stop(); return 0; }
    if (!strcmp(c, "phoenix-start"))   { if (!phoenix_pid()) phoenix_start(); return 0; }
    if (!strcmp(c, "watchdog"))        return cmd_watchdog(argc, argv);
    if (!strcmp(c, "crash"))           return cmd_crash(argc, argv);
    if (!strcmp(c, "bootkey"))         return cmd_bootkey(argc, argv);
    if (!strcmp(c, "safe"))            return cmd_safe(argc, argv);
    if (!strcmp(c, "boot"))            return cmd_boot(argc, argv);
    if (!strcmp(c, "wave"))            return cmd_wave(argc, argv);
    if (!strcmp(c, "feature"))         return cmd_feature(argc, argv);
    if (!strcmp(c, "curve"))           return cmd_curve(argc, argv);
    if (!strcmp(c, "segments"))        return cmd_segments(argc, argv);
    if (!strcmp(c, "trig"))            return cmd_trig(argc, argv);
    if (!strcmp(c, "smooth"))          return cmd_smooth(argc, argv);
    if (!strcmp(c, "fft"))             return cmd_fft(argc, argv);
    if (!strcmp(c, "save"))            return cmd_save(argc, argv);
    if (!strcmp(c, "ext"))             return cmd_ext(argc, argv);
    if (!strcmp(c, "plugin"))          return cmd_plugin(argc, argv);
    if (!strcmp(c, "toast"))           return argc > 1 ? -toast_post(argv[1]) : 2;   /* argv[0] = "toast" */
    if (!strcmp(c, "version"))     { puts(DSOMOD_VERSION); return 0; }
    usage();
    return 2;
}
