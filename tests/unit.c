// SPDX-License-Identifier: GPL-2.0-only
// The hand-over against a model of the kernel driver, and the limits of pictures.
#include "kernel.h"

static char state_dir[] = "./state-XXXXXX";

static int marker(void)
{
	char path[64], c = '0';
	int f;

	snprintf(path, sizeof(path), "%s/unclean", state_dir);
	f = open(path, O_RDONLY);
	if (f < 0)
		return 0;
	assert(read(f, &c, 1) == 1);
	close(f);
	return c - '0';
}

static void clear(void)
{
	char path[64];

	snprintf(path, sizeof(path), "%s/unclean", state_dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/refused", state_dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/suspects", state_dir);
	unlink(path);
}

/* every case in a process of its own: the library keeps its state */
static void run(const char *name, void (*f)(void))
{
	int s;
	pid_t pid;

	fflush(stdout);
	pid = fork();
	if (!pid) {
		f();
		exit(0);
	}
	assert(waitpid(pid, &s, 0) == pid);
	if (s) {
		printf("%s: failed\n", name);
		clear();
		rmdir(state_dir);
		exit(1);
	}
	printf("%s: ok\n", name);
}

static void cycle(void)
{
	int i;

	assert(!aod_offload_running());
	assert(aod_offload_arm(0) == 0 && marker() == 1);
	assert(!aod_offload_running());
	doze_suspend();
	assert(aod_offload_running());
	assert(k.sensor.tick == 60 && k.sensor.br_mode == LPD_BR_MANUAL);
	for (i = 0; i < 50; i++) {      /* refreshes */
		assert(aod_offload_arm(0) == -EBUSY);
		wake();
		assert(aod_offload_arm(i & 1) == 0 && marker() == 1);
		assert(k.composer.layouts[2].aux[LPD_CLOCK_FORMAT] == (i & 1 ? LPD_HOUR_1_12 : LPD_HOUR_0_23));
		doze_suspend();
		assert(aod_offload_running() && k.refs == 1);
	}
	wake();
	aod_offload_disarm();
	assert(marker() == 0 && !k.composer.enable && k.refs == 0);
	doze_suspend();                 /* the display goes off unarmed */
	assert(!aod_offload_running() && k.refs == 0);
}

static void failure(void)
{
	int i;

	k.broken = 1;
	assert(aod_offload_arm(0) == 0);
	doze_suspend();
	assert(!aod_offload_running() && k.refs == 1);
	aod_offload_failed();
	assert(!k.composer.enable && marker() == 0);
	for (i = 0; i < 10; i++) {
		wake();
		assert(aod_offload_arm(0) == -EIO);
		doze_suspend();
	}
	assert(k.refs == 1);            /* nothing leaks any more */
}

static void missing(void)
{
	k.missing = 1;
	assert(aod_offload_init() == -ENOENT);
	assert(aod_offload_arm(0) == -ENOENT && !aod_offload_running() && marker() == 0);
	aod_offload_failed();
	aod_offload_disarm();
	assert(aod_offload_arm(0) == -EIO);
}

static void crash(void)
{
	assert(aod_offload_arm(0) == 0);
	doze_suspend();
	_exit(0);
}

/* the compositor died with the block armed and starts again */
static void restart(void)
{
	k.composer.enable = 1;
	assert(aod_offload_init() == 0 && !k.composer.enable && marker() == 0);
	clear();
	cycle();
}

static void refuse(void)
{
	assert(marker() == 2);
	assert(aod_offload_init() == 0 && marker() == 2);
	assert(aod_offload_arm(0) == -EPERM && !k.composer.enable);
	assert(aod_offload_arm(0) == -EPERM);
}

static void reset(void)
{
	assert(aod_offload_reset() == 0 && marker() == 0);
	assert(aod_offload_arm(0) == 0);
	aod_offload_disarm();
}

static void no_state(void)
{
	setenv("AOD_OFFLOAD_STATE", "/proc/none", 1);
	assert(aod_offload_arm(0) < 0 && !k.composer.enable);
}

static void time_zone(void)
{
	setenv("TZ", "Asia/Kathmandu", 1);      /* UTC+5:45 */
	assert(aod_offload_arm(0) == 0);
	assert(k.composer.layouts[2].aux[LPD_CLOCK_OFFSET] == 1440 + 345);
	setenv("TZ", "America/St_Johns", 1);    /* whatever the season, west */
	assert(aod_offload_arm(0) == 0);
	assert(k.composer.layouts[2].aux[LPD_CLOCK_OFFSET] % 30 == 0);
	assert(k.composer.layouts[2].aux[LPD_CLOCK_OFFSET] < 1440);
	setenv("TZ", "UTC", 1);
	assert(aod_offload_arm(0) == 0 && k.composer.layouts[2].aux[LPD_CLOCK_OFFSET] == 0);
}

static void arithmetic(void)
{
	struct aod_face f = { .width = 450, .height = 450, .color = 0xffffff };
	struct lpd_composer m;
	uint8_t *small = malloc(4096);

	assert(aod_offset_minutes(0, 0) == 0);
	assert(aod_offset_minutes(3600, 0) == 60);
	assert(aod_offset_minutes(3600, -60) == 0);     /* the kernel has it already */
	assert(aod_offset_minutes(7200, -60) == 60);    /* summer began since */
	assert(aod_offset_minutes(-12600, 0) == -210);
	assert(aod_offset_minutes(14 * 3600, 0) == 840);
	assert(aod_meta(&f, &m) == 0);
	f.shift_x = AOD_MAX_SHIFT + 1;
	assert(aod_meta(&f, &m) == -EINVAL);
	f.shift_x = 0;
	f.width = 300;
	assert(aod_meta(&f, &m) == -EINVAL);
	f.width = 450;
	f.offset = 1440;
	assert(aod_meta(&f, &m) == -EINVAL);
	assert(aod_draw(&f, small, 4096) == -EFBIG);
	free(small);
}

// The face of the library, as earlier versions sent it
static uint64_t fnv(uint64_t h, const void *data, size_t size)
{
	const uint8_t *p = data;

	while (size--)
		h = (h ^ *p++) * 0x100000001b3u;
	return h;
}

static void own_face(void)
{
	static const struct { int hour12, offset, x, y; uint64_t hash; } cases[] = {
		{ 0, 0, 0, 0, 0xdd6093336f031089u },
		{ 1, 0, 0, 0, 0x952de1945ed7424eu },
		{ 0, 60, 0, 0, 0x19bd1aec176d4fc6u },
		{ 1, 345, 0, 0, 0x5c9b8b8721199299u },
		{ 0, -330, 0, 0, 0x9b93d484c916fe33u },
		{ 0, 0, 10, -10, 0x8e37dba567e9e735u },
		{ 1, 0, -7, 3, 0xca6d6ab92bedcd82u },
	};
	unsigned i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct aod_face f = { .width = 450, .height = 450, .hour12 = cases[i].hour12, .offset = cases[i].offset,
			.shift_x = cases[i].x, .shift_y = cases[i].y, .color = 0xb4b4b4 };
		struct lpd_composer m;
		uint8_t *mem = calloc(1, LPD_RMEM_SIZE);

		assert(mem && !aod_meta(&f, &m) && !aod_draw(&f, mem, LPD_RMEM_SIZE));
		assert(!lpd_check(&m, 450, 450, LPD_RMEM_SIZE - 4096));
		assert(fnv(fnv(0xcbf29ce484222325u, &m, sizeof(m)), mem, LPD_RMEM_SIZE) == cases[i].hash);
		free(mem);
	}
}

static struct aod_picture P;
static struct aod_clock C[2];
static uint8_t cells[10 * AOD_MAX_CELL * 4 * AOD_MAX_CELL], background[450 * 450 * 4];

static void base(void)
{
	C[0] = (struct aod_clock){ .size = sizeof(C[0]), .digits = 15, .x = { 77, 145, 237, 305 },
		.y = { 177, 177, 177, 177 }, .hours = AOD_HOURS_24, .leading_zero = 1,
		.cell_width = 68, .cell_height = 96, .stride = 680 * 4, .cells = cells };
	C[1] = (struct aod_clock){ .size = sizeof(C[1]), .digits = 12, .x = { 0, 0, 100, 140 },
		.y = { 0, 0, 300, 310 }, .hours = AOD_HOURS_12, .leading_zero = 0,
		.cell_width = 40, .cell_height = 50, .stride = 400 * 4, .cells = cells };
	P = (struct aod_picture){ .size = sizeof(P), .width = 450, .height = 450, .shift = 10, .stride = 450 * 4,
		.clock_count = 2, .background = background, .clocks = { &C[0], &C[1] } };
}

static int copied(void)
{
	struct aod_picture_copy copy;

	return aod_picture_copy(&P, &copy);
}

#define PICTURE(change, result) do { base(); change; assert(copied() == (result)); } while (0)

static void picture_limits(void)
{
	union { struct aod_picture p; uint8_t bytes[8192]; } big;
	union { struct aod_clock c; uint8_t bytes[8192]; } big_clock;
	struct aod_picture_copy copy;

	PICTURE(, 0);
	assert(aod_picture_copy(NULL, &copy) == -EINVAL);
	PICTURE(P.size--, -EINVAL);
	PICTURE(P.size = 0, -EINVAL);
	memset(&big, 0, sizeof(big));
	base();
	big.p = P;
	big.p.size = 4096;
	assert(aod_picture_copy(&big.p, &copy) == 0);
	big.p.size = 4097;
	assert(aod_picture_copy(&big.p, &copy) == -EINVAL);
	big.p.size = 4096;
	big.bytes[4095] = 1;
	assert(aod_picture_copy(&big.p, &copy) == -ENOTSUP);
	big.bytes[4095] = 0;
	big.bytes[sizeof(P)] = 1;
	assert(aod_picture_copy(&big.p, &copy) == -ENOTSUP);
	memset(&big_clock, 0, sizeof(big_clock));
	big_clock.c = C[0];
	big_clock.c.size = sizeof(C[0]) + 8;
	PICTURE(P.clocks[0] = &big_clock.c, 0);
	big_clock.bytes[sizeof(C[0]) + 7] = 1;
	PICTURE(P.clocks[0] = &big_clock.c, -ENOTSUP);
	PICTURE(C[1].size--, -EINVAL);

	PICTURE(P.width = 1024; P.stride = 4096, 0);
	PICTURE(P.width = 1025; P.stride = 4100, -ENOTSUP);
	PICTURE(P.height = 1024, 0);
	PICTURE(P.height = 1025, -ENOTSUP);
	PICTURE(P.width = 0, -EINVAL);
	PICTURE(P.height = 0, -EINVAL);
	PICTURE(P.shift = 11, -EINVAL);
	PICTURE(P.shift = 0, 0);
	PICTURE(P.stride--, -EINVAL);
	PICTURE(P.stride = 1 << 16, 0);
	PICTURE(P.stride = (1 << 16) + 1, -EINVAL);
	PICTURE(P.background = NULL; P.stride = 0, 0);
	PICTURE(P.background = NULL; P.stride = 1 << 20, 0);
	PICTURE(P.clock_count = 1, 0);
	PICTURE(P.clock_count = 0, -EINVAL);
	PICTURE(P.clock_count = 3, -ENOTSUP);
	PICTURE(P.clocks[0] = NULL, -EINVAL);
	PICTURE(P.clocks[1] = NULL, -EINVAL);
	PICTURE(P.clock_count = 1; P.clocks[1] = NULL, 0);

	PICTURE(C[0].digits = 0; memset(C[0].x, 0, 16); memset(C[0].y, 0, 16), -EINVAL);
	PICTURE(C[0].digits = 31, -ENOTSUP);
	PICTURE(C[0].digits = 16, -ENOTSUP);
	PICTURE(C[0].hours = 2, -ENOTSUP);
	PICTURE(C[0].leading_zero = 2, -EINVAL);
	PICTURE(C[0].cell_width = 8, 0);
	PICTURE(C[0].cell_width = 7, -ENOTSUP);
	PICTURE(C[0].cell_height = 8, 0);
	PICTURE(C[0].cell_height = 7, -ENOTSUP);
	PICTURE(C[0].cell_width = 200; C[0].stride = 8000; C[0].x[3] = 240, 0);
	PICTURE(P.width = 1024; P.stride = 4096; C[0].cell_width = 201; C[0].stride = 8040, -ENOTSUP);
	PICTURE(C[0].cell_height = 200, 0);
	PICTURE(C[0].cell_height = 201, -ENOTSUP);
	PICTURE(C[0].cells = NULL, -EINVAL);
	PICTURE(C[0].stride--, -EINVAL);
	PICTURE(C[0].stride = 1 << 16, 0);
	PICTURE(C[0].stride = (1 << 16) + 1, -EINVAL);
	PICTURE(C[0].x[0] = 10, 0);
	PICTURE(C[0].x[0] = 9, -EINVAL);
	PICTURE(C[0].x[0] = INT32_MIN, -EINVAL);
	PICTURE(C[0].x[0] = INT32_MAX, -EINVAL);
	PICTURE(C[0].y[0] = 10, 0);
	PICTURE(C[0].y[0] = 9, -EINVAL);
	PICTURE(C[0].y[3] = INT32_MAX, -EINVAL);
	PICTURE(C[0].x[3] = 450 - 68 - 10, 0);
	PICTURE(C[0].x[3] = 450 - 68 - 9, -EINVAL);
	PICTURE(C[0].y[3] = 450 - 96 - 10, 0);
	PICTURE(C[0].y[3] = 450 - 96 - 9, -EINVAL);
	PICTURE(P.shift = 0; C[0].x[0] = 0; C[0].y[0] = 0, 0);
	PICTURE(P.shift = 0; C[0].x[0] = -1, -EINVAL);
	PICTURE(P.shift = 0; C[0].x[3] = 450 - 68; C[0].y[3] = 450 - 96, 0);
	PICTURE(C[1].x[0] = 1, -EINVAL);
	PICTURE(C[1].y[1] = 1, -EINVAL);
	PICTURE(C[1].x[2] = 9, -EINVAL);
}

#define PLACE(change, result) do { \
		struct aod_place place = { 0, 0, 0 }; \
		change; \
		assert(aod_picture_meta(&copy, &place, &m) == (result)); \
		assert(aod_picture_draw(&copy, &place, mem, MAP) == (result)); \
	} while (0)
#define MAP (LPD_RMEM_SIZE - 4096)

static void picture_place(void)
{
	const struct aod_place place = { 0, 0, 0 };
	struct aod_picture_copy copy;
	struct lpd_composer m;
	uint8_t *mem = malloc(MAP);
	size_t end;

	base();
	P.shift = 5;
	assert(!aod_picture_copy(&P, &copy));
	PLACE(, 0);
	PLACE(place.shift_x = -5, 0);
	PLACE(place.shift_x = 5, 0);
	PLACE(place.shift_x = -6, -EINVAL);
	PLACE(place.shift_x = 6, -EINVAL);
	PLACE(place.shift_y = -5, 0);
	PLACE(place.shift_y = 5, 0);
	PLACE(place.shift_y = -6, -EINVAL);
	PLACE(place.shift_y = 6, -EINVAL);
	PLACE(place.offset = 1439, 0);
	PLACE(place.offset = 1440, -EINVAL);
	PLACE(place.offset = -1439, 0);
	PLACE(place.offset = -1440, -EINVAL);
	assert(!aod_picture_meta(&copy, &place, &m));
	end = m.resources[3].addr + 10 * AOD_PAGE(40 * 50 * 4);
	assert(aod_picture_draw(&copy, &place, mem, end) == 0);
	assert(aod_picture_draw(&copy, &place, mem, end - 1) == -EFBIG);
	free(mem);
}

static void picture_pixels(void)
{
	struct aod_place place = { -60, 3, -4 };
	struct aod_picture_copy copy;
	struct lpd_composer m;
	uint8_t *mem = malloc(MAP);
	uint32_t x, y, d;
	size_t i;

	for (i = 0; i < sizeof(cells); i++)
		cells[i] = i * 7 + (i >> 9);
	for (i = 0; i < sizeof(background); i++)
		background[i] = i * 5 + (i >> 11);
	base();
	memset(mem, 0xa5, MAP);
	assert(!aod_picture_copy(&P, &copy) && !aod_picture_meta(&copy, &place, &m));
	assert(!aod_picture_draw(&copy, &place, mem, MAP));
	for (y = 0; y < 450; y++)
		for (x = 0; x < 450; x++) {
			const uint8_t *is = mem + m.resources[0].addr + (y * 450 + x) * 4;
			int inside = x >= 3 && y + 4 < 450;
			const uint8_t *was = background + (inside ? ((y + 4) * 450 + x - 3) * 4 : 0);

			for (d = 0; d < 3; d++)
				assert(is[d] == (inside ? was[d] * was[3] / 255 : 0));
			assert(is[3] == 255);
		}
	for (i = 0; i < 450 * 450 * 4; i++)
		assert(mem[m.resources[1].addr + i] == 0);
	for (i = 0; i < 2; i++)
		for (d = 0; d < 10; d++)
			for (y = 0; y < C[i].cell_height; y++)
				assert(!memcmp(mem + m.resources[2 + i].addr + d * AOD_PAGE(C[i].cell_width * C[i].cell_height * 4) +
					       y * C[i].cell_width * 4,
					       cells + y * C[i].stride + d * C[i].cell_width * 4, C[i].cell_width * 4));
	assert(m.layouts[2].pos[0].x == 80 && m.layouts[2].pos[0].y == 173 && m.layouts[3].pos[3].x == 143);
	assert(m.layouts[2].rsc[0] == LPD_RSC_FONT1 && m.layouts[3].rsc[0] == 0 && m.layouts[3].rsc[2] == LPD_RSC_FONT1 + 1);
	assert(m.layouts[2].aux[LPD_CLOCK_FORMAT] == LPD_HOUR_0_23 && m.layouts[2].aux[LPD_CLOCK_NO_ZERO] == 0);
	assert(m.layouts[3].aux[LPD_CLOCK_FORMAT] == LPD_HOUR_1_12 && m.layouts[3].aux[LPD_CLOCK_NO_ZERO] == 1);
	assert(m.layouts[2].aux[LPD_CLOCK_OFFSET] == 1380);
	free(mem);
}

static void picture_hash(void)
{
	struct aod_picture_copy copy;
	uint64_t h[12];
	unsigned n = 0, i, j;

#define HASH(change) do { base(); change; assert(!aod_picture_copy(&P, &copy)); h[n++] = aod_picture_hash(&copy); } while (0)
	HASH();
	HASH(C[0].x[0]++);
	HASH(C[0].y[2]--);
	HASH(C[0].digits = 14; C[0].x[0] = C[0].y[0] = 0);
	HASH(C[1].leading_zero = 1);
	HASH(C[1].hours = AOD_HOURS_24);
	HASH(C[0].cell_width--);
	HASH(C[0].cell_height--);
	HASH(P.clock_count = 1);
	HASH(P.background = NULL);
	background[450 * 450 * 4 - 1] ^= 1;
	HASH();
	background[450 * 450 * 4 - 1] ^= 1;
	cells[95 * 680 * 4 + 680 * 4 - 1] ^= 1;
	HASH();
	cells[95 * 680 * 4 + 680 * 4 - 1] ^= 1;
	for (i = 0; i < n; i++)
		for (j = 0; j < i; j++)
			assert(h[i] != h[j]);
	base();
	P.shift = 2;
	assert(!aod_picture_copy(&P, &copy) && aod_picture_hash(&copy) == h[0]);
}

static struct lpd_composer two_clocks(uint32_t w, uint32_t h)
{
	const struct aod_place place = { 0, 0, 0 };
	struct aod_picture_copy copy;
	struct lpd_composer m;
	int i;

	base();
	P.width = w;
	P.height = h;
	P.shift = 0;
	P.stride = w * 4;
	for (i = 0; i < 2; i++) {
		C[i].digits = i ? 12 : 15;
		C[i].cell_width = C[i].cell_height = 40;
		memset(C[i].x, 0, sizeof(C[i].x));
		memset(C[i].y, 0, sizeof(C[i].y));
	}
	assert(!aod_picture_copy(&P, &copy) && !aod_picture_meta(&copy, &place, &m));
	return m;
}

static void resize(struct lpd_resource *r, uint32_t w, uint32_t h)
{
	r->width = r->aux[1] = w;
	r->height = r->aux[2] = h;
	r->size = 10 * w * h * 4;
}

static int frames(uint32_t w, uint32_t h)
{
	struct lpd_composer m = two_clocks(450, 450);
	uint32_t at = 0;
	int i;

	for (i = 0; i < 4; i++) {
		if (i < 2) {
			m.resources[i].width = w;
			m.resources[i].height = h;
			m.resources[i].size = w * h * 4;
		}
		m.resources[i].addr = at;
		at += (i < 2 ? 1 : 10) * AOD_PAGE(m.resources[i].width * m.resources[i].height * 4);
	}
	return lpd_check(&m, w, h, MAP);
}

#define SEEN(change, result) do { \
		struct lpd_composer m = two_clocks(450, 450); \
		struct lpd_resource *r = m.resources; \
		struct lpd_layout *l = m.layouts; \
		(void)r; (void)l; \
		change; \
		assert(lpd_check(&m, 450, 450, MAP) == (result)); \
	} while (0)
#define SEEN_BAD(change) SEEN(change, -EINVAL)

static void last_look(void)
{
	struct lpd_composer ok = two_clocks(450, 450);
	uint32_t end = ok.resources[3].addr + 10 * AOD_PAGE(40 * 40 * 4);
	int i;

	SEEN(, 0);
	assert(lpd_check(&ok, 450, 450, end) == 0);
	assert(lpd_check(&ok, 450, 450, end - 1) == -EINVAL);
	SEEN_BAD(m.version++);
	SEEN_BAD(m.crc = 1);
	SEEN_BAD(m.enable = 0);
	SEEN_BAD(m.enable = 2);
	SEEN_BAD(m.xres = 450);
	SEEN_BAD(m.yres = 450);
	SEEN_BAD(m.log_level = 1);
	assert(frames(200, 450) == 0 && frames(199, 450) == -EINVAL);
	assert(frames(450, 200) == 0 && frames(450, 199) == -EINVAL);
	assert(frames(1024, 450) == 0 && frames(1025, 450) == -EINVAL);
	assert(frames(450, 1024) == 0 && frames(450, 1025) == -EINVAL);
	SEEN_BAD(m.resource_cnt = m.layout_cnt = 2; memset(r + 2, 0, 2 * sizeof(*r)); memset(l + 2, 0, 2 * sizeof(*l)));
	SEEN(m.resource_cnt = m.layout_cnt = 3; memset(r + 3, 0, sizeof(*r)); memset(l + 3, 0, sizeof(*l)), 0);
	SEEN_BAD(m.resource_cnt = m.layout_cnt = 5; r[4] = r[3]; r[4].type++; r[4].addr = end; l[4] = l[3];
		 l[4].rsc[2]++; l[4].rsc[3]++);
	SEEN_BAD(m.resource_cnt = m.layout_cnt = 0x80000000);
	SEEN_BAD(m.layout_cnt = 3; memset(l + 3, 0, sizeof(*l)));
	SEEN_BAD(m.resource_cnt = 3; memset(r + 3, 0, sizeof(*r)));
	SEEN_BAD(r[4].type = 1);
	SEEN_BAD(r[9].addr = 1);
	SEEN_BAD(l[4].type = 1);
	SEEN_BAD(l[12].pad1[1] = 1);
	for (i = 0; i < 4; i++) {
		SEEN_BAD(r[i].pad0[2] = 1);
		SEEN_BAD(r[i].pad1[2] = 1);
		SEEN_BAD(r[i].pad2[2] = 1);
		SEEN_BAD(r[i].format = 12);
		SEEN_BAD(r[i].buf_type = 0);
		SEEN_BAD(r[i].type++);
		SEEN_BAD(r[i].size++);
		SEEN_BAD(r[i].aux[7] = 1);
		SEEN_BAD(r[i].addr = 0xfffff000);
		SEEN_BAD(l[i].pad0[2] = 1);
		SEEN_BAD(l[i].pad1[1] = 1);
		SEEN_BAD(l[i].z = 0);
		SEEN_BAD(l[i].rotation = 1);
		SEEN_BAD(l[i].type++);
		SEEN_BAD(l[i].rsc[9] = 1);
		SEEN_BAD(l[i].rsc[4] = 1);
		SEEN_BAD(l[i].aux[7] = 1);
		SEEN_BAD(l[i].pos[9].y = 1);
		SEEN_BAD(l[i].pos[4].x = 1);
	}
	for (i = 0; i < 2; i++) {
		SEEN_BAD(r[i].width--);
		SEEN_BAD(r[i].height--);
		SEEN_BAD(r[i].aux[0] = 1);
		SEEN_BAD(l[i].rsc[0] = 0);
		SEEN_BAD(l[i].rsc[1] = 1);
		SEEN_BAD(l[i].aux[0] = 1);
		SEEN_BAD(l[i].pos[0].x = 1);
	}
	SEEN_BAD(r[3].addr += 4);
	SEEN(r[3].addr += 4096, 0);
	SEEN_BAD(r[3].addr -= 4096);
	SEEN_BAD(r[3].addr = r[2].addr);
	SEEN_BAD(r[2].addr = r[1].addr);
	SEEN_BAD(r[1].addr = r[0].addr);
	SEEN(uint32_t a = r[0].addr; r[0].addr = r[1].addr; r[1].addr = a, 0);
	SEEN(resize(&r[3], 8, 40), 0);
	SEEN_BAD(resize(&r[3], 7, 40));
	SEEN(resize(&r[3], 40, 8), 0);
	SEEN_BAD(resize(&r[3], 40, 7));
	SEEN(resize(&r[3], 200, 40), 0);
	SEEN_BAD(resize(&r[3], 201, 40));
	SEEN(resize(&r[3], 40, 200), 0);
	SEEN_BAD(resize(&r[3], 40, 201));
	SEEN_BAD(r[3].type = l[3].rsc[2] = l[3].rsc[3] = LPD_RSC_FONT1);
	SEEN_BAD(r[2].aux[0] = 9);
	SEEN_BAD(r[2].aux[1]--);
	SEEN_BAD(r[2].aux[2]--);
	SEEN_BAD(r[2].aux[3] = 1);
	SEEN_BAD(l[2].aux[0] = 1);
	SEEN_BAD(l[2].aux[0] = 3);
	SEEN_BAD(l[2].aux[1] = 1);
	SEEN(l[2].aux[2] = 2879, 0);
	SEEN_BAD(l[2].aux[2] = 2880);
	SEEN_BAD(l[2].aux[3] = 1);
	SEEN_BAD(l[2].aux[4] = 1);
	SEEN(l[2].aux[5] = 1, 0);
	SEEN_BAD(l[2].aux[5] = 2);
	SEEN_BAD(l[2].aux[6] = 1);
	SEEN_BAD(l[2].rsc[0] = LPD_RSC_FONT1 + 1);
	SEEN_BAD(l[3].rsc[3] = LPD_RSC_BG);
	SEEN_BAD(memset(l[2].rsc, 0, 4));
	SEEN(l[2].pos[3].x = l[2].pos[3].y = 410, 0);
	SEEN_BAD(l[2].pos[3].x = 411);
	SEEN_BAD(l[2].pos[0].y = 411);
	SEEN_BAD(l[2].pos[0].x = 0xfffffff0);
	SEEN_BAD(l[3].pos[0].x = 1);
	SEEN_BAD(l[3].pos[1].y = 1);
}

static void write_state(const char *name, const char *text)
{
	char path[64];
	int f;

	snprintf(path, sizeof(path), "%s/%s", state_dir, name);
	f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	assert(f >= 0 && write(f, text, strlen(text)) == (ssize_t)strlen(text));
	close(f);
}

static void picture_cycle(void)
{
	int i, sets;

	assert(aod_offload_api() == 2);
	base();
	assert(aod_offload_check(&P) == 0 && !k.mapped && marker() == 0);
	assert(aod_offload_arm_picture(&P) == 0 && marker() == 1);
	assert(k.composer.layout_cnt == 4);
	doze_suspend();
	assert(aod_offload_running());
	sets = k.sets;
	assert(aod_offload_arm_picture(&P) == -EBUSY && k.sets == sets);
	for (i = 0; i < 200; i++) {     /* refreshes, the face changes, some have no picture */
		wake();
		C[0].x[0] = 70 + i % 5;
		assert((i % 7 ? aod_offload_arm_picture(&P) : aod_offload_arm(1)) == 0 && marker() == 1);
		assert(k.composer.layout_cnt == (i % 7 ? 4 : 3));
		assert(!lpd_check(&k.composer, 450, 450, k.mapped));
		if (i % 7) {
			unsigned x = k.composer.layouts[2].pos[0].x - C[0].x[0] + 10;
			unsigned y = k.composer.layouts[2].pos[0].y - 177 + 10;

			assert(x <= 20 && y <= 20);
		}
		doze_suspend();
		assert(aod_offload_running() && k.refs == 1);
	}
	wake();
	/* what is refused leaves nothing armed */
	C[0].x[0] = -1;
	assert(aod_offload_check(&P) == -EINVAL);
	assert(aod_offload_arm_picture(&P) == -EINVAL && !k.composer.enable);
	assert(aod_offload_arm(0) == 0 && k.composer.enable);
	base();
	P.width = 396;
	assert(aod_offload_check(&P) == -ENOTSUP);
	assert(aod_offload_arm_picture(&P) == -ENOTSUP && !k.composer.enable);
	P.width = 450;
	P.height = 449;
	assert(aod_offload_check(&P) == -ENOTSUP);
	aod_offload_disarm();
	assert(marker() == 0);
}

static void other_panel(void)
{
	base();
	k.panel = "396,792\n";
	assert(aod_offload_check(&P) == -ENOTSUP);
	assert(aod_offload_arm(0) == -ENOTSUP && aod_offload_arm_picture(&P) == -ENOTSUP);
	P.width = P.height = 396;
	C[0].x[3] = 300;
	assert(aod_offload_check(&P) == -ENOTSUP && marker() == 0 && !k.composer.enable);
	base();
	k.panel = "450,396\n";
	assert(aod_offload_check(&P) == -ENOTSUP && aod_offload_arm(0) == -ENOTSUP);
	/* not to be read: no picture, and the library's face as ever */
	k.panel = "450,901\n";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = "450,900xyz\n";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = "450,900x";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = "450,900\nx";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = "396,900\n";
	assert(aod_offload_check(&P) == -ENOTSUP && aod_offload_arm(0) == -ENOTSUP);
	k.panel = "450,900";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = "nothing";
	assert(aod_offload_check(&P) == -ENOTSUP);
	k.panel = NULL;
	assert(aod_offload_check(&P) == -ENOTSUP && aod_offload_arm_picture(&P) == -ENOTSUP);
	assert(aod_offload_arm(0) == 0);
	aod_offload_disarm();
}

static int state_is(const char *name, const char *text)
{
	char path[64], is[256];
	ssize_t n;
	int f;

	snprintf(path, sizeof(path), "%s/%s", state_dir, name);
	f = open(path, O_RDONLY);
	if (f < 0)
		return !text;
	n = read(f, is, sizeof(is));
	close(f);
	return text && n == (ssize_t)strlen(text) && !memcmp(is, text, n);
}

/* another picture for every number; the one of base() is 0 */
static struct aod_picture *variant(int i)
{
	base();
	C[0].x[0] += i;
	return &P;
}

static uint64_t hash_of(int i)
{
	struct aod_picture_copy copy;

	assert(!aod_picture_copy(variant(i), &copy));
	return aod_picture_hash(&copy);
}

static void crash_of(int i)
{
	int e = aod_offload_arm_picture(variant(i));

	if (e)
		_exit(100);
	doze_suspend();
	_exit(0);
}

static void good(int i)
{
	assert(aod_offload_arm_picture(variant(i)) == 0);
	doze_suspend();
	assert(aod_offload_running());
	wake();
	aod_offload_disarm();
}

static void picture_crash(void)
{
	crash_of(0);
}

static void face_crash(void)
{
	assert(aod_offload_arm(0) == 0);
	doze_suspend();
	_exit(0);
}

/* one crash may be an empty battery */
static void suspect(void)
{
	char text[32];

	assert(marker() == 1);
	assert(aod_offload_check(variant(0)) == 0 && marker() == 0);
	snprintf(text, sizeof(text), "%016llx 00\n", (unsigned long long)hash_of(0));
	assert(state_is("suspects", text) && state_is("refused", NULL));
	good(0);
	snprintf(text, sizeof(text), "%016llx 01\n", (unsigned long long)hash_of(0));
	assert(state_is("suspects", text));
}

/* after two crashes: that picture is out, others and the library's face are not */
static void picture_out(void)
{
	char text[32];

	assert(aod_offload_arm_picture(variant(0)) == -EPERM && marker() == 0);
	snprintf(text, sizeof(text), "%016llx 00\n", (unsigned long long)hash_of(0));
	assert(state_is("refused", text) && state_is("suspects", NULL));
	assert(aod_offload_check(variant(0)) == -EPERM);
	assert(aod_offload_arm(0) == 0 && marker() == 1);
	aod_offload_disarm();
	assert(aod_offload_check(variant(1)) == 0 && aod_offload_arm_picture(variant(1)) == 0);
	aod_offload_disarm();
	assert(aod_offload_reset() == 0 && state_is("refused", NULL) && aod_offload_check(variant(0)) == 0);
}

static void check_before_arm(void)
{
	assert(aod_offload_check(variant(0)) == -EPERM && aod_offload_check(variant(1)) == 0);
}

static void picture_out_by_face(void)
{
	assert(aod_offload_arm(0) == 0 && marker() == 1);
	aod_offload_disarm();
	assert(aod_offload_arm_picture(variant(0)) == -EPERM);
}

/* the one that was on when it crashed is to blame, not the one before */
static void refreshed_crash(void)
{
	assert(aod_offload_arm_picture(variant(0)) == 0);
	doze_suspend();
	wake();
	crash_of(1);
}

static void other_out(void)
{
	assert(aod_offload_check(variant(1)) == -EPERM && aod_offload_check(variant(0)) == 0);
}

static void face_then_picture_crash(void)
{
	int i;

	assert(aod_offload_arm(0) == 0);
	for (i = 0; i < 3; i++) {
		doze_suspend();
		wake();
		assert((i & 1 ? aod_offload_arm(0) : aod_offload_arm_picture(variant(0))) == 0);
	}
	doze_suspend();
	_exit(0);
}

static void marker_of_second(void)
{
	char text[32];

	snprintf(text, sizeof(text), "1 %016llx 1\n", (unsigned long long)hash_of(0));
	assert(state_is("unclean", text));
}

static int bad_number;

static void bad_picture(void)
{
	crash_of(bad_number);
}

/* whatever is armed in between, and however many faults there are: an end to it */
static void bounded(void)
{
	int i, crashes = 0;

	for (i = 0; i < 60; i++) {
		pid_t pid = fork();
		int s;

		if (!pid) {
			/* any of them may be good now and then */
			if (aod_offload_arm(0) == 0)
				aod_offload_disarm();
			if (i % 3 == 2 && aod_offload_arm_picture(variant(i % 7)) == 0)
				aod_offload_disarm();
			bad_number = i % 7;
			bad_picture();
		}
		assert(waitpid(pid, &s, 0) == pid && WIFEXITED(s));
		assert(WEXITSTATUS(s) == 0 || WEXITSTATUS(s) == 100);
		crashes += !WEXITSTATUS(s);
	}
	assert(crashes >= 2 && crashes <= 8);
	assert(aod_offload_arm(0) == 0);
	aod_offload_disarm();
}

/* good cycles of that very picture make it forgotten, of nothing else */
static void forgiven(void)
{
	char text[64];
	int i;

	snprintf(text, sizeof(text), "%016llx 48\n%016llx 00\n", (unsigned long long)hash_of(0),
		 (unsigned long long)hash_of(1));
	write_state("suspects", text);
	for (i = 0; i < 3; i++) {
		assert(aod_offload_arm(0) == 0);
		aod_offload_disarm();
		good(2);
		/* what was never drawn says nothing, also after one that was */
		assert(aod_offload_arm_picture(variant(0)) == 0);
		aod_offload_disarm();
	}
	assert(aod_offload_arm(0) == 0);
	doze_suspend();
	assert(aod_offload_running());
	wake();
	assert(aod_offload_arm_picture(variant(0)) == 0);
	aod_offload_disarm();
	/* nor one whose arming failed, after one that was drawn */
	assert(aod_offload_arm(0) == 0);
	doze_suspend();
	assert(aod_offload_running());
	wake();
	k.unset = 1;
	assert(aod_offload_arm_picture(variant(0)) == -EPERM);
	k.unset = 0;
	assert(state_is("suspects", text));
	good(0);
	aod_offload_disarm();
	text[18] = '9';
	assert(state_is("suspects", text));
	good(0);
	assert(state_is("suspects", text + 20));
	for (i = 0; i < 50; i++)
		good(1);
	assert(state_is("suspects", NULL));
}

/* a start that failed is no good cycle, and a disarm without an arm is none */
static void no_cycle(void)
{
	char text[64];

	snprintf(text, sizeof(text), "%016llx 07\n", (unsigned long long)hash_of(0));
	write_state("suspects", text);
	write_state("unclean", "1");
	aod_offload_disarm();
	assert(marker() == 1);
	assert(aod_offload_arm_picture(variant(0)) == 0);
	doze_suspend();
	assert(aod_offload_running());
	wake();
	k.broken = 1;
	aod_offload_failed();
	assert(state_is("suspects", text) && marker() == 0);
}

/* reset during a cycle: the next arm writes its marker again */
static void reset_in_cycle(void)
{
	write_state("suspects", "0000000000000001 00\n");
	write_state("refused", "0000000000000002 00\n");
	assert(aod_offload_arm(0) == 0 && marker() == 1);
	assert(aod_offload_reset() == 0 && marker() == 0);
	assert(state_is("suspects", NULL) && state_is("refused", NULL));
	assert(aod_offload_arm(0) == 0 && marker() == 1);
	aod_offload_disarm();
}

/* refreshes within a cycle after an earlier crash are no crashes */
static void second_cycle(void)
{
	int i;

	write_state("unclean", "1");
	base();
	for (i = 0; i < 5; i++) {
		assert(aod_offload_arm_picture(variant(i)) == 0 && marker() == 2);
		doze_suspend();
		wake();
		assert(aod_offload_arm(0) == 0 && marker() == 2);
		doze_suspend();
		wake();
	}
	aod_offload_disarm();
	assert(marker() == 0);
}

/* the face after a picture, and it fails: the picture does not come up */
static void failed_face(void)
{
	int sets;

	assert(aod_offload_arm_picture(variant(0)) == 0 && k.composer.enable);
	setenv("AOD_OFFLOAD_STATE", "/proc/none", 1);
	assert(aod_offload_arm(0) < 0 && !k.composer.enable);
	setenv("AOD_OFFLOAD_STATE", state_dir, 1);
	assert(aod_offload_arm_picture(variant(0)) == 0 && k.composer.enable);
	k.panel = "396,792\n";
	assert(aod_offload_arm(0) == -ENOTSUP && !k.composer.enable);
	k.panel = "450,900\n";
	assert(aod_offload_arm_picture(variant(0)) == 0);
	doze_suspend();
	assert(aod_offload_arm(0) == -EBUSY && k.composer.enable);
	wake();
	assert(aod_offload_arm(0) == 0);
	/* as ever, if it was the library's face */
	sets = k.sets;
	k.panel = "396,792\n";
	assert(aod_offload_arm(0) == -ENOTSUP && k.sets == sets);
	k.panel = "450,900\n";
	doze_suspend();
	assert(aod_offload_arm(0) == -EBUSY && aod_offload_arm_picture(variant(0)) == -EBUSY && k.composer.enable);
	wake();
	assert(aod_offload_arm_picture(variant(-70)) == -EINVAL && !k.composer.enable);
	/* the state cannot be written from the start: nothing is armed */
	aod_offload_disarm();
	setenv("AOD_OFFLOAD_STATE", "/proc/none", 1);
	assert(aod_offload_arm_picture(variant(0)) < 0 && !k.composer.enable);
	setenv("AOD_OFFLOAD_STATE", state_dir, 1);
}

static void ioctl_refused(void)
{
	base();
	k.unset = 1;
	assert(aod_offload_arm_picture(&P) == -EPERM && marker() == 0);
	assert(aod_offload_arm(0) == -EPERM && marker() == 0);
	k.unset = 0;
	assert(aod_offload_arm_picture(&P) == 0 && marker() == 1);
	aod_offload_disarm();
}

/* the second look is asked, at the final place too, and it decides */
static void last_look_at_arm(void)
{
	base();
	assert(aod_offload_arm(0) == 0);
	aod_offload_disarm();
	memset(k.mem, 0xa5, 4096);
	k.check_fails = 2;
	assert(aod_offload_check(&P) == -EDOM);
	k.check_fails = 2;
	assert(aod_offload_arm(0) == -EDOM && !k.composer.enable && marker() == 0);
	k.check_fails = 2;
	assert(aod_offload_arm_picture(&P) == -EDOM);
	k.check_fails = 1;
	assert(aod_offload_arm_picture(&P) == -EDOM && !k.composer.enable && marker() == 0);
	assert(k.check_fails == 3 && k.mem[0] == 0xa5);
}

static void place_at_arm(void)
{
	int i, x0 = 100, x1 = -100, y0 = 100, y1 = -100;

	base();
	P.shift = 3;
	setenv("TZ", "Asia/Kathmandu", 1);      /* UTC+5:45 */
	for (i = 0; i < 400; i++) {
		int x, y;

		assert(aod_offload_arm_picture(&P) == 0);
		x = k.composer.layouts[2].pos[0].x - 77;
		y = k.composer.layouts[2].pos[0].y - 177;
		assert(k.composer.layouts[2].aux[LPD_CLOCK_OFFSET] == 1440 + 345);
		assert(k.composer.layouts[3].aux[LPD_CLOCK_OFFSET] == 1440 + 345);
		x0 = x < x0 ? x : x0;
		x1 = x > x1 ? x : x1;
		y0 = y < y0 ? y : y0;
		y1 = y > y1 ? y : y1;
	}
	assert(x0 == -3 && x1 == 3 && y0 == -3 && y1 == 3);
	aod_offload_disarm();
}

#define L(digit) "000000000000000" digit " 00\n"
static void lists(void)
{
	static const char *const bad[] = { L("1") L("2") L("3") L("4"), L("1") L("2") L("3") L("4") L("5"), "0000",
		"", "000000000000000x 00\n", "0000000000000001 0x\n", "0000000000000001 x0\n", "0000000000000001\n00 ",
		"0000000000000001 00x", "0000000000000001x00\n", "0000000000000001 0/\n", "0000000000000001 0:\n",
		"0000000000000001 :0\n", "0000000000000001 /0\n" };
	char text[64], path[64];
	unsigned i;

	write_state("refused", L("1") L("2") L("3"));
	assert(aod_offload_check(variant(0)) == 0);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		write_state("refused", bad[i]);
		assert(aod_offload_check(variant(0)) == -EPERM);
		assert(aod_offload_arm(0) == 0);
		aod_offload_disarm();
	}
	snprintf(text, sizeof(text), L("1") "%016llx 00\n", (unsigned long long)hash_of(0));
	write_state("refused", text);
	assert(aod_offload_check(variant(0)) == -EPERM && aod_offload_check(variant(1)) == 0);
	/* suspects that cannot be read: the first crash is enough */
	assert(aod_offload_reset() == 0);
	write_state("suspects", "0000");
	snprintf(text, sizeof(text), "1 %016llx 1\n", (unsigned long long)hash_of(0));
	write_state("unclean", text);
	assert(aod_offload_check(variant(0)) == -EPERM && aod_offload_check(variant(1)) == 0);
	/* the fourth is still one */
	assert(aod_offload_reset() == 0);
	write_state("suspects", L("1") L("2") L("3"));
	write_state("unclean", "1 0000000000000004 1\n");
	assert(aod_offload_check(variant(0)) == 0 && state_is("suspects", L("1") L("2") L("3") L("4")));
	/* the right one leaves the suspects, over what an interrupted write left */
	assert(aod_offload_reset() == 0);
	write_state("new", L("7") L("7") L("7") L("7"));
	write_state("suspects", L("1") L("4") L("3"));
	write_state("unclean", "1 0000000000000001 1\n");
	assert(aod_offload_check(variant(0)) == 0 && state_is("suspects", L("3") L("4")) && state_is("refused", L("1")));
	/* interrupted between the lists, and after them */
	write_state("suspects", L("1") L("4"));
	write_state("unclean", "1 0000000000000001 1\n");
	assert(aod_offload_check(variant(0)) == 0 && state_is("suspects", L("4")) && state_is("refused", L("1")));
	write_state("unclean", "1 0000000000000001 1\n");
	assert(aod_offload_check(variant(0)) == 0 && state_is("suspects", L("4")) && state_is("refused", L("1")));
	/* who cannot be put on the one list stays on the other */
	write_state("unclean", "1 0000000000000004 1\n");
	snprintf(path, sizeof(path), "%s/refused", state_dir);
	assert(!unlink(path) && !mkdir(path, 0700));
	write_state("suspects", L("4"));
	assert(aod_offload_check(variant(0)) == -EPERM);
	assert(!rmdir(path));
	/* a full list does not grow */
	assert(aod_offload_reset() == 0);
	write_state("refused", L("1") L("2") L("3") L("4"));
	write_state("unclean", text);
	assert(aod_offload_check(variant(0)) == -EPERM);
	assert(state_is("refused", L("1") L("2") L("3") L("4")));
	/* a directory in its place */
	assert(aod_offload_reset() == 0);
	snprintf(text, sizeof(text), "%s/refused", state_dir);
	assert(!mkdir(text, 0700));
	assert(aod_offload_check(variant(0)) == -EPERM && aod_offload_arm(0) == 0);
	/* who is to blame cannot be written down: nothing goes on */
	aod_offload_disarm();
	write_state("suspects", L("1") L("2") L("3") L("4"));
	assert(!rmdir(text));
	snprintf(text, sizeof(text), "%s/new", state_dir);
	assert(!mkdir(text, 0700));
	write_state("unclean", "1 00000000000000ff 1\n");
	assert(aod_offload_check(variant(1)) < 0 && aod_offload_arm(0) < 0 && !k.composer.enable);
	write_state("suspects", L("1") L("2"));
	assert(aod_offload_check(variant(1)) < 0 && aod_offload_arm(0) < 0 && !k.composer.enable);
	assert(!rmdir(text));
	assert(aod_offload_arm(0) == 0);
	aod_offload_disarm();
}

static void one_marker(const char *text, int face, int picture)
{
	int s;
	pid_t pid;

	clear();
	write_state("unclean", text);
	pid = fork();
	if (!pid) {
		assert(aod_offload_check(variant(0)) == picture);
		assert(aod_offload_arm_picture(variant(0)) == picture);
		assert(aod_offload_arm(0) == face);
		exit(0);
	}
	assert(waitpid(pid, &s, 0) == pid && s == 0);
}

/* what earlier versions wrote, also over a newer one, and what is not whole */
static void markers(void)
{
	char path[64], mine[32];

	one_marker("0", 0, 0);
	one_marker("1", 0, 0);
	one_marker("2", -EPERM, -EPERM);
	one_marker("", -EPERM, -EPERM);
	one_marker("x", -EPERM, -EPERM);
	one_marker("2 00112233", -EPERM, -EPERM);
	one_marker("2 00000000000000ff 1\n", -EPERM, -EPERM);
	one_marker("2 00000000000000ff 2", -EPERM, -EPERM);
	one_marker("2 00000000000000ff 2x", -EPERM, -EPERM);
	one_marker("2 00000000000000ff 2\n0", -EPERM, -EPERM);
	one_marker("0 00000000000000ff 0\n", 0, 0);
	assert(state_is("suspects", NULL));
	one_marker("2 00000000000000ff 2\n", 0, 0);
	clear();
	write_state("unclean", "2 00000000000000ff 2\n");
	assert(aod_offload_check(variant(0)) == 0 && state_is("unclean", "1 0000000000000000 1\n"));
	one_marker("2 00000000000000fg 2\n", -EPERM, -EPERM);
	one_marker("3 00000000000000ff 3\n", -EPERM, -EPERM);
	one_marker("0 00000000000000ff 1\n", 0, 0);
	snprintf(mine, sizeof(mine), "1 %016llx 1\n", (unsigned long long)hash_of(0));
	one_marker(mine, 0, 0);
	/* not to be read */
	clear();
	snprintf(path, sizeof(path), "%s/unclean", state_dir);
	assert(!mkdir(path, 0700));
	assert(aod_offload_arm(0) == -EPERM);
	assert(!rmdir(path));
}

/* what is refused stays so for the life of the process */
static void refused_for_good(void)
{
	write_state("unclean", "2");
	assert(aod_offload_check(variant(0)) == -EPERM);
	clear();
	assert(aod_offload_arm(0) == -EPERM && aod_offload_arm_picture(variant(0)) == -EPERM);
	assert(aod_offload_check(variant(0)) == -EPERM);
}

int main(void)
{
	assert(mkdtemp(state_dir));
	setenv("AOD_OFFLOAD_STATE", state_dir, 1);
	run("arithmetic", arithmetic);
	run("own face", own_face);
	run("picture limits", picture_limits);
	run("picture place", picture_place);
	run("picture pixels", picture_pixels);
	run("picture hash", picture_hash);
	run("last look", last_look);
	run("cycle", cycle);
	run("failure", failure);
	run("missing", missing);
	run("no state", no_state);
	run("time zone", time_zone);
	clear();
	run("restart", restart);
	clear();
	run("crash 1", crash);
	run("crash 2", crash);
	run("refuse", refuse);
	run("reset", reset);
	clear();
	run("picture cycle", picture_cycle);
	run("other panel", other_panel);
	run("crash of a picture", picture_crash);
	run("suspect", suspect);
	run("crash of a picture", picture_crash);
	run("picture out", picture_out);
	clear();
	run("crash of a picture", picture_crash);
	run("crash of a picture", picture_crash);
	run("check before arm", check_before_arm);
	clear();
	run("crash of a picture", picture_crash);
	run("crash of a picture", picture_crash);
	run("picture out by the face", picture_out_by_face);
	clear();
	run("crash of the face", face_crash);
	run("crash of a picture", picture_crash);
	run("crash of the face", face_crash);
	run("refuse", refuse);
	clear();
	run("crash of a picture", picture_crash);
	run("crash of the face", face_crash);
	run("crash of the face", face_crash);
	run("refuse", refuse);
	clear();
	run("crash after a refresh", refreshed_crash);
	run("crash after a refresh", refreshed_crash);
	run("other one out", other_out);
	clear();
	run("crash after the face", face_then_picture_crash);
	run("marker of the second", marker_of_second);
	clear();
	run("bounded", bounded);
	clear();
	run("forgiven", forgiven);
	clear();
	run("no cycle", no_cycle);
	clear();
	run("reset in a cycle", reset_in_cycle);
	clear();
	run("second cycle", second_cycle);
	clear();
	run("failed face", failed_face);
	clear();
	run("ioctl refused", ioctl_refused);
	clear();
	run("last look at arm", last_look_at_arm);
	clear();
	run("place at arm", place_at_arm);
	clear();
	run("lists", lists);
	clear();
	run("markers", markers);
	clear();
	run("refused for good", refused_for_good);
	clear();
	rmdir(state_dir);
	return 0;
}
