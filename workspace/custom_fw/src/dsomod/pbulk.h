/* pbulk.h - the FPGA's memory at the pace of its wire (pbulk.c) */
#ifndef PBULK_H
#define PBULK_H
#include <stdint.h>

#define PBULK_PIECE 4000                /* bytes a transfer, as phoenix does */

void pbulk_begin(void) __attribute__((visibility("hidden")));
void pbulk_end(void) __attribute__((visibility("hidden")));
void pbulk_read(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
int pbulk_check(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
int pbulk_unsure(void) __attribute__((visibility("hidden")));
int pbulk_mhz(void) __attribute__((visibility("hidden")));
int pbulk_write(const uint8_t b[4], int64_t due, int64_t *t, int64_t *sure) __attribute__((visibility("hidden")));
void pbulk_start(uint32_t at, uint8_t *buf, unsigned n, int deep) __attribute__((visibility("hidden")));
void pbulk_finish(void) __attribute__((visibility("hidden")));
unsigned pbulk_lprepare(void) __attribute__((visibility("hidden")));
int pbulk_long(uint32_t at, int deep) __attribute__((visibility("hidden")));
int pbulk_long_known(void) __attribute__((visibility("hidden")));
int pbulk_lstart(uint32_t at, unsigned n, int slot, int deep) __attribute__((visibility("hidden")));
const uint8_t *pbulk_lend(int *waits) __attribute__((visibility("hidden")));
int pbulk_ring_open(void) __attribute__((visibility("hidden")));
int pbulk_ring_check(uint32_t at) __attribute__((visibility("hidden")));
int pbulk_rstart(const uint32_t *at, int n, unsigned bytes, int half) __attribute__((visibility("hidden")));
const uint8_t *pbulk_rend(int *waits) __attribute__((visibility("hidden")));
void pbulk_clear(void) __attribute__((visibility("hidden")));
extern int64_t pbulk_waited __attribute__((visibility("hidden")));
int pbulk_table(const uint8_t *b, unsigned n) __attribute__((visibility("hidden")));
int pbulk_ioctl(int fd, const void *xfer) __attribute__((visibility("hidden")));
#endif
