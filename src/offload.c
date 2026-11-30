// SPDX-License-Identifier: GPL-2.0-only
// The device, and the state between the compositor and the kernel.
#include "face.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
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
#define MAX_LIST 4
#define FORGIVEN 50     /* good cycles after which a crash of a picture is forgotten */
#define PANEL 450

static int fd = -1;
static uint8_t *rmem;
static int refused;     /* errno once the block has failed to start */
static int marked;      /* this cycle is in the crash marker */
static int picture_armed;
static int drew;         /* since the last arm */
static struct marker {
	int n;          /* cycles in a row that did not end */
	uint64_t hash;  /* of the picture of the last of them, 0 for the library's face */
} marker;

// The kernel panics when the firmware of the block reports a fault. A marker of
// the cycles that did not end keeps that from happening over and over. Those of a
// picture are the picture's alone: its first one puts it on the list of suspects, for
// a number of good cycles, the next one on the list of the refused.
static int state_path(const char *name, char *path, size_t size, int make)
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
	return snprintf(path, size, "%s/%s", dir, name) < (int)size ? 0 : -ENAMETOOLONG;
}

// -1 if there is no such file, -2 if it cannot be read
static int state_read(const char *name, char *text, size_t size)
{
	char path[256];
	ssize_t n;
	int f;

	if (state_path(name, path, sizeof(path), 0))
		return -2;
	f = open(path, O_RDONLY | O_CLOEXEC);
	if (f < 0)
		return errno == ENOENT ? -1 : -2;
	n = read(f, text, size - 1);
	close(f);
	if (n < 0)
		return -2;
	text[n] = 0;
	return n;
}

static int state_write(const char *name, const char *text, size_t size, int flags)
{
	char path[256];
	int f, e = state_path(name, path, sizeof(path), 1);

	if (e)
		return e;
	f = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0600);
	if (f < 0)
		return -errno;
	if (write(f, text, size) != (ssize_t)size || fsync(f))
		e = -EIO;
	close(f);
	return e;
}

#define MARKER_SIZE 21  /* number, hash, number again */
#define ENTRY_SIZE 20   /* hash, good cycles */

static int parse_hash(const char *text, char end, uint64_t *hash)
{
	if (strspn(text, "0123456789abcdef") != 16 || text[16] != end)
		return -1;
	*hash = strtoull(text, NULL, 16);
	return 0;
}

static struct marker marker_read(void)
{
	struct marker m = { MAX_UNCLEAN, 0 };
	char text[32];
	int n = state_read("unclean", text, sizeof(text));

	if (n == -1)
		m.n = 0;
	// an empty file is a write the crash cut short
	if (n < 1 || text[0] < '0' || text[0] > '9')
		return m;
	m.n = text[0] - '0';
	// An earlier version writes only the number, over what is there: then it is not
	// the one behind the hash any more, and the hash is of another cycle
	if (n == MARKER_SIZE && text[1] == ' ' && !parse_hash(text + 2, ' ', &m.hash) &&
	    (text[19] != text[0] || text[20] != '\n'))
		m.hash = 0;
	return m;
}

static int marker_write(int n, uint64_t hash)
{
	char text[MARKER_SIZE + 1];
	unsigned digit = n % 10u;

	snprintf(text, sizeof(text), "%u %016" PRIx64 " %u\n", digit, hash, digit);
	return state_write("unclean", text, MARKER_SIZE, 0);
}

struct list {
	int n;
	struct { uint64_t hash; unsigned good; } of[MAX_LIST];
};

// A list that cannot be read is full, of nothing known
static void list_read(const char *name, struct list *l)
{
	char text[MAX_LIST * ENTRY_SIZE + 2];   /* one more than fits shows */
	int i, n = state_read(name, text, sizeof(text));

	memset(l, 0, sizeof(*l));
	if (n == -1)
		return;
	l->n = MAX_LIST;
	if (n <= 0 || n % ENTRY_SIZE)
		return;
	for (i = 0; i < n / ENTRY_SIZE; i++) {
		const char *t = text + i * ENTRY_SIZE;

		if (parse_hash(t, ' ', &l->of[i].hash) || t[17] < '0' || t[17] > '9' || t[18] < '0' || t[18] > '9' || t[19] != '\n')
			return;
		l->of[i].good = (t[17] - '0') * 10 + t[18] - '0';
	}
	l->n = i;
}

static int list_write(const char *name, const struct list *l)
{
	char text[MAX_LIST * ENTRY_SIZE + 1], from[256], to[256];
	int i, size = 0, e = state_path("new", from, sizeof(from), 1);

	if (!e)
		e = state_path(name, to, sizeof(to), 1);
	if (e)
		return e;
	if (!l->n)
		return unlink(to) && errno != ENOENT ? -errno : 0;
	for (i = 0; i < l->n; i++)
		size += snprintf(text + size, sizeof(text) - size, "%016" PRIx64 " %02u\n", l->of[i].hash, l->of[i].good);
	e = state_write("new", text, size, O_TRUNC);
	// whole or not at all
	return e ? e : rename(from, to) ? -errno : 0;
}

static int list_find(const struct list *l, uint64_t hash)
{
	int i;

	for (i = 0; i < l->n; i++)
		if (l->of[i].hash == hash)
			return i;
	return -1;
}

static int picture_refused(uint64_t hash)
{
	struct list l;

	list_read("refused", &l);
	// so many pictures are not at fault
	return l.n >= MAX_LIST || list_find(&l, hash) >= 0;
}

// The last cycle was of this picture and did not end
static int blame(uint64_t hash)
{
	struct list suspects, out;
	int i, known, e = 0;

	list_read("suspects", &suspects);
	i = list_find(&suspects, hash);
	list_read("refused", &out);
	known = list_find(&out, hash) >= 0;
	if (i < 0 && known)
		return 0;
	if (i < 0 && suspects.n < MAX_LIST) {
		suspects.of[suspects.n].hash = hash;
		suspects.of[suspects.n++].good = 0;
		return list_write("suspects", &suspects);
	}
	if (!known && out.n < MAX_LIST) {
		out.of[out.n++].hash = hash;
		e = list_write("refused", &out);
	}
	if (!e && i >= 0) {
		suspects.of[i] = suspects.of[--suspects.n];
		e = list_write("suspects", &suspects);
	}
	return e;
}

static void good_cycle(uint64_t hash)
{
	struct list l;
	int i;

	list_read("suspects", &l);
	i = list_find(&l, hash);
	if (i < 0)
		return;
	if (++l.of[i].good >= FORGIVEN)
		l.of[i] = l.of[--l.n];
	list_write("suspects", &l);
}

// What the cycles before this process leave
static int marker_load(void)
{
	if (refused)
		return -refused;
	if (marked)
		return 0;
	marker = marker_read();
	if (marker.n && marker.hash) {
		int e = blame(marker.hash);

		if (!e)
			e = marker_write(marker.n - 1, 0);
		if (e)
			return e;
		marker.n--;
		marker.hash = 0;
	}
	if (marker.n >= MAX_UNCLEAN) {
		refused = EPERM;
		return -refused;
	}
	return 0;
}

static int marker_set(uint64_t hash)
{
	int e;

	if (marked && marker.hash == hash)
		return 0;
	e = marker_write(marker.n + !marked, hash);
	if (e)
		return e;
	marker.n += !marked;
	marker.hash = hash;
	marked = 1;
	return 0;
}

static void marker_clear(void)
{
	if (marked)
		marker_write(0, 0);
	marked = 0;
}

// The size of the panel, as the display driver has it: the memory of its frame buffer is
// two screens high. The frame buffer itself must not be opened, closing it turns the panel off.
static int panel(int *width, int *height)
{
	char text[32], end, more;
	int f = open("/sys/class/graphics/fb0/virtual_size", O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (f < 0)
		return -errno;
	n = read(f, text, sizeof(text) - 1);
	close(f);
	if (n <= 0)
		return -EIO;
	text[n] = 0;
	if (sscanf(text, "%5d,%5d%c%c", width, height, &end, &more) != 3 || end != '\n' || (*height & 1))
		return -EIO;
	*height /= 2;
	return 0;
}

// Only the Galaxy Watch4 with 450x450 is known to work
static int panel_unknown(void)
{
	int w, h, e = panel(&w, &h);

	return e ? e : w == PANEL && h == PANEL ? 0 : -ENOTSUP;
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

static void disable(void)
{
	struct lpd_composer meta;

	picture_armed = 0;
	if (fd < 0)
		return;
	memset(&meta, 0, sizeof(meta));
	meta.version = LPD_META_VERSION;
	ioctl(fd, LPD_SET_COMPOSER, &meta);
}

static int shift(int most)
{
	unsigned char b = 0;

	if (syscall(SYS_getrandom, &b, 1, 1 /* GRND_NONBLOCK */) != 1)
		b = (unsigned char)time(NULL);
	return b % (2 * most + 1) - most;
}

int aod_offload_running(void)
{
	struct lpd_sensor s;

	if (fd < 0 || ioctl(fd, LPD_GET_SENSOR, &s) < 0)
		return 0;
	drew = 1;
	return 1;
}

// Minutes to add to the time the block gets. The kernel hands its own local time to it:
// glibc reports no time zone of the kernel any more, the system call does.
static int offset(int *minutes)
{
	struct { int32_t minuteswest, dsttime; } tz = { 0, 0 };
	struct tm tm;
	time_t now = time(NULL);

	tzset();
	if (!localtime_r(&now, &tm) || syscall(SYS_gettimeofday, NULL, &tz))
		return -EINVAL;
	*minutes = aod_offset_minutes(tm.tm_gmtoff, tz.minuteswest);
	return 0;
}

// Everything that may still be refused, but for what depends on the face
static int ready(void)
{
	int e;

	e = marker_load();
	if (!e)
		e = device();
	if (e)
		return e;
	// The images must not change under the block
	return aod_offload_running() ? -EBUSY : 0;
}

static int commit(const struct lpd_composer *meta, uint64_t hash)
{
	struct lpd_sensor sensor;
	int e;

	__sync_synchronize();
	aod_sensor(&sensor);
	e = marker_set(hash);
	if (e)
		return e;
	drew = 0;
	if (ioctl(fd, LPD_SET_SENSOR, &sensor) < 0 || ioctl(fd, LPD_SET_COMPOSER, meta) < 0) {
		e = -errno;
		aod_offload_disarm();
		return e;
	}
	picture_armed = hash != 0;
	return 0;
}

// The picture before would come up instead, over memory that may be another's by now
static int refuse(int e)
{
	if (e && e != -EBUSY && picture_armed)
		disable();
	return e;
}

static int arm_face(int hour12)
{
	struct aod_face face = { .width = PANEL, .height = PANEL, .hour12 = hour12, .color = 0xb4b4b4 };
	struct lpd_composer meta;
	int e = ready();

	if (e)
		return e;
	// A panel whose size cannot be read is taken for the known one, as ever
	if (panel_unknown() == -ENOTSUP)
		return -ENOTSUP;
	e = offset(&face.offset);
	if (e)
		return e;
	face.shift_x = shift(AOD_MAX_SHIFT);
	face.shift_y = shift(AOD_MAX_SHIFT);
	e = aod_meta(&face, &meta);
	if (!e)
		e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);
	if (!e)
		e = aod_draw(&face, rmem, MAP_SIZE);
	return e ? e : commit(&meta, 0);
}

int aod_offload_arm(int hour12)
{
	return refuse(arm_face(hour12));
}

unsigned aod_offload_api(void)
{
	return AOD_OFFLOAD_API;
}

static int picture(const struct aod_picture *from, struct aod_picture_copy *p, uint64_t *hash)
{
	struct lpd_composer meta;
	struct aod_place place = { 0, 0, 0 };
	int e = aod_picture_copy(from, p);

	if (e)
		return e;
	if (panel_unknown() || p->picture.width != PANEL || p->picture.height != PANEL)
		return -ENOTSUP;
	e = aod_picture_meta(p, &place, &meta);
	if (!e)
		e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);
	if (e)
		return e;
	*hash = aod_picture_hash(p);
	return picture_refused(*hash) ? -EPERM : 0;
}

int aod_offload_check(const struct aod_picture *from)
{
	struct aod_picture_copy p;
	uint64_t hash;
	int e = marker_load();

	return e ? e : picture(from, &p, &hash);
}

static int arm_picture(const struct aod_picture *from)
{
	struct aod_picture_copy p;
	struct lpd_composer meta;
	struct aod_place place;
	uint64_t hash;
	int e = ready();

	if (!e)
		e = picture(from, &p, &hash);
	if (!e)
		e = offset(&place.offset);
	if (e)
		return e;
	place.shift_x = shift(p.picture.shift);
	place.shift_y = shift(p.picture.shift);
	e = aod_picture_meta(&p, &place, &meta);
	if (!e)
		e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);
	if (!e)
		e = aod_picture_draw(&p, &place, rmem, MAP_SIZE);
	return e ? e : commit(&meta, hash);
}

int aod_offload_arm_picture(const struct aod_picture *from)
{
	int e = arm_picture(from);

	// after the library's face, too
	if (e && e != -EBUSY)
		disable();
	return e;
}

int aod_offload_init(void)
{
	int e = device();

	disable();
	return e;
}

int aod_offload_reset(void)
{
	char path[256];
	int e = device();

	disable();
	marker_write(0, 0);
	if (!state_path("suspects", path, sizeof(path), 0))
		unlink(path);
	if (!state_path("refused", path, sizeof(path), 0))
		unlink(path);
	marked = 0;
	return e;
}

void aod_offload_failed(void)
{
	disable();
	refused = EIO;
	marker_clear();
}

void aod_offload_disarm(void)
{
	disable();
	if (marked && marker.hash && drew)
		good_cycle(marker.hash);
	marker_clear();
}
