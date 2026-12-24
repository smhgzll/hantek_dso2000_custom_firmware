/* saver.h - the screen savers (docs/SCREENSAVER.md): saver.c decides when one
 * comes and runs it, saver_draw.c has the pictures, weather.c the weather. */
#pragma once
#include "dsomod.h"
#include <stdint.h>
#include <time.h>

#define SAVER_CONF_HEAD "# dsomod: the screen saver (docs/SCREENSAVER.md)\n"

/* ------------------------------------------------------------ the weather */
#define WX_DAYS 5
typedef struct {
    char city[48];
    time_t at;                         /* when it was fetched, by the scope's clock; 0: there is none */
    int temp, feels;                   /* 1/10 degree Celsius */
    int hum, wind;                     /* %, km/h */
    int code;                          /* WMO's number */
    int rise, set;                     /* minutes since midnight; -1 not known */
    int n;
    struct { int wd, code, hi, lo; } day[WX_DAYS];    /* today first; wd 0 = Sunday */
} weather_t;

typedef struct { int clouds, rain, snow, fog, storm; const char *text; } wx_kind_t;    /* 0 .. 3 each */
wx_kind_t wx_kind(int code);

int  wx_parse(const char *json, weather_t *w);                 /* 0 ok */
int  wx_load(weather_t *w);                                    /* the last one that was fetched; 0 ok */
int  wx_city(char *name, size_t n, int *lat10, int *lon10);    /* 1: one is set; 1/10 degree */
int  wx_city_set(const char *name, char *msg, size_t n);       /* asks for its place; "": none any more. 0 ok */
int  wx_fetch(char *msg, size_t n);                            /* 0 ok */

/* ------------------------------------------------------------ the pictures */
enum { SV_FLIP, SV_DIAL, SV_WEATHER, SV_WINTER, SV_SCOPE, SV_N, SV_MIX = SV_N };
extern const char *const SV_ID[SV_N + 1], *const SV_NAME[SV_N + 1];

typedef struct {
    int clock;                         /* 0: the scope's clock is not set */
    int year, mon, day, wd;            /* mon 1 .. 12, wd 0 = Sunday */
    int h, m, s, ms;
    int h12, fahr;                     /* the settings */
    int wx;                            /* w is there */
    weather_t w;
    char note[96];                     /* a line for the user, "" none */
} sv_now_t;

int  sv_open(fb_t *fb, int face, const sv_now_t *now, uint32_t seed);   /* draws it all; 0 ok */
int  sv_frame(const sv_now_t *now, int64_t ms);                          /* what has moved; how many ms until the next one */
void sv_hint(const char *text);                                          /* a line at the bottom, NULL: away */
void sv_close(void);
extern int sv_pixels;                                                    /* went to the LCD with the last frame */
