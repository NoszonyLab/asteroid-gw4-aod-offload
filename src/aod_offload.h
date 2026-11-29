/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AOD_OFFLOAD_H
#define AOD_OFFLOAD_H

#include <stddef.h>
#include <stdint.h>
#include "lpd.h"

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
 * 0, or a negative errno with nothing armed.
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

/* The rest, without hardware */

struct aod_face {
	int width, height;      /* of the panel */
	int hour12;
	int offset;             /* minutes to add to the kernel's local time */
	int shift_x, shift_y;   /* of the clock from the centre, against burn-in */
	uint32_t color;         /* 0xRRGGBB */
};

#define AOD_MAX_SHIFT 10

/* minutes between the time the kernel hands to the block and the local time */
int aod_offset_minutes(long gmtoff, int kernel_minuteswest);
/* both return a negative errno if the face does not fit */
int aod_meta(const struct aod_face *face, struct lpd_composer *meta);
int aod_draw(const struct aod_face *face, uint8_t *rmem, size_t size);
/* what the block shows at that (kernel local) time: B, G, R, X */
void aod_preview(const struct aod_face *face, const uint8_t *rmem, int hour, int minute, uint8_t *out);
void aod_sensor(struct lpd_sensor *sensor);

#ifdef __cplusplus
}
#endif
#endif
