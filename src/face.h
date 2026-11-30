/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FACE_H
#define FACE_H

#include "aod_offload.h"
#include "lpd.h"

#pragma GCC visibility push(hidden)

#define AOD_MAX_SHIFT 10
#define AOD_MIN_CELL 8
#define AOD_MAX_CELL 200
#define AOD_PAGE(x) (((size_t)(x) + 4095) & ~(size_t)4095)

/* Without hardware, and all of them return a negative errno if it does not fit */

/* the library's own face: face.c */
struct aod_face {
	int width, height;      /* of the panel */
	int hour12;
	int offset;             /* minutes to add to the kernel's local time */
	int shift_x, shift_y;   /* of the clock from the centre, against burn-in */
	uint32_t color;         /* 0xRRGGBB */
};

/* minutes between the time the kernel hands to the block and the local time */
int aod_offset_minutes(long gmtoff, int kernel_minuteswest);
int aod_meta(const struct aod_face *face, struct lpd_composer *meta);
int aod_draw(const struct aod_face *face, uint8_t *rmem, size_t size);
/* what the block shows at that (kernel local) time: B, G, R, X */
void aod_preview(const struct aod_face *face, const uint8_t *rmem, int hour, int minute, uint8_t *out);
void aod_sensor(struct lpd_sensor *sensor);

/* pictures of other faces: picture.c */
struct aod_place {
	int offset;             /* as above */
	int shift_x, shift_y;   /* of everything */
};

/* what the caller gave, as far as this version knows it */
struct aod_picture_copy {
	struct aod_picture picture;
	struct aod_clock clocks[2];
};

int aod_picture_copy(const struct aod_picture *from, struct aod_picture_copy *to);
int aod_picture_meta(const struct aod_picture_copy *p, const struct aod_place *place, struct lpd_composer *meta);
int aod_picture_draw(const struct aod_picture_copy *p, const struct aod_place *place, uint8_t *rmem, size_t size);
uint64_t aod_picture_hash(const struct aod_picture_copy *p);

/* the last look at what goes to the kernel: check.c */
int lpd_check(const struct lpd_composer *meta, uint32_t width, uint32_t height, size_t mapped);

#pragma GCC visibility pop
#endif
