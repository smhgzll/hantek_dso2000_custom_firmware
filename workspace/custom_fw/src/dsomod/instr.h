/* instr.h - helpers shared by the instruments files (trig.c and the jobs
 * after it): questions to phoenix over SCPI, one Single capture, detached
 * jobs, phoenix's manual cursors and the time axis of a record.
 *
 * Nothing here may run inside a menu command (docs/NATIVE_UI_INTEGRATION.md:
 * no SCPI on phoenix's UI thread): a menu command starts a detached job with
 * ins_detach() and the job uses the rest.
 */
#ifndef INSTR_H
#define INSTR_H

#include "dsomod.h"
#include <signal.h>
#include <stddef.h>

long long ins_now_ms(void);                      /* monotonic */
long long ins_wall_ms(void);                     /* unix time */
void ins_nap(long ms, volatile sig_atomic_t *stop);   /* returns early once *stop is set */
void ins_pause(long ms);                         /* not cut short by signals */

int  ins_ask(const char *cmd, char *out, size_t n);   /* trimmed answer; 0 ok */
int  ins_askd(const char *cmd, double *v);       /* a number (phoenix's %e answers); 0 ok */
double ins_probe(int ch);                        /* the channel's probe factor; 0: no answer. (Taken for 1X then, all volts were ten times off) */
int  ins_set(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int  ins_running(void);                          /* :RUNning?: 1 ON, 0 OFF, -1 no answer */
/* :TRIGger:SWEep mode, then wait until phoenix has applied it: phoenix
 * answers the set before it applies it, and applying it puts the
 * acquisition back to running, which undoes a Single pressed at once
 * (the press is lost and phoenix runs on). 0 ok */
int  ins_sweep(const char *mode);
/* press Single and wait until phoenix has stopped with a capture: 0 ok,
 * -1 no answer (3 in a row) or *stop set, -2 no key device, -3 phoenix
 * did not take 3 presses */
int  ins_single(volatile sig_atomic_t *stop);
extern int ins_verbose;                         /* 1: ins_single tells stderr about lost answers */

/* run this program again, detached (setsid, stdio on /dev/null), with
 * argv[] (argv[0] is the program's name); 0 when it was started */
int  ins_detach(const char *const argv[]);

/* write KEY=VALUE lines to path through a temporary file and rename;
 * fmt is the body, e.g. "SHOWN=%d\n" */
int  ins_state(const char *path, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* phoenix's cursors (Cursor menu): mode 0 off, 1 manual, 2 track; src 0
 * CH1, 1 CH2; ax, bx: where the X cursors are drawn, in s from the centre
 * of the screen, positive to the right; ay, by in V from the channel's zero.
 * phoenix 20250418's AXValue/BXValue (and its own readout) are the other way
 * round: a cursor drawn right of the centre reads negative (seen in the
 * emulator with both renderers), so ins_cursors() turns their sign. 0 ok */
typedef struct { int mode, src; double ax, bx, ay, by; } ins_cursors_t;
int  ins_cursors(ins_cursors_t *c);

/* time (s, from the centre of the screen) of sample i of a record read with
 * wave_fetch_mem: phoenix shows a record that fits the screen across all of
 * it, and a longer one centred on it */
static inline double ins_time(const wave_hdr_t *w, double i)
{
    return (i - w->n / 2.0) / w->fs;
}
/* volts of a sample of channel ch (0, 1) */
static inline double ins_volts(const wave_hdr_t *w, int ch, int s)
{
    return (s - w->off[ch]) * w->vdiv[ch] / 25.0;
}

int  cmd_trig(int argc, char **argv);            /* trig.c */
int  cmd_smooth(int argc, char **argv);          /* smooth.c */
int  cmd_fft(int argc, char **argv);             /* fftset.c */
int  cmd_save(int argc, char **argv);            /* saveset.c */
int  trig_busy(void);                            /* a qualified capture runs */

#endif
