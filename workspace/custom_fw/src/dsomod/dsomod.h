/* dsomod - on-device tools for the Hantek DSO2x1x (Allwinner F1C100s/F1C200s)
 * Shared declarations. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#ifndef DSOMOD_VERSION
#define DSOMOD_VERSION "dev"
#endif

#define CONF_DIR      "/etc/dsomod"
#define MAIN_CONF     CONF_DIR "/dsomod.conf"
#define OC_CONF       CONF_DIR "/oc.conf"
#define OC_PENDING    CONF_DIR "/oc_pending"
#define COLORS_CONF   CONF_DIR "/colors.conf"
#define FEATURES_CONF CONF_DIR "/features.conf"  /* experimental features (features.c) */
#ifndef SHARE_DIR                /* -DSHARE_DIR=... for a build on a PC */
#define SHARE_DIR     "/usr/share/dsomod"
#endif
#define USB_ROOT      "/mnt/udisk"
#define MENU_REQUEST  "/tmp/dsomod_menu_request"   /* watcher opens the menu (native.c) */
#define LA_REQUEST    "/tmp/dsomod_la_request"     /* watcher opens "dsomod la screen" */
#define CAM_REQUEST   "/tmp/dsomod_cam_request"    /* watcher opens "dsomod cam screen" */
#define BOOT_REQUEST  "/tmp/dsomod_boot_request"   /* watcher opens "dsomod bootkey menu" */
#define TERM_REQUEST  "/tmp/dsomod_term_request"   /* watcher opens "dsomod term" (usbkeys.c: Ctrl+Alt+T) */
/* while the process whose number is in this file lives, USB keyboards are its
 * own: usbkeys.c lets them go and presses no panel keys (term_ui.c) */
#define USBKEYS_DIR   "/tmp/dsomod-usbkeys"
#define USBKEYS_RAW   USBKEYS_DIR "/raw"
#define FONT_W        8     /* font8x16.h glyph size */
#define FONT_H        16

/* ------------------------------------------------------------------ conf.c */
typedef struct { char key[32]; char val[96]; } kv_t;
typedef struct { kv_t kv[48]; int n; } conf_t;
int         conf_load(conf_t *c, const char *path);          /* 0 ok */
int         conf_save(const conf_t *c, const char *path, const char *header);
const char *conf_get(const conf_t *c, const char *k, const char *def);
long        conf_int(const conf_t *c, const char *k, long def);
void        conf_set(conf_t *c, const char *k, const char *v);
/* The scope's LCD is wired with red and blue swapped: the panel shows
 * framebuffer XRGB 0x00ffff as yellow (phoenix's CH1). dsomod keeps colours
 * as the panel shows them and swaps at the framebuffer (fb.c, web.c, phook.c).
 * PANEL_RB_SWAP=0 in dsomod.conf turns that off (default 1). */
int         panel_rb_swap(void);
static inline uint32_t rb_swap(uint32_t c)
{
    return (c & 0xff00ff00u) | (c >> 16 & 0xffu) | (c & 0xffu) << 16;
}
void        conf_set_int(conf_t *c, const char *k, long v);
int         conf_codes(const conf_t *c, const char *k, const char *def, int *out, int max);

/* ------------------------------------------------------------------ fb.c */
typedef struct {
    int fd, w, h, bpp, stride;
    uint8_t *mem; size_t len;
    uint32_t *back;              /* XRGB8888 back buffer, w*h */
    int tty_fd;
} fb_t;
int  fb_open(fb_t *fb, const char *dev);
void fb_close(fb_t *fb);
void fb_flush(fb_t *fb);
void fb_flush_rows(fb_t *fb, int y, int h);      /* only these rows */
void fb_flush_part(fb_t *fb, int x, int y, int w, int h);
void fb_put(fb_t *fb, int x, int y, int w, int h, const void *px, int stride);    /* pixels in the LCD's own format, past the back buffer */
void fb_fill(fb_t *fb, int x, int y, int w, int h, uint32_t rgb);
void fb_rect(fb_t *fb, int x, int y, int w, int h, uint32_t rgb);
int  fb_text(fb_t *fb, int x, int y, const char *s, uint32_t rgb, int scale);
int  fb_textf(fb_t *fb, int x, int y, uint32_t rgb, int scale, const char *fmt, ...);

/* ------------------------------------------------------------------ input.c */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_OTHER,
       K_PTR };                               /* the mouse, in a spot of the screen: input_t's hit, ptr */
/* panel[i]: fds[i] is the scope's front panel ("afg3050_kbd"), which has its
 * own key map (PANEL_*); last_panel: the last input_raw() event came from it */
typedef struct { int fds[16]; int panel[16]; int n; int map[7][8]; int nmap[7];
                 int pmap[7][8]; int npmap[7]; int last_panel;
                 int rep_lo, rep_hi;             /* panel keys that repeat while they are held (0: none) */
                 int held, reps; long long held_ms;      /* the one that is held, how often it came again */
                 struct mouse *mouse;            /* input_mouse(); the last event of it: */
                 int hit, ptype, pbtn, px, py;   /* spot, PTR_DOWN ..., button, place */
                 int pwheel, ptwice;             /* wheel steps (> 0: away from you), a double click */
                 int held_by, steps; } input_t;
#define PANEL_NAME       "afg3050_kbd"
#define PANEL_KNOB_FIRST 37     /* encoder detents: EV_KEY 37..52, value 0 only */
#define PANEL_KNOB_LAST  52
int  input_open(input_t *in, const conf_t *c);
void input_close(input_t *in);
/* the mouse, for a screen of dsomod's (the whole LCD is its own). Spots are
 * named while it is drawn (input_spots() first). In input_wait() a click on an
 * input_spot_key() is that key (K_*, or K_OTHER with the raw code), one on an
 * input_spot() K_PTR with in->hit = its id (> 0), as is the wheel over it and
 * a drag that began there; the right button is K_BACK, the wheel elsewhere
 * K_UP and K_DOWN */
void input_mouse(input_t *in);
void input_spots(input_t *in);
void input_spot(input_t *in, int x, int y, int w, int h, int id);
void input_spot_key(input_t *in, int x, int y, int w, int h, int key, int raw);
int  input_mouse_there(const input_t *in);       /* one is plugged in and works here */
#define IN_PTR 0x100                             /* input_raw(): *type of a mouse event (ptype ... are set) */
/* waits up to timeout_ms; returns K_* and raw code (if raw != NULL) */
int  input_wait(input_t *in, int timeout_ms, int *raw);
int  input_raw(input_t *in, int timeout_ms, int *type, int *code, int *value);
void input_grab(input_t *in, int on);
int  input_is_knob(const input_t *in, int code);   /* for the last input_raw() event */
int  input_panel_action(input_t *in, int code);    /* K_* of a front panel key (PANEL_*) */
void input_settle(input_t *in, int max_ms);        /* wait for all keys up, flush */

/* ------------------------------------------------------------------ oc.c */
typedef struct { int n, k, m, p, locked, enabled; uint32_t raw; } pll_t;
int  oc_hw_ok(void);                     /* 1 = real suniv hw, 0 = simulate */
int  oc_read(pll_t *cpu, pll_t *ddr);
int  pll_mhz(const pll_t *p);
int  oc_set_cpu_n(int n, void (*log)(const char *));
int  oc_set_ddr_n(int n, void (*log)(const char *));
int  cmd_oc(int argc, char **argv);
#define CPU_N_STOCK 16
#define DDR_N_STOCK 12
#define CPU_N_MAX   31
#define DDR_N_MAX   20
typedef struct { const char *name; int cpu_n, ddr_n; const char *what; } oc_profile_t;
#define OC_NPROFILES   3                 /* stock, mild, strong */
#define OC_TRIAL_BOOTS 3                 /* trial starts after a change */
extern const oc_profile_t oc_profiles[OC_NPROFILES];
const char *oc_profile_of(int cpu_n, int ddr_n);   /* a profile's name or "custom" */
int  oc_save_boot(conf_t *c, int cpu_n, int ddr_n);/* for every start (stock: off); 0 ok */

/* ------------------------------------------------------------------ hw.c */
int  hw_is_suniv(void);
#define EE_SERIAL_OFF 8                    /* serial number field in the EEPROM */
#define EE_SERIAL_LEN 16
int  eeprom_dump(const char *bus, int addr, const char *out, int len);
int  eeprom_read(const char *bus, int addr, unsigned char *buf, int len);
int  eeprom_write(const char *bus, int addr, const unsigned char *img, int len, int check);
int  read_file(const char *path, char *buf, size_t len);
uint32_t zcrc32(uint32_t crc, const uint8_t *p, size_t n);   /* zlib's crc32 (kflash.c) */
int  sysinf_get(const char *key, char *out, size_t len);
/* 1: Model= names a C model (DSO2C10, DSO2C15), which has no signal
 * generator; 0 for the D models and when the model cannot be read */
int  model_no_gen(char *model, size_t len);
void klog(const char *fmt, ...);
/* pkgguard.c: one package or recovery command at a time, board checks
 * (docs/RECOVERY.md B9, B14, B15) */
int  pkg_lock(const char *who);          /* 0 go on (dropped at exit), 1 busy */
int  cmd_pkgguard(int argc, char **argv);/* dsomod lock ... | preflight ... */
int  file_exists(const char *p);
void phoenix_stop(void);                 /* and keep it stopped (PHOENIX_STOPPED) */
void phoenix_start(void);
/* this process's /proc/self/oom_score_adj (-1000..1000); children inherit
 * it. dsomod watch runs at OOM_WATCHER, phoenix and the rest at 0 */
void oom_adj(int v);
#define OOM_WATCHER (-900)

/* ------------------------------------------------------------------ watchdog.c */
#define PHOENIX_STOPPED "/tmp/dsomod_phoenix_stopped"   /* stopped on purpose */
#define SAFE_MODE_FILE  "/tmp/dsomod-safe-mode"         /* nograb.so: no hooks */
#define TOAST_FILE      "/tmp/dsomod-toast"             /* nograb.so shows it as a toast */
#define MENU_SYNC_FILE  "/tmp/dsomod-menusync"          /* nograb.so: choice items read their state again */
#define WATCHDOG_LOG    CONF_DIR "/watchdog.log"
#define CRASH_FILE      CONF_DIR "/crash.txt"      /* what phoenix was doing when it crashed (pcrash.c); .old: the one before */
/* safe mode at boot (dsomod-boot, bootkey.c, docs/RECOVERY.md): this start
 * runs phoenix without LD_PRELOAD and without dsomod's services */
#define SAFEBOOT_FILE   "/tmp/dsomod-safeboot"
#define BOOT_OK         "/tmp/dsomod-boot-ok"           /* dsomod-boot: this start is confirmed */
#define BOOT_GUARD      "/usr/sbin/dsomod-boot"         /* the boot counter (60-dsomod) */
#define NOMODS_FILE     "/tmp/dsomod-nomods"            /* also no other mods */
int  cmd_bootkey(int argc, char **argv);  /* bootkey.c: boot key check, boot menu */
void boot_safe_now(const char *why);      /* safe mode now: services off, phoenix without LD_PRELOAD */
int  cmd_safe(int argc, char **argv);     /* dsomod safe ... = dsomod-boot safe ... */
int  cmd_boot(int argc, char **argv);     /* dsomod boot ... = dsomod-boot ... */
int  phoenix_pid(void);
void wd_init(conf_t *cf);
void wd_poll(void);
void hang_init(conf_t *cf);                /* hang.c: a phoenix that runs but no longer works */
int  hang_poll(int pid, char *why, int len);  /* 1 = hung (HANG_SECS without work) */
int  cmd_watchdog(int argc, char **argv);
int  cmd_crash(int argc, char **argv);
int  crash_brief(char *text, size_t n, int max_age);  /* "2026-12-30 14:02, SIGSEGV at phoenix 0x5b574"; 0: none (as new) */
int  toast_post(const char *text);       /* message for phoenix's toast (menuext.c) */
int  menu_sync(void);                    /* a job changed a choice item's state file itself */

/* ------------------------------------------------------------------ kflash.c */
int  cmd_kernel(int argc, char **argv);
int  cmd_dtb(int argc, char **argv);     /* device tree partition */
int  cmd_part(int argc, char **argv);    /* partitions, read only */

/* ------------------------------------------------------------------ rfs.c */
int  cmd_rootfs(int argc, char **argv);  /* root file system from a backup's tar */

/* ------------------------------------------------------------------ colors.c */
typedef struct { const char *name; uint32_t rgb; } named_color_t;
typedef struct {
    const char *key, *label;
    uint32_t stock;                      /* phoenix's own colour */
    const named_color_t *choices; int n;
} color_slot_t;
extern const color_slot_t COLOR_SLOTS[];
extern const int N_COLOR_SLOTS;
int         colors_get(const conf_t *c, int slot, uint32_t *rgb);  /* 1 = set, else stock */
int         colors_save(const conf_t *c);
const char *colors_name(int slot, uint32_t rgb, int set, char *buf, size_t n);
int         cmd_colors(int argc, char **argv);
int         cmd_theme(int argc, char **argv);      /* theme.c, docs/THEME_SPECIFICATION.md */
int         theme_engine_set(const char *v);       /* ENGINE= in theme.conf: stock, dsomod, theme */
int         cmd_bench(int argc, char **argv);      /* bench.c, docs/BENCHMARKS.md */
int         cmd_splash(int argc, char **argv);     /* splash.c, docs/SPLASH.md */

/* ------------------------------------------------------------------ web.c */
#define WEB_PASSWORD_FILE CONF_DIR "/web_password"
#define WEB_USER "admin"                 /* web page and SSH (passwd.c) */
#define WEB_DEFAULT_PASSWORD "admin"     /* until a new one is set: see web.c */
#define WEB_PASSWORD_MIN 6
#define WEB_PASSWORD_MAX 63
void        web_password_get(char *out, size_t n);
int         web_password_is_default(void);
const char *web_password_check(const char *pw);   /* NULL = ok, else why not */
int         web_password_set(const char *pw);     /* + SSH user admin; 0 = ok */
int  cmd_web(int argc, char **argv);

/* ------------------------------------------------------------------ scpi.c */
#define SCPI_NOSOCK  (-1)                /* no nograb.so SCPI socket */
#define SCPI_TIMEOUT (-2)
#define SCPI_FAIL    (-3)
#define SCPI_MAX_ANSWER (16u << 20)
int  scpi_call(const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms);
int  scpi_open(void);                    /* fd, or SCPI_NOSOCK */
int  scpi_ask(int fd, const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms);
int  scpi_ask_block(int fd, const char *head, const void *data, size_t dlen,
                    char **out, size_t *outlen, int timeout_ms);
const char *scpi_strerror(int rc);
/* a job that borrows the generator switches modulation and burst off and puts
 * its saved answers back: "OFF" must not be sent then, because either switch's
 * OFF ends the other mode as well */
static inline int dds_off(const char *cmd, const char *val)
{
    return (!strcmp(cmd, ":DDS:WAVE:MODE") || !strcmp(cmd, ":DDS:BURSt:SWITch")) && !strncmp(val, "OFF", 3);
}
int  scpi_available(void);
int  cmd_scpi(int argc, char **argv);
/* network SCPI (web.c's port 5025, one process per connection): the
 * password, docs/SECURITY.md. scpi_net_begin once per connection, then
 * scpi_net_filter for each command line: 0 = send it to phoenix as it is;
 * 1 = handled here, *ans (malloc'd, ends in '\n') or NULL to send back */
#define SCPI_AUTH_CONF CONF_DIR "/scpi_auth.conf"
void scpi_net_begin(uint32_t peer_be);
int  scpi_net_filter(const char *cmd, size_t len, char **ans, size_t *an);
int  cmd_scpi_password(int argc, char **argv);

/* ------------------------------------------------------------------ netacl.c */
/* NET_ALLOW in network.conf: the addresses that may use the network services */
#define NET_ACL_MAX  32                  /* entries */
#define NET_ACL_TEXT 512                 /* the setting's text */
typedef struct {
    uint32_t net[NET_ACL_MAX], mask[NET_ACL_MAX];   /* host byte order */
    int n, given, bad;                   /* valid entries; entries written; skipped */
    char text[NET_ACL_TEXT];
} net_acl_t;
int  net_allow_ok(uint32_t addr_be);     /* sin_addr.s_addr; 1 = may connect */
int  net_allow_text(char *out, size_t n);   /* the list in use; 0 = none (everyone) */
int  net_acl_parse(const char *s, net_acl_t *acl, char *err, size_t el);   /* -1: skipped entries */
int  net_acl_ok(const net_acl_t *acl, uint32_t addr_be);
int  cmd_net_allow(int argc, char **argv);
int  cmd_net_gate(int argc, char **argv);    /* inetd-style gate for SSH (netacl.c) */

/* ------------------------------------------------------------------ passwd.c */
int  cmd_ssh_user(int argc, char **argv);
int  cmd_password(int argc, char **argv);

/* the SCPI password (scpi.c) as a "$5$" hash; pw_random: readable characters */
int  pw_hash(const char *pw, char *out, size_t n);       /* random salt; 0 ok */
int  pw_hash_ok(const char *pw, const char *hash);       /* 1: the password */
int  pw_equal(const char *a, const char *b);             /* constant time */
int  pw_random(char *out, int n);                        /* out[n + 1]; 0 ok */
int  sha256_file(const char *path, char hex[65]);          /* 0 ok */

/* ------------------------------------------------------------------ report.c */
#define REPORT_FILE "/tmp/dsomod-report.hooks"   /* nograb.so's boot report (phook.c) */
int  cmd_report(int argc, char **argv);

/* ------------------------------------------------------------------ native.c */
int  cmd_native(int argc, char **argv);

/* ------------------------------------------------------------------ gencal.c */
int  cmd_gencal(int argc, char **argv);
int  gencal_read(double *a, double *b);

/* ------------------------------------------------------------------ cal.c */
int  cmd_cal(int argc, char **argv);       /* channel calibration, read only (docs/CALIBRATION.md) */
/* ------------------------------------------------------------------ calcheck.c */
int  cal_check(int argc, char **argv);    /* dsomod cal check: against a reference, writes nothing */
int  cal_resp(int argc, char **argv);     /* dsomod cal resp: frequency response, external generator */

/* ------------------------------------------------------------------ term_ui.c */
int  cmd_term(int argc, char **argv);      /* a shell on the screen (docs/TERMINAL.md) */
int  cmd_top(int argc, char **argv);       /* top.c: the processes */
int  cmd_fetch(int argc, char **argv);     /* fetch.c: the mark and what this scope is */

/* ------------------------------------------------------------------ ntp.c */
int  cmd_ntp(int argc, char **argv);
int  cmd_usb_eject(int argc, char **argv);

/* ------------------------------------------------------------------ clock.c (clock.h) */
int  cmd_clock(int argc, char **argv);   /* time, time zone, RTC module */

/* ------------------------------------------------------------------ mqtt.c */
int  cmd_mqtt(int argc, char **argv);    /* experimental feature MQTT (docs/MQTT.md) */
/* A records of host from resolv.conf's servers (a static binary cannot use
 * getaddrinfo: it loads the scope's own NSS libraries); how many, 0 with err */
int  dns_lookup(const char *host, uint32_t *out, int max, char *err, size_t errlen);

/* ------------------------------------------------------------------ ovl.c */
/* the overlay in phoenix's wave area: overlay.h (types), povl.c (drawing) */
uint32_t ovl_now(void);
int  cmd_overlay(int argc, char **argv);

/* ------------------------------------------------------------------ la.c */
#define LA_MAX_SAMPLES (32 << 20)
enum { LA_PH_FIRMWARE, LA_PH_WAIT, LA_PH_CAPTURE, LA_PH_MEMORY };       /* progress phases */
/* the kinds of analyzer; LA_KINGST (la_kingst.h) and LA_SLOGIC (la_slogic.h) are experimental */
enum { LA_FX2, LA_KINGST, LA_SLOGIC };
typedef struct {
    char port[32];                       /* sysfs name, e.g. "1-1.5" */
    uint16_t vid, pid;
    int busnum, devnum, speed, lafw;     /* lafw: fx2lafw (Kingst: Kingst's firmware) is running */
    int kind;                            /* LA_FX2 .. */
    const char *name, *fw;
} la_dev_t;
typedef struct { uint8_t lvl_mask, lvl_val, rise, fall, edge; } la_trig_t;
typedef struct {
    uint32_t rate, samples;
    int pre_pct, timeout_s;              /* timeout_s 0: wait for the trigger forever */
    la_trig_t trig;
    uint32_t pre_samples;                /* > 0: samples before the trigger (instead of pre_pct) */
    int auto_ms;                         /* > 0: no trigger this long: take the next sample (res.forced) */
    int low;                             /* 1: beside phoenix (the lanes): few transfers, not before the other programs */
} la_cfg_t;
typedef struct {
    uint32_t n, trig;                    /* samples, index of the trigger sample */
    int triggered, high_speed;
    int stopped;                         /* the analyzer stopped: read too slowly */
    int gap;                             /* (with stopped) it went on, but samples are missing after these */
    int forced;                          /* auto_ms ran out: the trigger sample is not a trigger */
    unsigned fw_major, fw_minor, revid;
    double secs_read, read_rate;         /* samples/s, from the first to the last transfer */
    uint64_t bytes_read;
    uint32_t rate;                       /* the sample rate used (not every analyzer has the one asked for) */
    double held_ms, used_ms;             /* the reserve (la_read.h), and the most of it that was ever needed */
    int late;                            /* (with stopped) 1: the reserve ran out, the scope was busy too long; 0: the USB port was too slow */
    int tries;                           /* captures it took (la_capture_again) */
    char dev[96];
} la_res_t;
/* la.conf's keys for the reading, for "dsomod la set" and docs/LOGIC_ANALYZER.md */
typedef struct { int reserve_ms, prepare, keep_mb, again, priority, gaps; } la_opt_t;
void la_options(la_opt_t *o);
/* the highest rate this scope reads without a loss: what la_speed() found */
typedef struct { uint32_t ok, bad; double secs, used, held; int tested; } la_speed_t;
extern const uint32_t la_rates[];
extern const int la_nrates;
int  la_find(la_dev_t *list, int max);
int  la_rate_ok(uint32_t rate);
int  la_plugged(void);                   /* the kind of the analyzer plugged in, -1 none */
const char *la_hint(void);               /* none, but a device that could be one: what to do; or NULL */
int  la_kingst_missing(void);            /* 1: not all of Kingst's files are in /etc/dsomod/kingst */
int  la_rate_fits(int kind, uint32_t rate);     /* rate exact on that kind of analyzer */
typedef void (*la_tell_t)(void *ctx, const char *what, int percent);
/* the LA1010's files from the USB stick: ready made, or out of KingstVIS (a minute): count */
int  la_kingst_import(la_tell_t tell, void *ctx, char *msg, size_t n);
int  la_parse_trigger(const char *s, la_trig_t *t);
void la_trigger_text(const la_trig_t *t, char *out, size_t n);
/* 0 ok, 1 no trigger in time, -1 error (err; res->stopped: res->n samples came
 * before it). progress returns 0 to go on, LA_ENOUGH to end with the samples
 * that are there (before the trigger: to cancel), anything else to cancel */
#define LA_ENOUGH 2
int  la_capture(const la_cfg_t *cfg, uint8_t *buf, la_res_t *res,
                int (*progress)(void *ctx, int phase, uint64_t got), void *ctx,
                char *err, size_t el);
/* the same; without a trigger it starts again when samples were lost, AGAIN times (la.conf) */
int  la_capture_again(const la_cfg_t *cfg, uint8_t *buf, la_res_t *res,
                      int (*progress)(void *ctx, int phase, uint64_t got), void *ctx, char *err, size_t el);
/* captures without a trigger at one rate after the other, each secs long or what room samples hold; tell
 * hears the rate before each one. 0: s->ok is the highest that lost nothing (0: none did), -1: err */
int  la_speed(uint8_t *buf, uint32_t room, double secs, la_speed_t *s, void (*tell)(void *ctx, uint32_t rate, double secs),
              int (*progress)(void *ctx, int phase, uint64_t got), void *ctx, char *err, size_t el);
int  la_save(const char *path, const uint8_t *buf, const la_res_t *r, uint32_t rate,
             char *err, size_t el);       /* .sr .vcd .csv, else raw */
extern int (*la_save_tell)(int percent);  /* called while a .sr file is written, non-zero stops; NULL: none */
int  la_usb_name(char *path, size_t n);  /* next /mnt/udisk/dsomod_la_NNN.sr */
void la_activity(const uint8_t *buf, uint32_t n, uint32_t edges[8]);
int  la_max_samples(void);
uint32_t la_room(uint32_t held);         /* samples that fit when phoenix does not run and held bytes are given back */
int  la_lock(void);                      /* fd, -1: the analyzer is in use */
int  la_busy(void);                      /* another process holds it */
void la_unlock(void);                    /* free it before exit (the web, after a capture) */
int  cmd_la(int argc, char **argv);
int  la_screen(void);                    /* la_ui.c */
int  cmd_la_lanes(int argc, char **argv);   /* la_lanes.c: D0..D7 in phoenix's wave area */
int  lanes_running(void);
int  lanes_start(void);
int  lanes_stop(int quiet);
void lanes_close(void);
int  lanes_yield(int lock_fd);           /* la_lock(): ask the lanes to step aside */
void lanes_resume(void);                 /* la_unlock(): they may go on in 3 s */
int  lanes_paused(void);

/* ------------------------------------------------------------------ la_decode.c */
enum { LA_DEC_OFF, LA_DEC_UART, LA_DEC_I2C, LA_DEC_SPI };
enum { LA_ANN_DATA, LA_ANN_ADDR, LA_ANN_START, LA_ANN_STOP, LA_ANN_ERROR };
typedef struct {
    int proto;
    int uart_ch; uint32_t baud;          /* 8N1, idle high */
    int scl, sda;
    int clk, mosi, miso, cs, spi_mode;   /* cs, miso < 0: not used */
} la_dec_cfg_t;
typedef struct {
    uint32_t s, e;                       /* first and last sample */
    uint16_t value;                      /* the byte (I2C address: with R/W bit) */
    uint8_t row, kind;                   /* row: the channel it is drawn on */
    char text[10];
} la_ann_t;
/* where a decoder stands: all 0 before the first sample */
typedef struct {
    uint32_t i;                          /* the next sample; the capture's length: done */
    uint32_t high, bstart;
    uint16_t v;
    uint8_t state, bits, sync;
} la_dst_t;
struct lav_sum;                          /* la_view.h: where nothing changes is skipped; NULL: every sample */
/* goes on from *st and leaves it where it stopped: at the end, or after max
 * annotations. Their number, or -1 (err) */
int  la_decode_from(const la_dec_cfg_t *c, const uint8_t *buf, uint32_t n, uint32_t rate, la_dst_t *st,
                    const struct lav_sum *q, la_ann_t *out, int max, char *err, size_t el);
/* from the first sample: number of annotations, or -1 (err: e.g. too few samples per bit) */
int  la_decode(const la_dec_cfg_t *c, const uint8_t *buf, uint32_t n, uint32_t rate,
               la_ann_t *out, int max, char *err, size_t el);
int  la_parse_decoder(const char *s, la_dec_cfg_t *c);   /* "uart:2:115200" ... */
void la_dec_from_conf(const conf_t *c, la_dec_cfg_t *d); /* la.conf: the screen's decoder */
#define LA_CONF CONF_DIR "/la.conf"          /* the Logic Analyzer screen's and the lanes' settings */
int  cmd_la_decode(int argc, char **argv);

/* ------------------------------------------------------------------ usbkeys.c */
int  cmd_display(int argc, char **argv);
int  cmd_usbkeys(int argc, char **argv);
int  panel_key_code(const char *name);   /* web.c: "f1", "multi+" ... -> evdev code, -1 */

/* ------------------------------------------------------------------ usbport.c */
int  cmd_usbport(int argc, char **argv);
int  usbport_console_installed(void);
int  usbport_console_enabled(void);
const char *usbport_net_mode(void);      /* USB_NET: "0", "ecm", "rndis" */

/* ------------------------------------------------------------------ wave.c */
int  cmd_wave(int argc, char **argv);
int  usb_mounted(void);                  /* a stick at USB_ROOT */
int  wave_fetch_mem(char **buf, size_t *len, char *err, size_t errn);   /* header + samples */
#define WAVE_HDR 128
/* the record piece by piece: put(ctx, NULL, size) first, then the bytes */
typedef int (*wave_put_fn)(void *ctx, const void *p, size_t n);
int  wave_fetch(wave_put_fn put, void *ctx, size_t *total, char *err, size_t errn);
/* a record read with wave_fetch_mem: its header, and where its samples are */
typedef struct {
    double fs, tdiv, vdiv[2];            /* Sa/s; s/div; V/div with the probe */
    int    off[2];                       /* position, ADC codes */
    int    on[2], non;                   /* channels on */
    int    run, trig;                    /* header bytes 29, 30, as sent */
    size_t n;                            /* samples per channel */
    const int8_t *d;                     /* 2000-byte blocks, taking turns */
} wave_hdr_t;
int  wave_parse(const char *buf, size_t len, wave_hdr_t *w, char *err, size_t errn);
static inline int8_t wave_at(const wave_hdr_t *w, int ch, size_t i)   /* ch 0, 1; i < n */
{
    size_t b = i / 2000 * (size_t)w->non + (w->non == 2 ? (size_t)ch : 0);
    return w->d[b * 2000 + i % 2000];
}

/* a record read as Quick Fetch reads it (wave.c) */
typedef struct {
    double fs, vdiv[2];                  /* Sa/s; V/div with the probe */
    int    off[2];                       /* position, ADC codes */
    int    n;                            /* samples per channel */
    int8_t *x[2];                        /* NULL: channel off */
} rec_t;
int  wave_record(rec_t *r, char *err, size_t errn);
void wave_record_free(rec_t *r);
int  wave_save_bg(int wav);              /* Quick Save / Save WAV from the menu */

/* -------------------------------------------------------------- features.c */
typedef struct { const char *name, *title, *where; } feature_t;
extern const feature_t g_features[];
extern const int g_nfeatures;
const feature_t *feature_find(const char *name);
int  feature_on(const char *name);       /* FEATURE_<NAME>=1 */
int  feature_set(const char *name, int on);
int  cmd_feature(int argc, char **argv);

/* ------------------------------------------------------------------ dsp.c */
#define HARM_MAX         10              /* harmonics up to H10 */
#define HARM_CLIP        124             /* |code| at or above: clipped */
#define HARM_MIN_PERIODS 6.0
#define HARM_NYQ         0.45            /* harmonics measured below 0.45 fs */
enum { HARM_OK, HARM_NOSIG, HARM_FEW };
typedef struct {
    int    err;                          /* HARM_* */
    double f0, periods;                  /* Hz; periods in the record */
    double a1;                           /* fundamental, codes (peak) */
    int    kmax;                         /* highest harmonic measured */
    double dbc[HARM_MAX + 1];            /* H2..Hkmax, dB below the fundamental */
    int    below[HARM_MAX + 1];          /* within 6 dB of the noise floor */
    double thd, thdn, thd_floor;         /* ratios */
    double floor_dbc;                    /* noise in one harmonic's measurement */
    int    pp, clipped;                  /* codes; clipped samples */
} harm_t;
double dsp_est_freq(const int8_t *x, int n, double fs);   /* 0: none */
int    harm_analyze(const int8_t *x, int n, double fs, harm_t *h);

/* ------------------------------------------------------------------ harm.c */
int  cmd_harmonics(int argc, char **argv);
int  harm_switch(const char *v);         /* Math > Harmonics: 0 off, 1 CH1, 2 CH2 */

int  harm_busy(void);
void harm_close(void);

/* ----------------------------------------------------------------- views.c */
/* one screen at a time in the wave area */
enum { VIEW_SPECTRUM = 1, VIEW_BODE = 2, VIEW_CURVE = 4, VIEW_HARM = 8, VIEW_SEG = 16, VIEW_LANES = 32, VIEW_METER = 64, VIEW_SDR = 128, VIEW_CAM = 256, VIEW_TV = 512, VIEW_DAB = 1024, VIEW_SAVER = 2048 };
/* While a job has phoenix's settings changed for its own use, between reading
 * them and putting them back: phoenix does not save them (pkey.c), so a
 * power-off in between leaves the user's. Ends with the process as well. */
#define SETTINGS_LENT "/tmp/dsomod-lent"
void settings_lent(int on);
void view_take(unsigned me);             /* tell the others to stop; does not wait, prints nothing */
#define VIEW_WAIT_MS 12000
const char *view_wait(unsigned me, int ms);   /* in me's job: until they have; NULL, or who has not */
const char *view_open(void);             /* one that is open now (not the screen saver), NULL: none */

/* ----------------------------------------------------------------- saver.c */
/* the screen savers (saver.h, docs/SCREENSAVER.md) */
int  cmd_saver(int argc, char **argv);
int  saver_on(void);                        /* one is on the screen now */
int  saver_show(void);                   /* from the menu */
int  saver_busy(void);
#define WEB_MEASURES "/tmp/dsomod-web.meas"   /* touched while the web page or a program there reads measurements or records */
void saver_close(void);
int  saver_watch(int pressed);           /* the watcher's idle time; 1: it wants to see the keys */
char *saver_json(void);                  /* GET /api/saver, malloc'd */
int  saver_set(const char *name, const char *value, char *msg, size_t n);   /* POST /api/saver; 0 ok */

/* ------------------------------------------------------------------ spec.c */
/* the spectrum analyzer (spec.h, docs/SPECTRUM_ARCHITECTURE.md) */
int  cmd_spectrum(int argc, char **argv);
int  spec_scpi(const char *cmd, size_t len, char **ans, size_t *an);   /* 1: a :SPECtrum command */
char *spec_json(void);                   /* GET /api/spec, malloc'd */
int  spec_post(const char *key, const char *val, char *msg, size_t ml);   /* POST /api/spec */
int  spec_busy(void);                    /* the job runs */
void spec_close(void);                   /* views.c: off, prints nothing (and so the other *_close) */
int  spec_tg_busy(void);                 /* its tracking generator owns the generator */

/* ----------------------------------------------------------------- meter.c */
/* the LCR meter and the voltmeter, on the whole LCD (docs/METER.md) */
int  cmd_meter(int argc, char **argv);
int  meter_start(const char *what);      /* "lcr", "volt": from the menu */
int  meter_busy(void);
void meter_close(void);

/* --------------------------------------------------------------- sdr_job.c */
/* the receiver, on the whole LCD (docs/SDR.md) */
int  cmd_sdr(int argc, char **argv);
int  sdr_start(int rtl);                 /* from the menu; rtl: an RTL-SDR stick is the source */
int  cmd_rtl_test(int argc, char **argv);        /* rtl_test.c */
int  sdr_busy(void);
void sdr_close(void);
char *sdr_json(void);                    /* GET /api/sdr, malloc'd */
int  sdr_tell(const char *name, const char *v, char *msg, size_t ml);   /* a setting or "do"; 0 ok, else msg */

/* ---------------------------------------------------------------- dab_job.c */
/* the digital radio stations that are on the air, on the whole LCD (docs/DAB.md) */
int  cmd_dab(int argc, char **argv);
int  dab_start(void);                    /* from the menu */
int  dab_busy(void);
void dab_close(void);
#define DAB_EAR "/tmp/dsomod-dab.ear"    /* its time: when a web page last took a piece of the sound */
char *dab_json(void);                    /* GET /api/dab, malloc'd */
int  dab_tell(const char *name, const char *v, char *msg, size_t ml);   /* a setting; 0 ok, else msg */

/* ---------------------------------------------------------------- tv_job.c */
/* the analog TV, on the whole LCD (docs/TV.md) */
int  cmd_tv(int argc, char **argv);
int  tv_start(void);                     /* from the menu */
int  tv_busy(void);
void tv_close(void);
char *tv_json(void);                     /* GET /api/tv, malloc'd */
int  tv_tell(const char *name, const char *v, char *msg, size_t ml);    /* a setting; 0 ok, else msg */

/* ------------------------------------------------------------------ bode.c */
int  cmd_bode(int argc, char **argv);
int  bode_switch(const char *v);         /* Wave Gen > Bode Plot Off/On */
int  bode_set_range(const char *v);
int  bode_busy(void);                    /* a sweep is running */
void bode_hide(void);                    /* a finished sweep's plot goes */
void bode_close(void);

/* ----------------------------------------------------------------- curve.c */
int  cmd_curve(int argc, char **argv);
int  curve_switch(const char *v);        /* Wave Gen > Curve Tracer Off/On */
int  curve_set_r(const char *v);         /* Wave Gen > Curve R (ohms) */
int  curve_busy(void);                   /* the curve tracer runs */
void curve_close(void);

/* ------------------------------------------------------------------- seg.c */
#define SEG_DIR "/tmp/dsomod-seg"        /* NNN.bin (phoenix's record files), index */
#define SEG_STATE "/tmp/dsomod-seg.state" /* SHOWN (the item), PID, WANT, COUNT, RUNNING, ERROR */
int  cmd_segments(int argc, char **argv);
int  seg_switch(const char *v);          /* Acquire > Segments: 0 or a count */
int  seg_busy(void);
void seg_close(void);
int  panel_press(const char *name);      /* web.c: one press of a front panel key */

/* ------------------------------------------------------------------ ext.c */
#define EXT_STATE "/tmp/dsomod-ext.state" /* SHOWN (the item), PID, HELLO, ERROR */
#define EXT_READ  "/tmp/dsomod-ext.read"  /* the job's last READ?: wall ms, the line */
int  cmd_ext(int argc, char **argv);
int  ext_switch(const char *v);          /* Utility > Ext Module Off/On */
int  ext_busy(void);                     /* the readings are shown */
/* one command of the module protocol, its answer line (may be "ERR ...");
 * 0, or -1 with err (no link, no answer) */
int  ext_ask(const char *cmd, char *ans, size_t an, char *err, size_t el);
typedef struct { char name[16], value[24], unit[12]; } ext_reading_t;
int  ext_parse(const char *line, ext_reading_t *r, int max);   /* READ?'s answer */
void ext_link(char *out, size_t n);      /* EXT_LINK: "usb" or "tcp:HOST:PORT" */

/* --------------------------------------------------------------- plugin.c */
#define PLUGIN_DIR     CONF_DIR "/plugins"                 /* one folder per plugin */
#define PLUGINS_CONF   CONF_DIR "/plugins.conf"            /* PLUGIN_<NAME>=1: on */
#define PLUGIN_UPLOAD  "/tmp/dsomod-plugin/upload.tar"     /* web.c: the page's upload */
#define PLUGMEAS_STATE "/tmp/dsomod-plugmeas.state"        /* SHOWN (the item), PID, ERROR */
int  cmd_plugin(int argc, char **argv);
int  plugin_on(const char *name);
int  plugin_install(const char *src, int enable, char *msg, size_t ml);   /* 0 ok */
int  plugin_enable(const char *name, int on, char *msg, size_t ml);
int  plugin_remove(const char *name, char *msg, size_t ml);
/* EVENT for the plugins that want it, in the background (returns at once) */
void plugin_event(const char *ev, const char *arg);
/* the installed plugins, sorted by name, for the dsomod menu (ui.c) */
typedef struct { char name[25], version[16], title[64], desc[96], problem[112]; int on; } plugin_info_t;
int  plugin_infos(plugin_info_t *out, int max);
/* ":PLUGin:NAME:..." -> 1 and the plugin's answer (malloc'd); 2: no such
 * plugin that is on, an "ERR ..." answer for a query; 0: not :PLUGin (or the
 * feature is off) */
int  plugin_scpi(const char *cmd, size_t len, char **ans, size_t *an);
int  plugin_meas_switch(const char *v);  /* Measure > Plugin Meas Off/On */
int  plugin_meas_busy(void);
char *plugin_json(void);                 /* GET /api/plugins, malloc'd */
int  plugin_web_file(const char *name, const char *rel, char *path, size_t n);   /* 0: path is it */

/* ------------------------------------------------------------------ arb.c */
int  cmd_arb(int argc, char **argv);
int  arb_native(const char *what, const char *v);   /* the Wave Gen items */
/* web.c's /api/arb: slots as 8192 bytes (u16 LE, 2048 = 0 V) */
int  arb_shape_at(int i, const char **key, const char **name, const char **what);
int  arb_menu_slot(void);                /* Arb Slot's value */
int  arb_busy(void);                     /* the menu's job is running */
int  arb_slot_get(int n, uint8_t *b, char *desc, size_t dn, int *mine);
int  arb_render(const char *shape, const char *expr, int raw, uint8_t *b, int *clipped,
                char *err, size_t el);
int  arb_put(int slot, const uint8_t *b, const char *name, char *msg, size_t mn);

/* ------------------------------------------------------------------ logger.c */
int  cmd_logger(int argc, char **argv);
int  logger_start(void);
int  logger_running(void);
int  logger_stop(void);
int  logger_set_every(const char *v);

/* ------------------------------------------------------------------ ui.c */
int  cmd_menu(int argc, char **argv);
int  cmd_keytest(int argc, char **argv);
int  cmd_watch(int argc, char **argv);
int  cmd_showlog(int argc, char **argv);
