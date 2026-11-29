/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The user interface of /dev/exynos_lpd, the low power display block of
 * Samsung's 4.19 kernel for the Exynos W920 (drivers/staging/lpd, metadata
 * version 1.1.2). The layout is the same for 32 and 64 bit programs.
 */
#ifndef LPD_H
#define LPD_H

#include <stdint.h>
#include <sys/ioctl.h>

#define LPD_META_VERSION 0x010102u

enum { LPD_RSC_BG = 1, LPD_RSC_CANVAS = 2, LPD_RSC_FONT1 = 15 };
enum { LPD_LAYOUT_BG = 1, LPD_LAYOUT_CANVAS = 2, LPD_LAYOUT_DIGITAL = 5 };
enum { LPD_ARGB8888 = 0 };  /* B, G, R, A in memory, not premultiplied */
enum { LPD_BUF_DRAM = 1 };
enum { LPD_BR_AUTO = 0, LPD_BR_MANUAL = 1 };

/* aux[] of a font resource */
enum { LPD_FONT_COUNT = 0, LPD_FONT_WIDTH = 1, LPD_FONT_HEIGHT = 2 };
/* aux[] of a digital clock layout */
enum { LPD_CLOCK_FORMAT = 0, LPD_CLOCK_OFFSET = 2, LPD_CLOCK_NO_ZERO = 5 };
/* aux[LPD_CLOCK_FORMAT]: the hours count 1-12, 0-11, 0-23, 1-24 */
enum { LPD_HOUR_1_12 = 0, LPD_HOUR_0_11 = 1, LPD_HOUR_0_23 = 2, LPD_HOUR_1_24 = 3 };
/* aux[LPD_CLOCK_OFFSET] is in minutes with this added; 0 is no offset */
#define LPD_OFFSET_BASE 1440

struct lpd_resource {
	uint8_t type, pad0[3];
	uint32_t width, height;
	uint8_t format, pad1[3];
	uint32_t aux[8];
	uint8_t buf_type, pad2[3];
	uint32_t size;
	uint32_t addr;          /* offset in the reserved memory */
};

struct lpd_layout {
	uint8_t type, pad0[3];
	uint32_t z;
	uint32_t rotation;
	uint32_t aux[8];
	struct { uint32_t x, y; } pos[10];
	uint8_t rsc[10], pad1[2];
};

struct lpd_composer {
	uint32_t version;
	uint32_t crc;
	uint32_t enable;
	uint32_t xres, yres;
	uint32_t log_level;
	uint32_t resource_cnt;
	uint32_t layout_cnt;
	struct lpd_resource resources[10];
	struct lpd_layout layouts[13];
};

struct lpd_sensor {
	uint32_t tick;          /* seconds between two drawings */
	uint32_t data_cnt;
	uint32_t wrist_evt_dest;
	uint32_t br_mode;
	uint32_t lux, lux_level, lux_updated;
	uint8_t id[7];
	int32_t data[7];        /* right after the bytes */
} __attribute__((packed, aligned(4)));

_Static_assert(sizeof(struct lpd_resource) == 60, "lpd_resource");
_Static_assert(sizeof(struct lpd_layout) == 136, "lpd_layout");
_Static_assert(sizeof(struct lpd_composer) == 2400, "lpd_composer");
_Static_assert(sizeof(struct lpd_sensor) == 64, "lpd_sensor");

#define LPD_SET_COMPOSER _IOW('l', 202, struct lpd_composer)
#define LPD_SET_SENSOR   _IOW('l', 203, struct lpd_sensor)
/* fails unless the block is drawing, which makes it the query for that */
#define LPD_GET_SENSOR   _IOW('l', 205, struct lpd_sensor)

/* the reserved memory of the Galaxy Watch4; mmap takes less than all of it */
#define LPD_RMEM_SIZE 0xc00000u

#endif
