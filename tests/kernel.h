// SPDX-License-Identifier: GPL-2.0-only
// A model of the kernel driver (drivers/staging/lpd), and of the panel in sysfs.
#include "../src/face.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static struct {
	struct lpd_composer composer;
	struct lpd_sensor sensor;
	enum { IDLE, STUCK, DRAWING } state;
	int refs, broken, missing, sets, unset, check_fails;
	const char *panel;      /* NULL: there is no such file */
	uint8_t *mem;
	size_t mapped;
} k = { .panel = "450,900\n" };

int __real_open(const char *path, int flags, ...);
void *__real_mmap(void *a, size_t n, int prot, int flags, int fd, off_t off);

int __wrap_open(const char *path, int flags, ...)
{
	va_list ap;
	int mode;

	if (!strcmp(path, "/dev/exynos_lpd")) {
		if (k.missing) {
			errno = ENOENT;
			return -1;
		}
		return __real_open("/dev/zero", O_RDWR);
	}
	if (!strcmp(path, "/sys/class/graphics/fb0/virtual_size")) {
		int p[2];

		if (!k.panel) {
			errno = ENOENT;
			return -1;
		}
		assert(!pipe(p) && write(p[1], k.panel, strlen(k.panel)) == (ssize_t)strlen(k.panel));
		close(p[1]);
		return p[0];
	}
	va_start(ap, flags);
	mode = flags & O_CREAT ? va_arg(ap, int) : 0;
	va_end(ap);
	return __real_open(path, flags, mode);
}

void *__wrap_mmap(void *a, size_t n, int prot, int flags, int fd, off_t off)
{
	if (fd < 0 || !(flags & MAP_SHARED))
		return __real_mmap(a, n, prot, flags, fd, off);
	if (off + n >= LPD_RMEM_SIZE) {         /* lpd_dev_mmap */
		errno = ENXIO;
		return MAP_FAILED;
	}
	k.mapped = n;
	return k.mem = __real_mmap(NULL, n, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

int __wrap_ioctl(int fd, unsigned long cmd, ...)
{
	va_list ap;
	void *p;

	(void)fd;
	va_start(ap, cmd);
	p = va_arg(ap, void *);
	va_end(ap);
	switch (cmd) {
	case LPD_SET_COMPOSER:                  /* at any time */
		if (k.unset)
			break;
		k.sets++;
		memcpy(&k.composer, p, sizeof(k.composer));
		return 0;
	case LPD_SET_SENSOR:
		if (k.state == DRAWING)
			break;
		memcpy(&k.sensor, p, sizeof(k.sensor));
		return 0;
	case LPD_GET_SENSOR:
		if (k.state != DRAWING)
			break;
		memcpy(p, &k.sensor, sizeof(k.sensor));
		return sizeof(k.sensor);
	default:
		abort();
	}
	errno = EPERM;
	return -1;
}

int __real_lpd_check(const struct lpd_composer *meta, uint32_t width, uint32_t height, size_t mapped);

int __wrap_lpd_check(const struct lpd_composer *meta, uint32_t width, uint32_t height, size_t mapped)
{
	if (k.check_fails)
		return k.check_fails++ > 1 ? -EDOM : __real_lpd_check(meta, width, height, mapped);
	return __real_lpd_check(meta, width, height, mapped);
}

/* decon_doze_suspend: START_PRE, START */
static inline void doze_suspend(void)
{
	unsigned i;

	assert(k.state != DRAWING);
	if (!k.composer.enable)
		return;
	k.refs++;
	if (k.broken) {
		k.state = STUCK;
		return;
	}
	assert(k.composer.version == LPD_META_VERSION);
	assert(k.composer.resource_cnt > 0 && k.composer.resource_cnt <= 10);
	assert(k.composer.layout_cnt > 0 && k.composer.layout_cnt <= 13);
	for (i = 0; i < k.composer.resource_cnt; i++)
		assert(k.composer.resources[i].addr % 4096 == 0 &&
		       (size_t)k.composer.resources[i].addr + k.composer.resources[i].size <= k.mapped);
	k.state = DRAWING;
}

/* decon_doze, decon_enable: STOP, STOP_POST */
static inline void wake(void)
{
	if (k.state == DRAWING) {
		k.state = IDLE;
		k.refs--;
	}
}
