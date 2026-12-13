/* pty.c - a shell on a pseudo terminal, for the Terminal screen (term_ui.c)
 * and the web page's Terminal tab (term_web.c).
 *
 * The shell is root's login shell (/bin/sh, which reads /etc/profile), as on
 * the USB console and over SSH. */
#define _GNU_SOURCE
#include "dsomod.h"
#include "term.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int master_open(char *slave, size_t n)
{
    int m = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC), num = -1, zero = 0;
    if (m < 0) return -1;
    if (ioctl(m, TIOCSPTLCK, &zero) || ioctl(m, TIOCGPTN, &num)) { close(m); return -1; }
    snprintf(slave, n, "/dev/pts/%d", num);
    if (access(slave, F_OK)) { close(m); return -1; }
    return m;
}

int pty_spawn(int cols, int rows, const char *where, pid_t *pid, char *err, size_t el)
{
    char slave[32];
    int m = master_open(slave, sizeof slave);
    if (m < 0) {                                     /* nothing mounted it yet */
        mkdir("/dev/pts", 0755);
        if (mount("devpts", "/dev/pts", "devpts", MS_NOSUID | MS_NOEXEC, "mode=0620,ptmxmode=0666") == 0)
            m = master_open(slave, sizeof slave);
    }
    if (m < 0) { snprintf(err, el, "no pseudo terminal (/dev/ptmx, /dev/pts): %s", strerror(errno)); return -1; }
    struct winsize ws = { (unsigned short)rows, (unsigned short)cols, 0, 0 };
    ioctl(m, TIOCSWINSZ, &ws);
    pid_t p = fork();
    if (p < 0) { snprintf(err, el, "fork: %s", strerror(errno)); close(m); return -1; }
    if (p) { *pid = p; return m; }

    /* the shell: its own session, the slave side as its terminal */
    for (int s = 1; s < 32; s++) if (s != SIGKILL && s != SIGSTOP) signal(s, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    setsid();
    int t = open(slave, O_RDWR);
    if (t < 0) _exit(126);
    ioctl(t, TIOCSCTTY, 0);
    struct termios tc;
    if (!tcgetattr(t, &tc)) {
        tc.c_iflag |= ICRNL | IXON | IUTF8;          /* IUTF8: Backspace takes a whole character */
        tc.c_oflag |= OPOST | ONLCR;
        tc.c_lflag |= ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
        tc.c_cc[VERASE] = 127;
        cfsetispeed(&tc, B38400);
        cfsetospeed(&tc, B38400);
        tcsetattr(t, TCSANOW, &tc);
    }
    dup2(t, 0); dup2(t, 1); dup2(t, 2);
    for (int i = 3; i < 256; i++) close(i);
    umask(022);
    oom_adj(0);
    unsetenv("LD_PRELOAD");
    unsetenv("DSOMOD_FB");
    setenv("TERM", "xterm", 1);
    setenv("HOME", "/root", 1);
    setenv("USER", "root", 1);
    setenv("LOGNAME", "root", 1);
    setenv("SHELL", "/bin/sh", 1);
    setenv("DSOMOD_TERM", where, 1);
    if (chdir("/root") && chdir("/")) {}
    execl("/bin/sh", "-sh", (char *)NULL);
    _exit(127);
}

void pty_size(int m, int cols, int rows)
{
    struct winsize ws = { (unsigned short)rows, (unsigned short)cols, 0, 0 };
    ioctl(m, TIOCSWINSZ, &ws);                       /* the kernel sends SIGWINCH */
}

/* closes the terminal: the kernel tells the shell and its foreground program
 * (SIGHUP); a shell that does not go within a second is killed. The exit
 * status, or -1 */
int pty_end(int m, pid_t pid)
{
    int st = 0;
    if (m >= 0) close(m);
    if (pid <= 0) return -1;
    for (int i = 0; i < 25; i++) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        if (r < 0 && errno != EINTR) return -1;
        if (i == 2) kill(pid, SIGHUP);
        usleep(i < 2 ? 10000 : 50000);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    return -1;
}
