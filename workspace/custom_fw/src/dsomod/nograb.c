/* nograb.so - LD_PRELOADed into phoenix by the 60-dsomod mod.
 *
 * phoenix's GUI library (libanolis) takes the front panel input device with
 * EVIOCGRAB after its first key event. From then on the kernel delivers key
 * events to phoenix only, so "dsomod watch" can never see the menu hotkey.
 * This turns EVIOCGRAB into a successful no-op; every other ioctl goes to the
 * kernel unchanged. phoenix still gets all events (evdev is multi-reader),
 * except the few the spectrum mode takes while it runs (pspec.c, which
 * learns the front panel's fd here).
 *
 * Built against old symbols only (syscall@GLIBC_2.4): the scope has glibc 2.23.
 */
#include <stdarg.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/input.h>

void pspec_keyfd(int fd) __attribute__((visibility("hidden")));   /* pspec.c */

int ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (req == EVIOCGRAB) {
        pspec_keyfd(fd);               /* the front panel: the spectrum mode's keys */
        return 0;
    }
    return syscall(SYS_ioctl, fd, req, arg);
}
