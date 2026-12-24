/* views.c - one dsomod screen at a time in phoenix's wave area.
 *
 * The spectrum analyzer, the Bode plot, the curve tracer, Harmonics,
 * Segments, the logic lanes, the meter, the receiver, the TV and DAB are jobs of their own. Each changes the time
 * base, the trigger or the generator, or reads records again and again, so
 * two of them disturb each other, and the one underneath works for nothing.
 * Opening one now closes those it cannot share the wave area with, as their
 * own menu item would:
 *
 *   opened                         closed
 *   LCR Meter, Impedance, Part Tester, Voltmeter, SDR, TV, DAB   all the others (they fill the whole LCD)
 *   Spectrum, Bode, Curve Tracer   all the others
 *   Harmonics, Segments            Spectrum, Bode, Curve Tracer, the meter, the receiver, the TV, DAB and each other
 *   logic lanes                    Spectrum, Bode, Curve Tracer, the meter, the receiver, the TV, DAB
 *
 * The screen saver (saver.c) closes for each of them, and comes to none.
 *
 * The Logger and the MQTT client go on: they record, they have no screen.
 *
 * A menu command only tells the others to stop (view_take): it runs on
 * phoenix's UI thread and may not wait for jobs that talk to phoenix. The
 * new job waits before it starts (view_wait) until they have put back what
 * they had changed.
 */
#include "dsomod.h"
#include "cam.h"
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static const struct {
    unsigned me, closes;
    int (*busy)(void);
    void (*close)(void);
    const char *name;
} VIEWS[] = {
    { VIEW_METER, VIEW_SDR | VIEW_TV | VIEW_DAB | VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, meter_busy, meter_close, "the meter" },
    { VIEW_SDR, VIEW_TV | VIEW_DAB | VIEW_METER | VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, sdr_busy, sdr_close, "the receiver" },
    { VIEW_TV, VIEW_DAB | VIEW_SDR | VIEW_METER | VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, tv_busy, tv_close, "the TV" },
    { VIEW_DAB, VIEW_TV | VIEW_SDR | VIEW_METER | VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, dab_busy, dab_close, "DAB" },
    { VIEW_SPECTRUM, VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, spec_busy, spec_close, "the spectrum analyzer" },
    { VIEW_BODE, VIEW_SPECTRUM | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, bode_busy, bode_close, "the Bode plot" },
    { VIEW_CURVE, VIEW_SPECTRUM | VIEW_BODE | VIEW_HARM | VIEW_SEG | VIEW_LANES | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, curve_busy, curve_close, "the curve tracer" },
    { VIEW_HARM, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_SEG | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, harm_busy, harm_close, "Harmonics" },
    { VIEW_SEG, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, seg_busy, seg_close, "Segments" },
    { VIEW_CAM, VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB | VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, cam_busy, cam_stop, "the camera" },
    { VIEW_LANES, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_METER | VIEW_SDR | VIEW_TV | VIEW_DAB, lanes_running, lanes_close, "the logic lanes" },
    { VIEW_SAVER, 0, saver_busy, saver_close, "the screen saver" },
};
#define NVIEWS ((int)(sizeof VIEWS / sizeof VIEWS[0]))

static unsigned closes(unsigned me)
{
    for (int i = 0; i < NVIEWS; i++) if (VIEWS[i].me == me) return me == VIEW_SAVER ? 0 : VIEWS[i].closes | VIEW_SAVER;
    return 0;
}

/* a finished Bode plot stays on the screen without a job: so close() is
 * called for every one of them, running or not */
void view_take(unsigned me)
{
    unsigned c = closes(me);
    for (int i = 0; i < NVIEWS; i++) if (c & VIEWS[i].me) VIEWS[i].close();
    menu_sync();                         /* (their items show Off) */
}

const char *view_wait(unsigned me, int ms)
{
    unsigned c = closes(me);
    for (int t = 0;; t += 50) {
        const char *who = NULL;
        for (int i = 0; i < NVIEWS && !who; i++) if ((c & VIEWS[i].me) && VIEWS[i].busy()) who = VIEWS[i].name;
        if (!who || t >= ms) return who;
        struct timespec n = { 0, 50 * 1000000L };
        nanosleep(&n, NULL);
    }
}

const char *view_open(void)
{
    for (int i = 0; i < NVIEWS; i++) if (VIEWS[i].me != VIEW_SAVER && VIEWS[i].busy()) return VIEWS[i].name;
    return NULL;
}

void settings_lent(int on)
{
    if (!on) { unlink(SETTINGS_LENT); return; }
    FILE *f = fopen(SETTINGS_LENT ".new", "w");
    if (!f) return;
    fprintf(f, "%d\n", (int)getpid());
    if (fclose(f) || rename(SETTINGS_LENT ".new", SETTINGS_LENT)) unlink(SETTINGS_LENT ".new");
}
