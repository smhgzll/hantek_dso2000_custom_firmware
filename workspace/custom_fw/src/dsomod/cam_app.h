/* cam_app.h - Utility > Apps > Camera: what the job (cam_job.c) and its
 * screen (cam_ui.c) share. docs/CAMERA.md */
#pragma once
#include "cam.h"
#include "mui.h"

#define PX 14                             /* the picture: 640 x 480, at the left */
#define PW 640
#define PH 480
#define BAR 40                            /* the bar over its top, while it is there */
#define FOOT 34                           /* the line of a message, over its bottom */

enum { CS_NONE, CS_START, CS_LIVE, CS_FAIL };
enum { MS_CAM_PIC = 90 };                 /* a click on the picture */
typedef struct {
    int state;
    cam_usb_t usb;
    int driver;                           /* 0 not loaded, 1 loaded, -1 there is none for this kernel */
    int w, h;                             /* the camera's picture */
    double fps;
    int frozen, zoom, turn;               /* zoom: 1, 2, 4 */
    int bar;                              /* the bar is shown */
    char why[160];                        /* CS_FAIL, CS_START: what is the matter */
    char msg[120];
    int msg_kind;                         /* 0 a hint, 1 good, 2 a warning, 3 an error */
    menu_t m;
} cam_view_t;

/* the part of the picture that nothing covers: the lines y0 .. y1 - 1; those
 * from hole0 to hole1 - 1 only up to column hole_w */
typedef struct { int y0, y1, hole0, hole1, hole_w; } cam_win_t;
void cui_window(const cam_view_t *v, cam_win_t *w);
void cui_draw(const cam_view_t *v);       /* all but the picture; without one (not CS_LIVE) all of it */
void cui_bar(const cam_view_t *v);        /* only the bar at the top */
void cui_spots(mouse_t *m, const cam_view_t *v);
