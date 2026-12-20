/* pbulk.h - the FPGA's memory at the pace of its wire (pbulk.c) */
#ifndef PBULK_H
#define PBULK_H
#include <stdint.h>

#define PBULK_PIECE 4000                /* bytes a transfer, as phoenix does */

void pbulk_begin(void) __attribute__((visibility("hidden")));
void pbulk_end(void) __attribute__((visibility("hidden")));
void pbulk_read(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
int pbulk_check(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
int pbulk_mhz(void) __attribute__((visibility("hidden")));
void pbulk_start(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
void pbulk_finish(void) __attribute__((visibility("hidden")));
int pbulk_ioctl(int fd, const void *xfer) __attribute__((visibility("hidden")));
#endif
