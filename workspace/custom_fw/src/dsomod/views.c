/* views.c - one dsomod screen at a time in phoenix's wave area.
 *
 * The spectrum analyzer, the Bode plot, the curve tracer, Harmonics,
 * Segments and the logic lanes are jobs of their own. Each changes the time
 * base, the trigger or the generator, or reads records again and again, so
 * two of them disturb each other, and the one underneath works for nothing.
 * Opening one now closes those it cannot share the wave area with, as their
 * own menu item would:
 *
 *   opened                         closed
 *   Spectrum, Bode, Curve Tracer   all the others
 *   Harmonics, Segments            Spectrum, Bode, Curve Tracer and each other
 *   logic lanes                    Spectrum, Bode, Curve Tracer
 *
 * The Logger and the MQTT client go on: they record, they have no screen.
 *
 * A menu command only tells the others to stop (view_take): it runs on
 * phoenix's UI thread and may not wait for jobs that talk to phoenix. The
 * new job waits before it starts (view_wait) until they have put back what
 * they had changed.
 */
#include "dsomod.h"
#include <stdio.h>
#include <time.h>

static const struct {
    unsigned me, closes;
    int (*busy)(void);
    void (*close)(void);
    const char *name;
} VIEWS[] = {
    { VIEW_SPECTRUM, VIEW_BODE | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, spec_busy, spec_close, "the spectrum analyzer" },
    { VIEW_BODE, VIEW_SPECTRUM | VIEW_CURVE | VIEW_HARM | VIEW_SEG | VIEW_LANES, bode_busy, bode_close, "the Bode plot" },
    { VIEW_CURVE, VIEW_SPECTRUM | VIEW_BODE | VIEW_HARM | VIEW_SEG | VIEW_LANES, curve_busy, curve_close, "the curve tracer" },
    { VIEW_HARM, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_SEG, harm_busy, harm_close, "Harmonics" },
    { VIEW_SEG, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE | VIEW_HARM, seg_busy, seg_close, "Segments" },
    { VIEW_LANES, VIEW_SPECTRUM | VIEW_BODE | VIEW_CURVE, lanes_running, lanes_close, "the logic lanes" },
};
#define NVIEWS ((int)(sizeof VIEWS / sizeof VIEWS[0]))

static unsigned closes(unsigned me)
{
    for (int i = 0; i < NVIEWS; i++) if (VIEWS[i].me == me) return VIEWS[i].closes;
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
