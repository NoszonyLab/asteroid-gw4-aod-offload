// SPDX-License-Identifier: GPL-2.0-only
// The face: its metadata, its images, and the arithmetic of the LPD firmware
// for a preview. No hardware here.
#include "aod_offload.h"
#include "glyphs.h"
#include <errno.h>
#include <string.h>

#define PAGE(x) (((size_t)(x) + 4095) & ~(size_t)4095)
#define CLOCK_W (4 * GLYPH_W + COLON_W)

struct place {
	int digit_x[4], colon_x, y;
	size_t bg, canvas, font, end;
	size_t cell;                    /* every glyph starts on a page */
};

static int place(const struct aod_face *f, struct place *p)
{
	int x = (f->width - CLOCK_W) / 2 + f->shift_x;
	size_t frame;

	if (f->width <= 0 || f->height <= 0 || f->width > 1024 || f->height > 1024)
		return -EINVAL;
	if (f->shift_x > AOD_MAX_SHIFT || f->shift_x < -AOD_MAX_SHIFT ||
	    f->shift_y > AOD_MAX_SHIFT || f->shift_y < -AOD_MAX_SHIFT)
		return -EINVAL;
	p->y = (f->height - GLYPH_H) / 2 + f->shift_y;
	if (x < 0 || p->y < 0 || x + CLOCK_W > f->width || p->y + GLYPH_H > f->height)
		return -EINVAL;
	p->digit_x[0] = x;
	p->digit_x[1] = x + GLYPH_W;
	p->colon_x = x + 2 * GLYPH_W;
	p->digit_x[2] = p->colon_x + COLON_W;
	p->digit_x[3] = p->digit_x[2] + GLYPH_W;
	frame = PAGE((size_t)f->width * f->height * 4);
	p->cell = PAGE(GLYPH_W * GLYPH_H * 4);
	p->bg = 0;
	p->canvas = frame;
	p->font = 2 * frame;
	p->end = p->font + 10 * p->cell;
	/* mmap of the device refuses a mapping of the whole memory */
	return p->end < LPD_RMEM_SIZE ? 0 : -EFBIG;
}

int aod_offset_minutes(long gmtoff, int kernel_minuteswest)
{
	long offset = (gmtoff + (gmtoff < 0 ? -30 : 30)) / 60 + kernel_minuteswest;

	return (int)(offset % 1440);
}

int aod_meta(const struct aod_face *f, struct lpd_composer *m)
{
	struct place p;
	struct lpd_resource *r = m->resources;
	struct lpd_layout *l = m->layouts;
	uint32_t w = f->width, h = f->height;
	int i, e = place(f, &p);

	if (e)
		return e;
	if (f->offset <= -1440 || f->offset >= 1440)
		return -EINVAL;
	memset(m, 0, sizeof(*m));
	m->version = LPD_META_VERSION;
	m->enable = 1;

	r[0] = (struct lpd_resource){ .type = LPD_RSC_BG, .width = w, .height = h,
		.format = LPD_ARGB8888, .buf_type = LPD_BUF_DRAM, .size = w * h * 4, .addr = p.bg };
	r[1] = r[0];
	r[1].type = LPD_RSC_CANVAS;
	r[1].addr = p.canvas;
	r[2] = (struct lpd_resource){ .type = LPD_RSC_FONT1, .width = GLYPH_W, .height = GLYPH_H,
		.format = LPD_ARGB8888, .aux = { 10, GLYPH_W, GLYPH_H },
		.buf_type = LPD_BUF_DRAM, .size = 10 * GLYPH_W * GLYPH_H * 4, .addr = p.font };
	m->resource_cnt = 3;

	l[0] = (struct lpd_layout){ .type = LPD_LAYOUT_BG, .z = 1, .rsc = { LPD_RSC_BG } };
	l[1] = (struct lpd_layout){ .type = LPD_LAYOUT_CANVAS, .z = 1, .rsc = { LPD_RSC_CANVAS } };
	l[2] = (struct lpd_layout){ .type = LPD_LAYOUT_DIGITAL, .z = 1 };
	l[2].aux[LPD_CLOCK_FORMAT] = f->hour12 ? LPD_HOUR_1_12 : LPD_HOUR_0_23;
	l[2].aux[LPD_CLOCK_OFFSET] = f->offset ? LPD_OFFSET_BASE + f->offset : 0;
	l[2].aux[LPD_CLOCK_NO_ZERO] = f->hour12 ? 1 : 0;
	for (i = 0; i < 4; i++) {
		l[2].pos[i].x = p.digit_x[i];
		l[2].pos[i].y = p.y;
		l[2].rsc[i] = LPD_RSC_FONT1;
	}
	m->layout_cnt = 3;
	return 0;
}

static void put(uint8_t *p, uint32_t color, uint8_t alpha)
{
	p[0] = color;
	p[1] = color >> 8;
	p[2] = color >> 16;
	p[3] = alpha;
}

int aod_draw(const struct aod_face *f, uint8_t *rmem, size_t size)
{
	struct place p;
	int i, d, x, y, e = place(f, &p);

	if (e)
		return e;
	if (size < p.end)
		return -EFBIG;
	for (i = 0; i < f->width * f->height; i++)
		put(rmem + p.bg + i * 4, 0, 255);
	memset(rmem + p.canvas, 0, (size_t)f->width * f->height * 4);
	for (y = 0; y < GLYPH_H; y++)
		for (x = 0; x < COLON_W; x++) {
			unsigned a = glyph_colon[y * COLON_W + x];
			uint32_t c = ((f->color >> 16 & 255) * a / 255) << 16 |
				((f->color >> 8 & 255) * a / 255) << 8 | ((f->color & 255) * a / 255);

			put(rmem + p.bg + ((size_t)(p.y + y) * f->width + p.colon_x + x) * 4, c, 255);
		}
	for (d = 0; d < 10; d++)
		for (i = 0; i < GLYPH_W * GLYPH_H; i++)
			put(rmem + p.font + d * p.cell + i * 4, f->color, glyph_digits[d * GLYPH_W * GLYPH_H + i]);
	return 0;
}

void aod_sensor(struct lpd_sensor *s)
{
	memset(s, 0, sizeof(*s));
	s->tick = 60;                   /* what the kernel puts in place of 0 */
	s->br_mode = LPD_BR_MANUAL;
}

void aod_preview(const struct aod_face *f, const uint8_t *rmem, int hour, int minute, uint8_t *out)
{
	struct lpd_composer m;
	struct place p;
	int n[4], i, x, y, t = hour * 60 + minute;

	if (aod_meta(f, &m) || place(f, &p))
		return;
	t = ((t + f->offset) % 1440 + 1440) % 1440;
	hour = t / 60;
	if (f->hour12)
		hour = hour % 12 ? hour % 12 : 12;
	n[0] = hour / 10;
	n[1] = hour % 10;
	n[2] = t % 60 / 10;
	n[3] = t % 60 % 10;
	memcpy(out, rmem + p.bg, (size_t)f->width * f->height * 4);
	for (i = 0; i < 4; i++) {
		if (i == 0 && n[0] == 0 && m.layouts[2].aux[LPD_CLOCK_NO_ZERO])
			continue;
		for (y = 0; y < GLYPH_H; y++)
			for (x = 0; x < GLYPH_W; x++) {
				const uint8_t *s = rmem + p.font + n[i] * p.cell + (y * GLYPH_W + x) * 4;
				uint8_t *d = out + ((size_t)(p.y + y) * f->width + p.digit_x[i] + x) * 4;
				int c;

				for (c = 0; c < 3; c++)
					d[c] = (s[c] * s[3] + d[c] * (255 - s[3])) / 255;
			}
	}
}
