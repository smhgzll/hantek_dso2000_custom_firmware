/* mtd_markbad.c - EMULATOR TEST TOOL ONLY: mark one erase block of an MTD
 * partition bad (MEMSETBADBLOCK), to test that the restore and the kernel
 * and device tree flashers refuse a bad block in the area U-Boot reads.
 *
 *   mtd_markbad /dev/mtdN OFFSET
 *
 * On a real scope a bad block mark is permanent: never run this there. In
 * the suniv emulator the spare (OOB) bytes live in QEMU's memory, so the mark
 * is gone when QEMU stops (emu/suniv/qemu/hw/block/spi-nand.c).
 *
 * The block's DATA is lost, also in the emulator: Linux's SPI-NAND driver
 * erases a block before it marks it bad (spinand_markbad), and the emulator
 * writes that erase through to its nand.bin. Marking the first block of the
 * dtb or kernel partition leaves an emulator that does not boot. Copy the
 * instance's nand.bin before the test (QEMU stopped) and put it back after.
 *
 * Build: arm-linux-gnueabi-gcc -static -Os -o mtd_markbad mtd_markbad.c
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <mtd/mtd-user.h>

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: mtd_markbad /dev/mtdN OFFSET\n"); return 2; }
    if (access("/etc/dsomod_emu", F_OK) && access("/proc/device-tree/emulator", F_OK) &&
        !getenv("MTD_MARKBAD_EMULATOR")) {
        fprintf(stderr, "mtd_markbad: emulator test tool; set MTD_MARKBAD_EMULATOR=1 in the emulator\n");
        return 2;
    }
    int fd = open(argv[1], O_RDWR);
    if (fd < 0) { perror(argv[1]); return 1; }
    loff_t off = strtoll(argv[2], NULL, 0);
    if (ioctl(fd, MEMSETBADBLOCK, &off)) { fprintf(stderr, "MEMSETBADBLOCK: %s\n", strerror(errno)); return 1; }
    int r = ioctl(fd, MEMGETBADBLOCK, &off);
    printf("%s 0x%llx: %s\n", argv[1], (long long)off, r > 0 ? "marked bad" : "NOT bad");
    close(fd);
    return r > 0 ? 0 : 1;
}
