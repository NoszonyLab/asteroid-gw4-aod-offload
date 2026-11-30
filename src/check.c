// SPDX-License-Identifier: GPL-2.0-only
// The last look at the metadata before the kernel gets it. Neither the kernel nor the
// firmware checks the counts, addresses and positions, and what is wrong there may end in
// a panic or in somebody else's memory. This shares nothing with the code that makes it.
#include "face.h"
#include <errno.h>

#define MUST(condition) do { if (!(condition)) return -EINVAL; } while (0)

static int zero(const void *data, size_t size)
{
	const uint8_t *p = data;

	while (size--)
		if (*p++)
			return 0;
	return 1;
}

static uint64_t pages(uint64_t bytes)
{
	return (bytes + 4095) / 4096 * 4096;
}

static int resource(const struct lpd_resource *r)
{
	MUST(zero(r->pad0, sizeof(r->pad0)));
	MUST(zero(r->pad1, sizeof(r->pad1)));
	MUST(zero(r->pad2, sizeof(r->pad2)));
	MUST(r->format == LPD_ARGB8888);
	MUST(r->buf_type == LPD_BUF_DRAM);
	MUST(r->addr % 4096 == 0);
	return 0;
}

static int frame(const struct lpd_resource *r, uint8_t type, uint32_t width, uint32_t height)
{
	MUST(r->type == type);
	MUST(r->width == width);
	MUST(r->height == height);
	MUST(zero(r->aux, sizeof(r->aux)));
	MUST(r->size == width * height * 4);
	return 0;
}

static int font(const struct lpd_resource *r, uint8_t type)
{
	MUST(r->type == type);
	MUST(r->width >= 8);
	MUST(r->width <= 200);
	MUST(r->height >= 8);
	MUST(r->height <= 200);
	MUST(r->aux[LPD_FONT_COUNT] == 10);
	MUST(r->aux[LPD_FONT_WIDTH] == r->width);
	MUST(r->aux[LPD_FONT_HEIGHT] == r->height);
	MUST(zero(r->aux + 3, sizeof(r->aux) - 3 * sizeof(r->aux[0])));
	MUST(r->size == 10 * r->width * r->height * 4);
	return 0;
}

// What the firmware reads of it, which is more than the size says
static uint64_t extent(const struct lpd_resource *r)
{
	uint64_t one = pages((uint64_t)r->width * r->height * 4);

	return r->type >= LPD_RSC_FONT1 ? 10 * one : one;
}

static int full(const struct lpd_layout *l, uint8_t type, uint8_t rsc)
{
	MUST(l->type == type);
	MUST(l->rsc[0] == rsc);
	MUST(zero(l->rsc + 1, sizeof(l->rsc) - 1));
	MUST(zero(l->aux, sizeof(l->aux)));
	MUST(zero(l->pos, sizeof(l->pos)));
	return 0;
}

static int digital(const struct lpd_layout *l, const struct lpd_resource *cells, uint32_t width, uint32_t height)
{
	int i, shown = 0;

	MUST(l->type == LPD_LAYOUT_DIGITAL);
	MUST(l->aux[LPD_CLOCK_FORMAT] == LPD_HOUR_1_12 || l->aux[LPD_CLOCK_FORMAT] == LPD_HOUR_0_23);
	MUST(l->aux[1] == 0);
	MUST(l->aux[LPD_CLOCK_OFFSET] < 2 * LPD_OFFSET_BASE);
	MUST(l->aux[3] == 0);
	MUST(l->aux[4] == 0);
	MUST(l->aux[LPD_CLOCK_NO_ZERO] <= 1);
	MUST(l->aux[6] == 0);
	MUST(l->aux[7] == 0);
	for (i = 0; i < 4; i++) {
		if (l->rsc[i]) {
			MUST(l->rsc[i] == cells->type);
			MUST(l->pos[i].x <= width - cells->width);
			MUST(l->pos[i].y <= height - cells->height);
			shown++;
		} else {
			MUST(l->pos[i].x == 0);
			MUST(l->pos[i].y == 0);
		}
	}
	MUST(shown);
	MUST(zero(l->rsc + 4, sizeof(l->rsc) - 4));
	MUST(zero(l->pos + 4, sizeof(l->pos) - 4 * sizeof(l->pos[0])));
	return 0;
}

int lpd_check(const struct lpd_composer *m, uint32_t width, uint32_t height, size_t mapped)
{
	uint32_t i, j;

	MUST(m->version == LPD_META_VERSION);
	MUST(m->crc == 0);
	MUST(m->enable == 1);
	MUST(m->xres == 0);
	MUST(m->yres == 0);
	MUST(m->log_level == 0);
	MUST(width >= 200);
	MUST(width <= 1024);
	MUST(height >= 200);
	MUST(height <= 1024);
	MUST(m->resource_cnt >= 3);
	MUST(m->resource_cnt <= 4);
	MUST(m->layout_cnt == m->resource_cnt);
	for (i = 0; i < m->resource_cnt; i++) {
		MUST(!resource(&m->resources[i]));
		MUST(!(i == 0 && frame(&m->resources[i], LPD_RSC_BG, width, height)));
		MUST(!(i == 1 && frame(&m->resources[i], LPD_RSC_CANVAS, width, height)));
		MUST(!(i >= 2 && font(&m->resources[i], LPD_RSC_FONT1 + i - 2)));
		MUST(m->resources[i].addr + extent(&m->resources[i]) <= mapped);
		for (j = 0; j < i; j++)
			MUST(m->resources[i].addr + extent(&m->resources[i]) <= m->resources[j].addr ||
			     m->resources[j].addr + extent(&m->resources[j]) <= m->resources[i].addr);
	}
	MUST(zero(m->resources + i, (10 - i) * sizeof(m->resources[0])));
	for (i = 0; i < m->layout_cnt; i++) {
		MUST(zero(m->layouts[i].pad0, sizeof(m->layouts[i].pad0)));
		MUST(zero(m->layouts[i].pad1, sizeof(m->layouts[i].pad1)));
		MUST(m->layouts[i].z == 1);
		MUST(m->layouts[i].rotation == 0);
		MUST(!(i == 0 && full(&m->layouts[i], LPD_LAYOUT_BG, LPD_RSC_BG)));
		MUST(!(i == 1 && full(&m->layouts[i], LPD_LAYOUT_CANVAS, LPD_RSC_CANVAS)));
		MUST(!(i >= 2 && digital(&m->layouts[i], &m->resources[i], width, height)));
	}
	MUST(zero(m->layouts + i, (13 - i) * sizeof(m->layouts[0])));
	return 0;
}
