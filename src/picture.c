// SPDX-License-Identifier: GPL-2.0-only
// The picture of a watch face. It comes from a file anybody can write: nothing of it
// is used before it has passed the limits, and the metadata is made here. No hardware.
#include "face.h"
#include <errno.h>
#include <string.h>

#define LIMIT(condition, error) do { if (!(condition)) return -(error); } while (0)

// A caller of a later version may have a longer structure
#define MAX_SIZE 4096
#define MAX_PANEL 1024

/* mmap of the device refuses a mapping of the whole memory */
_Static_assert(2 * MAX_PANEL * MAX_PANEL * 4 + 20 * AOD_PAGE(AOD_MAX_CELL * AOD_MAX_CELL * 4) < LPD_RMEM_SIZE,
	       "the largest picture does not fit");

static int copy(const void *from, uint32_t size, void *to, uint32_t known)
{
	const uint8_t *tail = (const uint8_t *)from + known;
	uint32_t i;

	LIMIT(size >= known, EINVAL);
	LIMIT(size <= MAX_SIZE, EINVAL);
	for (i = 0; i < size - known; i++)
		LIMIT(tail[i] == 0, ENOTSUP);
	memcpy(to, from, known);
	return 0;
}

static int clock_limits(const struct aod_picture *p, const struct aod_clock *c)
{
	const int64_t shift = p->shift;
	int i;

	LIMIT(c->digits > 0, EINVAL);
	LIMIT(c->digits < 1u << AOD_DIGITS, ENOTSUP);
	LIMIT(c->hours <= AOD_HOURS_12, ENOTSUP);
	LIMIT(c->leading_zero <= 1, EINVAL);
	LIMIT(c->cell_width >= AOD_MIN_CELL, ENOTSUP);
	LIMIT(c->cell_width <= AOD_MAX_CELL, ENOTSUP);
	LIMIT(c->cell_height >= AOD_MIN_CELL, ENOTSUP);
	LIMIT(c->cell_height <= AOD_MAX_CELL, ENOTSUP);
	LIMIT(c->cells, EINVAL);
	LIMIT(c->stride >= 10 * c->cell_width * 4, EINVAL);
	LIMIT(c->stride <= 1 << 16, EINVAL);
	for (i = 0; i < AOD_DIGITS; i++) {
		if (!(c->digits >> i & 1)) {
			LIMIT(c->x[i] == 0, EINVAL);
			LIMIT(c->y[i] == 0, EINVAL);
			continue;
		}
		LIMIT(c->x[i] >= shift, EINVAL);
		LIMIT(c->y[i] >= shift, EINVAL);
		LIMIT((int64_t)c->x[i] + c->cell_width + shift <= p->width, EINVAL);
		LIMIT((int64_t)c->y[i] + c->cell_height + shift <= p->height, EINVAL);
	}
	return 0;
}

static int picture_limits(const struct aod_picture *p)
{
	LIMIT(p->width <= MAX_PANEL, ENOTSUP);
	LIMIT(p->height <= MAX_PANEL, ENOTSUP);
	LIMIT(p->shift <= AOD_MAX_SHIFT, EINVAL);
	LIMIT(!p->background || p->stride >= p->width * 4, EINVAL);
	LIMIT(!p->background || p->stride <= 1 << 16, EINVAL);
	LIMIT(p->clock_count > 0, EINVAL);
	LIMIT(p->clock_count <= 2, ENOTSUP);
	return 0;
}

int aod_picture_copy(const struct aod_picture *from, struct aod_picture_copy *to)
{
	uint32_t i;
	int e;

	memset(to, 0, sizeof(*to));
	LIMIT(from, EINVAL);
	e = copy(from, from->size, &to->picture, sizeof(to->picture));
	if (!e)
		e = picture_limits(&to->picture);
	for (i = 0; !e && i < to->picture.clock_count; i++) {
		const struct aod_clock *c = to->picture.clocks[i];

		LIMIT(c, EINVAL);
		e = copy(c, c->size, &to->clocks[i], sizeof(to->clocks[i]));
		if (!e)
			e = clock_limits(&to->picture, &to->clocks[i]);
	}
	return e;
}

struct memory {
	size_t bg, canvas, font[2], end;
};

// Every glyph starts on a page
static size_t cell_size(const struct aod_clock *c)
{
	return AOD_PAGE((size_t)c->cell_width * c->cell_height * 4);
}

static int layout(const struct aod_picture_copy *p, const struct aod_place *place, struct memory *m)
{
	const int shift = p->picture.shift;
	size_t frame = AOD_PAGE((size_t)p->picture.width * p->picture.height * 4);
	uint32_t i;

	LIMIT(place->shift_x >= -shift, EINVAL);
	LIMIT(place->shift_x <= shift, EINVAL);
	LIMIT(place->shift_y >= -shift, EINVAL);
	LIMIT(place->shift_y <= shift, EINVAL);
	LIMIT(place->offset > -1440, EINVAL);
	LIMIT(place->offset < 1440, EINVAL);
	m->bg = 0;
	m->canvas = frame;
	m->end = 2 * frame;
	for (i = 0; i < p->picture.clock_count; i++) {
		m->font[i] = m->end;
		m->end += 10 * cell_size(&p->clocks[i]);
	}
	return 0;
}

int aod_picture_meta(const struct aod_picture_copy *p, const struct aod_place *place, struct lpd_composer *meta)
{
	const uint32_t w = p->picture.width, h = p->picture.height;
	struct lpd_resource *r = meta->resources;
	struct lpd_layout *l = meta->layouts;
	struct memory m;
	uint32_t i, d;
	int e = layout(p, place, &m);

	if (e)
		return e;
	memset(meta, 0, sizeof(*meta));
	meta->version = LPD_META_VERSION;
	meta->enable = 1;
	r[0] = (struct lpd_resource){ .type = LPD_RSC_BG, .width = w, .height = h,
		.format = LPD_ARGB8888, .buf_type = LPD_BUF_DRAM, .size = w * h * 4, .addr = m.bg };
	r[1] = r[0];
	r[1].type = LPD_RSC_CANVAS;
	r[1].addr = m.canvas;
	l[0] = (struct lpd_layout){ .type = LPD_LAYOUT_BG, .z = 1, .rsc = { LPD_RSC_BG } };
	l[1] = (struct lpd_layout){ .type = LPD_LAYOUT_CANVAS, .z = 1, .rsc = { LPD_RSC_CANVAS } };
	for (i = 0; i < p->picture.clock_count; i++) {
		const struct aod_clock *c = &p->clocks[i];

		r[2 + i] = (struct lpd_resource){ .type = LPD_RSC_FONT1 + i,
			.width = c->cell_width, .height = c->cell_height, .format = LPD_ARGB8888,
			.aux = { 10, c->cell_width, c->cell_height }, .buf_type = LPD_BUF_DRAM,
			.size = 10 * c->cell_width * c->cell_height * 4, .addr = m.font[i] };
		l[2 + i] = (struct lpd_layout){ .type = LPD_LAYOUT_DIGITAL, .z = 1 };
		l[2 + i].aux[LPD_CLOCK_FORMAT] = c->hours == AOD_HOURS_12 ? LPD_HOUR_1_12 : LPD_HOUR_0_23;
		l[2 + i].aux[LPD_CLOCK_OFFSET] = place->offset ? LPD_OFFSET_BASE + place->offset : 0;
		l[2 + i].aux[LPD_CLOCK_NO_ZERO] = !c->leading_zero;
		for (d = 0; d < AOD_DIGITS; d++) {
			if (!(c->digits >> d & 1))
				continue;
			l[2 + i].pos[d].x = c->x[d] + place->shift_x;
			l[2 + i].pos[d].y = c->y[d] + place->shift_y;
			l[2 + i].rsc[d] = LPD_RSC_FONT1 + i;
		}
	}
	meta->resource_cnt = meta->layout_cnt = 2 + p->picture.clock_count;
	return 0;
}

static void put(uint8_t *to, const uint8_t *from)
{
	uint32_t a = from[3];

	to[0] = from[0] * a / 255;
	to[1] = from[1] * a / 255;
	to[2] = from[2] * a / 255;
	to[3] = 255;
}

int aod_picture_draw(const struct aod_picture_copy *p, const struct aod_place *place, uint8_t *rmem, size_t size)
{
	static const uint8_t black[4];
	const int w = p->picture.width, h = p->picture.height;
	struct memory m;
	uint32_t i, d, y;
	int x, line, e = layout(p, place, &m);

	if (e)
		return e;
	LIMIT(size >= m.end, EFBIG);
	for (line = 0; line < h; line++)
		for (x = 0; x < w; x++) {
			int from_x = x - place->shift_x, from_y = line - place->shift_y;
			const uint8_t *from = black;

			if (p->picture.background && from_x >= 0 && from_x < w && from_y >= 0 && from_y < h)
				from = p->picture.background + (size_t)from_y * p->picture.stride + from_x * 4;
			put(rmem + m.bg + ((size_t)line * w + x) * 4, from);
		}
	memset(rmem + m.canvas, 0, (size_t)w * h * 4);
	for (i = 0; i < p->picture.clock_count; i++) {
		const struct aod_clock *c = &p->clocks[i];
		const size_t row = (size_t)c->cell_width * 4;

		for (d = 0; d < 10; d++)
			for (y = 0; y < c->cell_height; y++)
				memcpy(rmem + m.font[i] + d * cell_size(c) + y * row,
				       c->cells + (size_t)y * c->stride + d * row, row);
	}
	return 0;
}

// FNV-1a
static uint64_t hash(uint64_t h, const void *data, size_t size)
{
	const uint8_t *p = data;

	while (size--)
		h = (h ^ *p++) * 0x100000001b3u;
	return h;
}

uint64_t aod_picture_hash(const struct aod_picture_copy *p)
{
	const struct aod_picture *q = &p->picture;
	const uint32_t head[] = { q->width, q->height, q->clock_count, !!q->background };
	uint64_t h = hash(0xcbf29ce484222325u, head, sizeof(head));
	uint32_t i, y;

	for (y = 0; q->background && y < q->height; y++)
		h = hash(h, q->background + (size_t)y * q->stride, (size_t)q->width * 4);
	for (i = 0; i < q->clock_count; i++) {
		const struct aod_clock *c = &p->clocks[i];
		const uint32_t words[] = { c->digits, c->hours, c->leading_zero, c->cell_width, c->cell_height };

		h = hash(h, words, sizeof(words));
		h = hash(h, c->x, sizeof(c->x));
		h = hash(h, c->y, sizeof(c->y));
		for (y = 0; y < c->cell_height; y++)
			h = hash(h, c->cells + (size_t)y * c->stride, (size_t)c->cell_width * 40);
	}
	return h ? h : 1;       /* 0 is the library's own face */
}
