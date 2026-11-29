// SPDX-License-Identifier: GPL-2.0-only
// The device, and the state between the compositor and the kernel.
#include "aod_offload.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAP_SIZE (LPD_RMEM_SIZE - 4096)
#define MAX_UNCLEAN 2

static int fd = -1;
static uint8_t *rmem;
static int refused;     /* errno once the block has failed to start */
static int marked;      /* this cycle is in the crash marker */

// The kernel panics when the firmware of the block reports a fault. A marker of
// the cycles that did not end keeps that from happening over and over.
static int marker_path(char *path, size_t size, int make)
{
	const char *dir = getenv("AOD_OFFLOAD_STATE"), *home = getenv("HOME");
	char base[200];

	if (!dir) {
		if (!home || snprintf(base, sizeof(base), "%s/.aod-offload", home) >= (int)sizeof(base))
			return -ENOENT;
		dir = base;
	}
	if (make && mkdir(dir, 0700) && errno != EEXIST)
		return -errno;
	return snprintf(path, size, "%s/unclean", dir) < (int)size ? 0 : -ENAMETOOLONG;
}

static int marker_read(void)
{
	char path[256], c = 0;
	int f, n = 0;

	if (marker_path(path, sizeof(path), 0))
		return MAX_UNCLEAN;
	f = open(path, O_RDONLY | O_CLOEXEC);
	if (f < 0)
		return errno == ENOENT ? 0 : MAX_UNCLEAN;
	// an empty file is a write the crash cut short
	n = read(f, &c, 1) == 1 && c >= '0' && c <= '9' ? c - '0' : MAX_UNCLEAN;
	close(f);
	return n;
}

static int marker_write(int n)
{
	char path[256], c = '0' + n;
	int f, e = marker_path(path, sizeof(path), 1);

	if (e)
		return e;
	f = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (f < 0)
		return -errno;
	if (write(f, &c, 1) != 1 || fsync(f))
		e = -EIO;
	close(f);
	return e;
}

static int device(void)
{
	const char *path = getenv("AOD_OFFLOAD_DEVICE");
	void *map;

	if (fd >= 0)
		return 0;
	fd = open(path ? path : "/dev/exynos_lpd", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	map = mmap(NULL, MAP_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		int e = -errno;

		close(fd);
		fd = -1;
		return e;
	}
	rmem = map;
	return 0;
}

static int shift(void)
{
	unsigned char b = 0;

	if (syscall(SYS_getrandom, &b, 1, 1 /* GRND_NONBLOCK */) != 1)
		b = (unsigned char)time(NULL);
	return b % (2 * AOD_MAX_SHIFT + 1) - AOD_MAX_SHIFT;
}

int aod_offload_running(void)
{
	struct lpd_sensor s;

	return fd >= 0 && ioctl(fd, LPD_GET_SENSOR, &s) >= 0;
}

int aod_offload_arm(int hour12)
{
	// the kernel hands its own local time to the block: glibc reports no
	// time zone of the kernel any more, the system call does
	struct { int32_t minuteswest, dsttime; } tz = { 0, 0 };
	struct aod_face face = { .width = 450, .height = 450, .hour12 = hour12, .color = 0xb4b4b4 };
	struct lpd_composer meta;
	struct lpd_sensor sensor;
	struct tm tm;
	time_t now = time(NULL);
	int e, n = 0;

	if (refused)
		return -refused;
	if (!marked) {
		n = marker_read();
		if (n >= MAX_UNCLEAN) {
			refused = EPERM;
			return -refused;
		}
	}
	e = device();
	if (e)
		return e;
	// The images must not change under the block
	if (aod_offload_running())
		return -EBUSY;
	tzset();
	if (!localtime_r(&now, &tm) || syscall(SYS_gettimeofday, NULL, &tz))
		return -EINVAL;
	face.offset = aod_offset_minutes(tm.tm_gmtoff, tz.minuteswest);
	face.shift_x = shift();
	face.shift_y = shift();
	e = aod_meta(&face, &meta);
	if (!e)
		e = aod_draw(&face, rmem, MAP_SIZE);
	if (e)
		return e;
	__sync_synchronize();
	aod_sensor(&sensor);
	if (!marked) {
		e = marker_write(n + 1);
		if (e)
			return e;
		marked = 1;
	}
	if (ioctl(fd, LPD_SET_SENSOR, &sensor) < 0 || ioctl(fd, LPD_SET_COMPOSER, &meta) < 0) {
		e = -errno;
		aod_offload_disarm();
		return e;
	}
	return 0;
}

static void disable(void)
{
	struct lpd_composer meta;

	if (fd < 0)
		return;
	memset(&meta, 0, sizeof(meta));
	meta.version = LPD_META_VERSION;
	ioctl(fd, LPD_SET_COMPOSER, &meta);
}

int aod_offload_init(void)
{
	int e = device();

	disable();
	return e;
}

int aod_offload_reset(void)
{
	int e = device();

	disable();
	marker_write(0);
	marked = 0;
	return e;
}

void aod_offload_failed(void)
{
	disable();
	refused = EIO;
	if (marked)
		marker_write(0);
	marked = 0;
}

void aod_offload_disarm(void)
{
	disable();
	if (marked)
		marker_write(0);
	marked = 0;
}
