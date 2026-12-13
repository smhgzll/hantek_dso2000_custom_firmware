/* term.h - the Terminal: a root shell on the scope's screen (dsomod term,
 * term_ui.c) and on the web page (term_web.c). docs/TERMINAL.md */
#pragma once
#include <stddef.h>
#include <sys/types.h>
#include "ui.h"

/* pty.c: a login shell on a new pseudo terminal; where: its DSOMOD_TERM
 * ("screen", "web"). The master side, or -1 with err set */
int  pty_spawn(int cols, int rows, const char *where, pid_t *pid, char *err, size_t el);
void pty_size(int m, int cols, int rows);
int  pty_end(int m, pid_t pid);

/* term_ui.c: the screen, from an own screen that is already open (the dsomod
 * menu: phoenix is stopped); it returns when the user leaves it */
void term_screen(ui_t *u);
int  term_keyboard(void);            /* a USB keyboard is there (letters, not the panel) */

/* term_web.c: one session in a process of its own; net: the browser's
 * connection (the answer goes there), ctl: what the page sends (web.c
 * passes it on), one message each: 'i' bytes, 'r' "COLS ROWS", 'p' (still
 * there). Never returns */
void term_web(int net, int ctl, int cols, int rows, const char *id) __attribute__((noreturn));
