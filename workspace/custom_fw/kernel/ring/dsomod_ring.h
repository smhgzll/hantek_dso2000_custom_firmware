/* dsomod_ring.h - /dev/dsomod-ring, between dsomod_ring.ko and nograb.so */
#pragma once
#include <linux/ioctl.h>
#include <linux/types.h>
#define RING_VERSION	1
#define RING_MAX	512			/* reads a list */
#define RING_HEAD	24			/* bytes of a read before the data: 16 of the command, one that comes late, 7 to make it
						 * even (a read begins 7 before what is wanted) */
#define RING_BYTES	0x14000			/* the FPGA's small memory */
struct ring_list {
	__u32 n;				/* reads */
	__u32 bytes;				/* of each on the wire, a multiple of 16: 17 of them come before the data */
	__u32 half;				/* which half of the buffers: they lie there one after the other */
	__u32 at[RING_MAX];			/* where each begins */
};
struct ring_info { __u32 version, size, phys[2]; };
#define RING_INFO	_IOR('d', 1, struct ring_info)
#define RING_START	_IOW('d', 2, struct ring_list)
#define RING_WAIT	_IO('d', 3)		/* waits for the end: the us it took, or an error */
