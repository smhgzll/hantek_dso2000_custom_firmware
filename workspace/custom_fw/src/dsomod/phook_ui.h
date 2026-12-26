/* phook_ui.h - nograb.so: what belongs to the thread of phoenix's windows.
 *
 * phoenix has two threads that dsomod's hooks run in: the one of its menus
 * and windows (libanolis's event loop, the process's first thread) and the
 * draw task, which draws the waves and calls anolis_wave_plot_backgroud for
 * every frame. The windows, their lists of places to paint and their canvases
 * belong to the first one: libanolis has no lock there. A message box opened
 * from the draw task painted the window behind it at once; when the first
 * thread was in the middle of a text on the same canvas, libanolis's place in
 * the clip list (canvas + 0x28) was gone and phoenix died of a NULL pointer.
 *
 * So the hooks of the draw task only say what is to be done, and the event
 * loop does it, 10 ms later at most (phook.c, util_timer_manager_run).
 */
#ifndef PHOOK_UI_H
#define PHOOK_UI_H

#define UI_MENUS  1u            /* menuext_ui(): messages, the menus' choices */
#define UI_FRAME  2u            /* pui_frame(): the record bar, watched texts */
#define UI_SECOND 4u            /* pui_tick(): the clock, the network sign */

/* 1: left to the windows' thread; 0: its loop has not been seen (another
 * libanolis), the caller does it itself, as up to 0.18.0 */
int phook_ui(unsigned what) __attribute__((visibility("hidden")));

void menuext_ui(void) __attribute__((visibility("hidden")));
void pui_frame(void) __attribute__((visibility("hidden")));
void pui_tick(void) __attribute__((visibility("hidden")));

#endif
