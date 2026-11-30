/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AOD_OFFLOAD_H
#define AOD_OFFLOAD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * For the compositor, which loads the library with dlopen(). All of them are to
 * be called from one thread.
 *
 * init: whatever a process before this one armed is off. 0 or a negative errno.
 *
 * arm: call it while the block is not drawing, before the display goes to
 * DOZE_SUSPEND. From then on the kernel starts the block at every DOZE_SUSPEND.
 * 0, or a negative errno with nothing armed. Draws the library's own digits.
 *
 * running: 1 when the block has taken the panel over after DOZE_SUSPEND.
 *
 * failed: the block did not start. Disarms and refuses to arm again for the
 * life of the process: every attempt to start that fails leaves a reference to
 * the power domain behind in the kernel.
 *
 * disarm: call it when the display is back on. Marks the cycle as a good one.
 */
int aod_offload_init(void);
int aod_offload_arm(int hour12);
int aod_offload_running(void);
void aod_offload_failed(void);
void aod_offload_disarm(void);
/* disarm whatever another process armed, and forget the crashes */
int aod_offload_reset(void);

/*
 * Pictures of watch faces, if aod_offload_api() is there and returns 2 or more.
 *
 * Both structures start with their size. Fields that this version does not know
 * have to be zero. Nothing is kept after the call. Only for the process that arms.
 */
#define AOD_OFFLOAD_API 2

enum { AOD_H10, AOD_H1, AOD_M10, AOD_M1, AOD_DIGITS };
enum { AOD_HOURS_24, AOD_HOURS_12 };

/* A digital clock: up to four digits, which are drawn from the same ten cells */
struct aod_clock {
	uint32_t size;
	uint32_t digits;                /* bit 1 << AOD_H10 and so on: which there are */
	int32_t x[AOD_DIGITS];
	int32_t y[AOD_DIGITS];
	uint32_t hours;
	uint32_t leading_zero;          /* 0 or 1 */
	uint32_t cell_width, cell_height;
	uint32_t stride;                /* bytes from line to line of the cells */
	const uint8_t *cells;           /* 0 to 9 side by side: B, G, R, A, not premultiplied */
};

struct aod_picture {
	uint32_t size;
	uint32_t width, height;         /* have to be those of the panel */
	uint32_t shift;                 /* pixels it may be moved in each direction, against burn-in */
	uint32_t stride;                /* of the background */
	uint32_t clock_count;           /* 1 or 2 */
	const uint8_t *background;      /* B, G, R, A, not premultiplied, over black; NULL is black */
	const struct aod_clock *clocks[2];
};

unsigned aod_offload_api(void);
/*
 * Whether arm_picture would take it: 0, -ENOTSUP for what the hardware cannot
 * do, -EPERM for a picture that has crashed the watch or if everything is
 * refused, -EINVAL and others. Does not touch the device.
 */
int aod_offload_check(const struct aod_picture *picture);
/* As arm, with a picture. After a refusal, arm may be tried. */
int aod_offload_arm_picture(const struct aod_picture *picture);

#ifdef __cplusplus
}
#endif
#endif
