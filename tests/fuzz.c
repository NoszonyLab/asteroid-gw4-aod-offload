// SPDX-License-Identifier: GPL-2.0-only
/*
 * Pictures from anywhere, against the model of the kernel. With libFuzzer (make fuzz),
 * or on its own with pictures made up from a seed:
 *
 *     tests/fuzz-self COUNT [SEED]
 *
 * The directory AOD_FUZZ_DUMP gets what the library would hand to the kernel for every
 * picture that it took, as `aod-offload dump` writes it, for tests/firmware.py.
 */
#include "kernel.h"

struct input {
	const uint8_t *p;
	size_t n;
};

static uint32_t byte(struct input *in)
{
	if (!in->n)
		return 0;
	in->n--;
	return *in->p++;
}

/* mostly between low and high, or one of what breaks things */
static uint32_t number(struct input *in, uint32_t low, uint32_t high)
{
	static const uint32_t odd[] = { 0, 1, 0x7f, 0xff, 0x100, 0xffff, 0x10000, 0x10001, 0x40000000,
		0x7fffffff, 0x80000000, 0xfffffff0, 0xffffffff };
	uint32_t what = byte(in), value = byte(in);

	value |= byte(in) << 8;
	if (what == 0)
		return odd[value % (sizeof(odd) / sizeof(odd[0]))];
	if (what == 1)
		return low - 1;
	if (what == 2)
		return high + 1;
	if (what < 16)
		return value & 1 ? low : high;
	return high >= low ? low + value % ((uint64_t)high - low + 1) : low;
}

/* as large as the structure says, so that the sanitizer sees anything read behind it */
static uint8_t *pixels(uint32_t stride, uint32_t line, uint32_t lines, uint32_t seed)
{
	uint64_t i, size = (uint64_t)stride * (lines - 1) + line;
	uint8_t *p;

	/* more than the limits let pass */
	if (!lines || size > 80 << 20)
		size = 1;
	p = calloc(size, 1);
	assert(p);
	for (i = 0; i < size && i < 8 << 20; i++) {
		seed = seed * 1103515245 + 12345;
		p[i] = seed >> 16;
	}
	return p;
}

static const char *out;
static unsigned long taken;
static char state[] = "/dev/shm/aod-XXXXXX";

static void remove_state(void)
{
	char path[64];

	snprintf(path, sizeof(path), "%s/unclean", state);
	unlink(path);
	rmdir(state);
}

static void dump(void)
{
	const struct lpd_resource *last = &k.composer.resources[k.composer.resource_cnt - 1];
	size_t end = last->addr + 10 * AOD_PAGE(last->width * last->height * 4);
	char path[256];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%06lu", out, taken);
	f = fopen(path, "wb");
	assert(f && fwrite(&k.composer, sizeof(k.composer), 1, f) == 1 && fwrite(k.mem, end, 1, f) == 1);
	assert(!fclose(f));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	struct input in = { data, size };
	/* the size is the word of the caller: there is as much as it says, up to the limit */
	static union { struct aod_clock c; uint8_t bytes[4096]; } clocks[2];
	static union { struct aod_picture p; uint8_t bytes[4096]; } picture;
	struct aod_picture p = { .size = sizeof(p) };
	uint8_t *mem[3] = { NULL };
	uint32_t i, d;
	int e;

	out = getenv("AOD_FUZZ_DUMP");
	if (!getenv("AOD_OFFLOAD_STATE"))
		assert(mkdtemp(state) && !setenv("AOD_OFFLOAD_STATE", state, 1) && !atexit(remove_state));
	memset(clocks, 0, sizeof(clocks));
	memset(&picture, 0, sizeof(picture));
	if (byte(&in) > 250)
		p.size = number(&in, 0, sizeof(picture));
	if (byte(&in) > 250)
		picture.bytes[number(&in, 0, 4095) % 4096] = byte(&in);
	p.width = byte(&in) < 250 ? 450 : number(&in, 0, 1024);
	p.height = byte(&in) < 250 ? 450 : number(&in, 0, 1024);
	p.shift = number(&in, 0, AOD_MAX_SHIFT);
	p.stride = number(&in, p.width * 4, p.width * 4 + 64);
	p.clock_count = byte(&in) < 250 ? 1 + byte(&in) % 2 : number(&in, 0, 3);
	if (byte(&in) < 200)
		p.background = mem[0] = pixels(p.stride, p.width * 4, p.height, byte(&in));
	for (i = 0; i < 2; i++) {
		struct aod_clock *c = &clocks[i].c;

		if (byte(&in) > 250)
			clocks[i].bytes[number(&in, 0, 4095) % 4096] = byte(&in);
		c->size = byte(&in) < 250 ? sizeof(*c) : number(&in, 0, sizeof(clocks[i]));
		c->digits = byte(&in) < 250 ? 1 + byte(&in) % 15 : number(&in, 0, 16);
		c->hours = byte(&in) < 250 ? byte(&in) % 2 : number(&in, 0, 2);
		c->leading_zero = byte(&in) < 250 ? byte(&in) % 2 : number(&in, 0, 2);
		c->cell_width = number(&in, AOD_MIN_CELL, AOD_MAX_CELL);
		c->cell_height = number(&in, AOD_MIN_CELL, AOD_MAX_CELL);
		c->stride = number(&in, c->cell_width * 40, c->cell_width * 40 + 64);
		for (d = 0; d < AOD_DIGITS; d++)
			if (c->digits >> d & 1 || byte(&in) > 250) {
				c->x[d] = number(&in, p.shift, 450 - p.shift - c->cell_width);
				c->y[d] = number(&in, p.shift, 450 - p.shift - c->cell_height);
			}
		if (byte(&in) < 250)
			c->cells = mem[1 + i] = pixels(c->stride, c->cell_width * 40, c->cell_height, byte(&in));
		if (byte(&in) < 250)
			p.clocks[i] = c;
	}
	picture.p = p;
	e = aod_offload_check(&picture.p);
	assert(aod_offload_arm_picture(&picture.p) == e);
	if (!e) {
		assert(k.composer.enable && !lpd_check(&k.composer, 450, 450, k.mapped));
		if (out)
			dump();
		taken++;
		doze_suspend();
		assert(k.state == DRAWING);
		wake();
	} else {
		assert(!k.composer.enable);
	}
	aod_offload_disarm();
	assert(!k.composer.enable);
	for (i = 0; i < 3; i++)
		free(mem[i]);
	return 0;
}

#ifdef SELF
int main(int argc, char **argv)
{
	unsigned long i, count = argc > 1 ? strtoul(argv[1], NULL, 0) : 1000;
	uint64_t s = argc > 2 ? strtoull(argv[2], NULL, 0) : 1;
	uint8_t data[256];
	size_t j;

	s = s * 0x9e3779b97f4a7c15u | 1;
	for (i = 0; i < count; i++) {
		for (j = 0; j < sizeof(data); j++) {
			s ^= s << 13;
			s ^= s >> 7;
			s ^= s << 17;
			data[j] = s >> 32;
		}
		LLVMFuzzerTestOneInput(data, sizeof(data));
	}
	printf("%lu pictures, %lu of them taken\n", count, taken);
	return taken ? 0 : 1;
}
#endif
