/* cam.h - a USB camera (microscope) on the front port: its driver and its
 * pictures (cam.c), the screen (cam_ui.c). docs/CAMERA.md */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define CAM_DIR   "/etc/dsomod/pictures"          /* saved without a USB stick */
#define CAM_KEEP  40                              /* so many of them at most: the flash is small */
#define CAM_LOG   "/tmp/dsomod-cam.log"
#define CAM_LAST  "/etc/dsomod/cam-last.log"      /* a copy: the camera may stand where the WiFi adapter was */

/* what is plugged in */
typedef struct {
    int there;                    /* 1: a camera (USB video class) */
    int other;                    /* 1: something that is none (a hub does not count) */
    int vid, pid, speed;          /* of the camera, or of the other thing; Mbit/s */
    char port[16], name[48];
} cam_usb_t;
void cam_look(cam_usb_t *u);

enum { CC_BRIGHT, CC_CONTRAST, CC_COLOR, CC_MAINS, CC_N };
typedef struct { int have, lo, hi, def; } cam_ctl_t;

#define CAM_BUFS 4
typedef struct {
    int fd;                       /* -1: closed */
    int w, h;
    double rate;                  /* pictures a second it was asked for */
    int nbuf, held;               /* held: the buffer that cam_next() gave, -1 none */
    struct { void *p; size_t n; } b[CAM_BUFS];
    cam_ctl_t ctl[CC_N];
    /* since it was opened */
    unsigned got, flagged, passed;        /* pictures; with an error of the driver's; not shown, a newer one was there */
    uint64_t bytes;
} cam_t;

int  cam_driver(char *err, size_t el);            /* loads the modules; 0 ok */
void cam_driver_off(void);
#define CAM_PLACES 4
int  cam_place(int k);                            /* a buffer for 1024 bytes in the USB controller, k: 0 .. CAM_PLACES - 1; 0 ok */
int  cam_node(char *path, size_t n);              /* the camera's /dev/video*; 0 ok */
int  cam_open(cam_t *c, const char *node, char *err, size_t el);
void cam_close(cam_t *c);
/* the newest picture: 1 (its bytes until the next call), 0 none within ms, -1 it is gone */
int  cam_next(cam_t *c, int ms, const uint8_t **d, size_t *n);
void cam_set(cam_t *c, int ctl, int v);           /* CC_MAINS: 0, 1 (50 Hz), 2 (60 Hz); the others 0 .. 100 % */
int  cam_get(const cam_t *c, int ctl);

void cam_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void cam_log_system(void);                        /* what the kernel says of USB and the camera */
int  cam_usb_trouble(void);                       /* the last thing at the port: 1 did not answer, 2 took too much power */
void cam_log_keep(void);                          /* the log into the flash */

int  cam_save(const uint8_t *d, size_t n, char *msg, size_t ml);       /* on the USB stick, else CAM_DIR; 0 ok */
int  cam_to_usb(char *msg, size_t ml);            /* those of CAM_DIR to the USB stick; 0 ok */

/* cam_job.c */
int   cmd_cam(int argc, char **argv);
int   cam_busy(void);
void  cam_stop(void);
char *cam_json(void);                             /* GET /api/cam, malloc'd */
int   cam_tell(const char *what, char *msg, size_t ml);        /* freeze, live, save, zoom1 .., turn, close; 0 ok */
uint8_t *cam_file(const char *name, size_t *n);   /* a picture saved in the scope, NULL name: the last one from the camera; malloc'd */
