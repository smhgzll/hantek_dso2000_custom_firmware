/* dsomod - on-device tools for the Hantek DSO2x1x (Allwinner F1C100s/F1C200s)
 * Shared declarations. */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifndef DSOMOD_VERSION
#define DSOMOD_VERSION "dev"
#endif

#define CONF_DIR      "/etc/dsomod"
#define MAIN_CONF     CONF_DIR "/dsomod.conf"
#define OC_CONF       CONF_DIR "/oc.conf"
#define OC_PENDING    CONF_DIR "/oc_pending"
#define COLORS_CONF   CONF_DIR "/colors.conf"
#define SHARE_DIR     "/usr/share/dsomod"
#define USB_ROOT      "/mnt/udisk"
#define MENU_REQUEST  "/tmp/dsomod_menu_request"   /* watcher opens the menu (native.c) */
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
void fb_fill(fb_t *fb, int x, int y, int w, int h, uint32_t rgb);
void fb_rect(fb_t *fb, int x, int y, int w, int h, uint32_t rgb);
int  fb_text(fb_t *fb, int x, int y, const char *s, uint32_t rgb, int scale);
int  fb_textf(fb_t *fb, int x, int y, uint32_t rgb, int scale, const char *fmt, ...);

/* ------------------------------------------------------------------ input.c */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_OTHER };
/* panel[i]: fds[i] is the scope's front panel ("afg3050_kbd"), which has its
 * own key map (PANEL_*); last_panel: the last input_raw() event came from it */
typedef struct { int fds[16]; int panel[16]; int n; int map[7][8]; int nmap[7];
                 int pmap[7][8]; int npmap[7]; int last_panel; } input_t;
#define PANEL_NAME       "afg3050_kbd"
#define PANEL_KNOB_FIRST 37     /* encoder detents: EV_KEY 37..52, value 0 only */
#define PANEL_KNOB_LAST  52
int  input_open(input_t *in, const conf_t *c);
void input_close(input_t *in);
/* waits up to timeout_ms; returns K_* and raw code (if raw != NULL) */
int  input_wait(input_t *in, int timeout_ms, int *raw);
int  input_raw(input_t *in, int timeout_ms, int *type, int *code, int *value);
void input_grab(input_t *in, int on);
int  input_is_knob(const input_t *in, int code);   /* for the last input_raw() event */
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

/* ------------------------------------------------------------------ hw.c */
int  hw_is_suniv(void);
#define EE_SERIAL_OFF 8                    /* serial number field in the EEPROM */
#define EE_SERIAL_LEN 16
int  eeprom_dump(const char *bus, int addr, const char *out, int len);
int  eeprom_read(const char *bus, int addr, unsigned char *buf, int len);
int  eeprom_write(const char *bus, int addr, const unsigned char *img, int len, int check);
int  read_file(const char *path, char *buf, size_t len);
int  sysinf_get(const char *key, char *out, size_t len);
void klog(const char *fmt, ...);
int  file_exists(const char *p);
void phoenix_stop(void);                 /* and keep it stopped (PHOENIX_STOPPED) */
void phoenix_start(void);

/* ------------------------------------------------------------------ watchdog.c */
#define PHOENIX_STOPPED "/tmp/dsomod_phoenix_stopped"   /* stopped on purpose */
#define SAFE_MODE_FILE  "/tmp/dsomod-safe-mode"         /* nograb.so: no hooks */
#define TOAST_FILE      "/tmp/dsomod-toast"             /* nograb.so shows it as a toast */
#define WATCHDOG_LOG    CONF_DIR "/watchdog.log"
int  phoenix_pid(void);
void wd_init(conf_t *cf);
void wd_poll(void);
int  cmd_watchdog(int argc, char **argv);
int  toast_post(const char *text);       /* message for phoenix's toast (menuext.c) */

/* ------------------------------------------------------------------ kflash.c */
int  cmd_kernel(int argc, char **argv);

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
const char *scpi_strerror(int rc);
int  scpi_available(void);
int  cmd_scpi(int argc, char **argv);

/* ------------------------------------------------------------------ passwd.c */
int  cmd_ssh_user(int argc, char **argv);
int  cmd_password(int argc, char **argv);

/* ------------------------------------------------------------------ native.c */
int  cmd_native(int argc, char **argv);

/* ------------------------------------------------------------------ gencal.c */
int  cmd_gencal(int argc, char **argv);

/* ------------------------------------------------------------------ ntp.c */
int  cmd_ntp(int argc, char **argv);

/* ------------------------------------------------------------------ usbkeys.c */
int  cmd_usbkeys(int argc, char **argv);
int  panel_key_code(const char *name);   /* web.c: "f1", "multi+" ... -> evdev code, -1 */

/* ------------------------------------------------------------------ usbport.c */
int  cmd_usbport(int argc, char **argv);
int  usbport_console_installed(void);
int  usbport_console_enabled(void);
const char *usbport_net_mode(void);      /* USB_NET: "0", "ecm", "rndis" */

/* ------------------------------------------------------------------ wave.c */
int  cmd_wave(int argc, char **argv);
int  wave_quick_save_bg(void);

/* ------------------------------------------------------------------ ui.c */
int  cmd_menu(int argc, char **argv);
int  cmd_keytest(int argc, char **argv);
int  cmd_watch(int argc, char **argv);
int  cmd_showlog(int argc, char **argv);
