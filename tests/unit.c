// SPDX-License-Identifier: GPL-2.0-only
// The hand-over against a model of the kernel driver (drivers/staging/lpd).
#include "../src/aod_offload.h"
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
	int refs, broken, missing;
	uint8_t *mem;
	size_t mapped;
} k;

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

/* decon_doze_suspend: START_PRE, START */
static void doze_suspend(void)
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
static void wake(void)
{
	if (k.state == DRAWING) {
		k.state = IDLE;
		k.refs--;
	}
}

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

int main(void)
{
	assert(mkdtemp(state_dir));
	setenv("AOD_OFFLOAD_STATE", state_dir, 1);
	run("arithmetic", arithmetic);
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
	rmdir(state_dir);
	return 0;
}
