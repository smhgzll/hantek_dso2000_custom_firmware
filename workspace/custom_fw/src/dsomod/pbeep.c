// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * pbeep.c - the beep when something is plugged in (nograb.so)
 *
 * mdev tells phoenix over D-Bus that a USB stick came or went (dbus_snd in
 * /etc/mdev/mount.sh). libanolis beeps for every such message (0x20eb4), and
 * nothing asks for Utility > Sound: phoenix gives that to the FPGA (W 0x00
 * bit 7), for the keys. So the scope is told to beep with its sound off.
 *
 * Now these beeps follow Utility > Sound, and USB_BEEP=0 in
 * /etc/dsomod/sound.conf (Utility > System > USB Beep) silences them
 * alone. libanolis calls the function by its name, so there is nothing to
 * patch; the Sound setting is read in phoenix 20250418 only.
 */
#include <fcntl.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;          /* phook.c */

int phook_in_phoenix(void) HIDDEN;
#define SOUND_ON   0x997120u            /* u8: Utility > Sound (g_util_cfg) */
#define SOUND_CONF "/etc/dsomod/sound.conf"
#define MESSAGE_MS 20                   /* only these messages ask for 20 ms */

static int silenced(void)
{
    char b[256];
    long fd = syscall(SYS_open, SOUND_CONF, O_RDONLY | O_CLOEXEC, 0), n;
    if (fd < 0) return 0;
    n = syscall(SYS_read, fd, b, sizeof b - 1);
    syscall(SYS_close, fd);
    if (n <= 0) return 0;
    b[n] = 0;
    return !strncmp(b, "USB_BEEP=0", 10) || strstr(b, "\nUSB_BEEP=0");
}

int anolis_event_src_sound(void *src, int ms, int on);
int anolis_event_src_sound(void *src, int ms, int on)
{
    static int (*real)(void *, int, int);
    if (!real) real = (int (*)(void *, int, int))phook_real_fn("libanolis", "anolis_event_src_sound");
    if (ms == MESSAGE_MS && ((phook_in_phoenix() && !*(volatile unsigned char *)SOUND_ON) || silenced())) return 0;
    return real ? real(src, ms, on) : 0;
}
