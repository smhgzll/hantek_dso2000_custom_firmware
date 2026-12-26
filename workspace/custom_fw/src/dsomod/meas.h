/* meas.h - phoenix's automatic measurements through nograb.so's "#MEAS"
 * (pscpi.c), read by logger.c's meas_read; used by the logger and MQTT */
#ifndef MEAS_H
#define MEAS_H
#include <stdint.h>

#define MEAS_CH    5                     /* CH1-CH4, Math */
#define MEAS_ITEMS 32                    /* the order of :MEASure:CHANnel<n>:ITEM? names */
#define MEAS_SLOTS 32

/* the measurements on the screen, in their order: channel and item */
typedef struct { int n; uint8_t ch[MEAS_SLOTS], item[MEAS_SLOTS]; } meas_slots_t;

typedef struct {
    int status;                          /* 1 values, 0 measurements off, 2 no new frame, -1 no answer */
    double v[MEAS_CH][MEAS_ITEMS];
    uint32_t mask[MEAS_CH];              /* bit i: item i was computed */
    meas_slots_t slots;
} meas_t;

extern const char *const meas_item_name[MEAS_ITEMS];   /* as phoenix shows them */
extern const char *const meas_item_unit[MEAS_ITEMS];
extern const char *const meas_ch_name[MEAS_CH];

void meas_read(meas_t *m);               /* one "#MEAS" (no item masks asked for) */
/* the same, and phoenix is to work out these items too (a bit each, NULL: none), on the
 * screen or not. It goes on doing so until it starts again */
void meas_read_items(meas_t *m, const uint32_t want[MEAS_CH]);

#endif
