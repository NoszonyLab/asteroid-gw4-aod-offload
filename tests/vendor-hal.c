// SPDX-License-Identifier: GPL-2.0-only
/*
 * Runs One UI's own display offload HAL on a PC (qemu-arm, bionic) with the face
 * of the library and keeps what it sends to the kernel: see vendor-hal.sh. This is
 * an LD_PRELOAD library for the HAL's executable (the one of R870XXU1IYI1; its
 * functions are called by address). Structures are those of the HIDL interface
 * vendor.google_clockwork.displayoffload@2.0.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

enum {  /* offsets in the executable */
	RESET = 0x5f04, SET_ROOT = 0x6204, BEGIN_CONTROL = 0x6280, BEGIN_RENDERING = 0x69e0,
	END_RENDERING = 0x6a6c, SET_SCREEN = 0x7698, ADD_TRANSLATION = 0x7788, ADD_BITMAP = 0x7a80,
	ADD_SPRITE_STRING = 0x7bf4, ADD_METRIC = 0x7d44, ADD_PRIMITIVE = 0x7dfc, ADD_GLYPHS = 0x82dc,
	SEND_COMMAND = 0x8648,
};
enum { RMEM = 0xc00000, ROOT = 0x10000, GROUP = 0x10200, BG = 0x20000, GLYPHS = 700, HOUR = 0, MINUTE = 1 };

struct vec { const void *p; uint32_t pad, n, own; };            /* hidl_vec, hidl_string */
struct binding { uint32_t id; uint16_t type, pad; };            /* type 1 a primitive, 2 a metric */
struct bitmap {
	uint32_t width, height, row_bytes, format;
	struct { const void *p; uint32_t pad, own, pad2; } handle;
	uint64_t size;
	struct vec name;
};
struct translation { uint32_t id, pad[3]; struct vec contents; struct binding x, y; };
struct sprite_string { uint32_t id, pad[5]; struct vec glyphs; uint32_t resource, pad2; };
struct glyphs { uint32_t id; uint16_t width, height; uint32_t count, pad; struct vec ids; struct bitmap sheet; };
struct drawable { uint32_t id, pad[5]; struct bitmap bitmap; };
struct metric { uint32_t id, pad; struct vec target; };
struct primitive { uint32_t id, pad; uint64_t value[2]; };

static int lpd = -1, count;
static uintptr_t base;
static void *self;

static int make(const char *name, const void *data, size_t size)
{
	char path[256];
	int f;

	snprintf(path, sizeof(path), "%s/%s", getenv("OUT"), name);
	f = syscall(__NR_openat, AT_FDCWD, path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
	if (f < 0 || write(f, data, size) != (ssize_t)size)
		_exit(3);
	return close(f);
}

int __open_2(const char *path, int flags)
{
	return strcmp(path, "/dev/exynos_lpd") ? (int)syscall(__NR_openat, AT_FDCWD, path, flags, 0) : dup(lpd);
}

int ioctl(int fd, int cmd, ...)
{
	char name[32];
	va_list ap;

	va_start(ap, cmd);
	snprintf(name, sizeof(name), "%d-%08x", count++, (unsigned)cmd);
	make(name, va_arg(ap, void *), (unsigned)cmd >> 16 & 0x3fff);
	va_end(ap);
	return 0;
}

int __android_log_print(int priority, const char *tag, const char *format, ...)
{
	va_list ap;

	va_start(ap, format);
	vfprintf(stderr, format, ap);
	va_end(ap);
	return fputc('\n', stderr);
}

void _ZN7android8hardware22configureRpcThreadpoolEjb(unsigned n, int join)
{
}

static void call(uint32_t function, const void *a, uint32_t b)
{
	char result[64] = "";

	((void (*)(void *, void *, const void *, uint32_t))(base + function + 1))(result, self, a, b);
	fprintf(stderr, "  status %d\n", *(int *)(result + 0x18));
}

static struct vec string(const char *s)
{
	return (struct vec){ .p = s, .n = strlen(s) };
}

static struct bitmap bitmap(uint32_t w, uint32_t h, const char *file)
{
	struct { int version, fds, ints, fd; } *handle = calloc(1, sizeof(*handle));
	int f = syscall(__NR_openat, AT_FDCWD, getenv(file), O_RDONLY, 0);
	struct bitmap b = { w, h, w * 4, 1 /* RGBA_8888 */ };
	char *m;

	handle->version = 12;
	handle->fds = 1;
	handle->fd = syscall(__NR_memfd_create, file, 0);
	ftruncate(handle->fd, w * h * 4);
	m = mmap(NULL, w * h * 4, PROT_READ | PROT_WRITE, MAP_SHARED, handle->fd, 0);
	if (read(f, m, w * h * 4) != (ssize_t)(w * h * 4))
		_exit(4);
	b.handle.p = handle;
	b.size = w * h * 4;
	b.name = string("ashmem");
	return b;
}

/* IDisplayOffload::registerAsService(): the HAL is ready */
int _ZN6vendor16google_clockwork14displayoffload4V2_015IDisplayOffload17registerAsServiceERKNSt3__112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEE(void *service, const void *name)
{
	const char *prefix = "_ZN6vendor16google_clockwork14displayoffload4V2_09Primitive18PrimitiveSafeUnion";
	uint32_t w = atoi(getenv("GLYPH_W")), h = atoi(getenv("GLYPH_H")), contents[3] = { BG, 0x10100, 0x10101 }, root = GROUP;
	struct drawable bg = { .id = BG, .bitmap = bitmap(450, 450, "BG_FILE") };
	struct glyphs glyphs = { .id = GLYPHS, .width = w, .height = h, .count = 10,
		.ids = { .p = calloc(10, 16), .n = 10 }, .sheet = bitmap(10 * w, h, "GLYPH_FILE") };
	struct translation group = { .id = GROUP, .contents = { .p = contents, .n = 3 } };
	struct translation top = { .id = ROOT, .contents = { .p = &root, .n = 1 } };
	uint8_t commands[] = { 2 /* LPD_ENABLE */, 4 /* LPD_SET_DATA */ };
	struct vec command = { .p = commands, .n = 2 };
	int hour12 = atoi(getenv("HOUR12")), pos[4], i;
	char symbol[160], result[64];
	void (*construct)(void *), (*set_float)(void *, int);
	Dl_info info;

	self = service;
	dladdr(*(void **)service, &info);
	base = (uintptr_t)info.dli_fbase;
	lpd = syscall(__NR_memfd_create, "lpd", 0);
	ftruncate(lpd, RMEM);
	snprintf(symbol, sizeof(symbol), "%sC1Ev", prefix);
	construct = dlsym(RTLD_DEFAULT, symbol);
	snprintf(symbol, sizeof(symbol), "%s8floatValEf", prefix);
	set_float = dlsym(RTLD_DEFAULT, symbol);
	sscanf(getenv("POSITIONS"), "%d:%d:%d:%d", pos, pos + 1, pos + 2, pos + 3);

	((void (*)(void *, void *, uint32_t, uint32_t))(base + SET_SCREEN + 1))(result, self, 450, 450);
	call(RESET, NULL, 0);
	call(BEGIN_CONTROL, NULL, 0);
	call(BEGIN_RENDERING, NULL, 0);
	call(SET_ROOT, (void *)ROOT, 0);
	for (i = 0; i < 4; i++) {
		struct primitive p = { .id = 500 + i };
		union { float f; int i; } v = { .f = pos[i] };

		construct(p.value);
		set_float(p.value, v.i);        /* softfp */
		call(ADD_PRIMITIVE, &p, 0);
	}
	call(ADD_METRIC, &(struct metric){ .id = 600 + HOUR, .target = string(hour12 ? "time.hour12" : "time.hour24") }, 0);
	call(ADD_METRIC, &(struct metric){ .id = 600 + MINUTE, .target = string("time.min") }, 0);
	call(ADD_METRIC, &(struct metric){ .id = 602, .target = string("custom.format.%d") }, 0);
	call(ADD_BITMAP, &bg, 0);
	call(ADD_GLYPHS, &glyphs, 0);
	for (i = HOUR; i <= MINUTE; i++) {
		struct binding value[2] = { { 600 + i, 2, 0 }, { 602, 2, 0 } };
		uint32_t content = 800 + i;

		call(ADD_SPRITE_STRING, &(struct sprite_string){ .id = 800 + i, .resource = GLYPHS,
			.glyphs = { .p = value, .n = hour12 && i == HOUR ? 2 : 1 } }, 0);
		call(ADD_TRANSLATION, &(struct translation){ .id = 0x10100 + i, .contents = { .p = &content, .n = 1 },
			.x = { 500 + 2 * i, 1, 0 }, .y = { 501 + 2 * i, 1, 0 } }, 0);
	}
	call(ADD_TRANSLATION, &group, 0);
	call(ADD_TRANSLATION, &top, 0);
	call(END_RENDERING, NULL, 0);
	call(SEND_COMMAND, &command, 0);
	make("rmem", mmap(NULL, RMEM, PROT_READ, MAP_SHARED, lpd, 0), RMEM);
	fflush(NULL);
	_exit(0);
}
