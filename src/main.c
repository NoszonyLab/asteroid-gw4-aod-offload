// SPDX-License-Identifier: GPL-2.0-only
// The first manual test, and previews on any machine.
#include "aod_offload.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FIRMWARE_NAME "lpd.core.bin"

static int check_firmware(void)
{
	char dir[128] = "", path[192];
	unsigned char head[0x220];
	uint32_t meta;
	int f = open("/sys/module/firmware_class/parameters/path", O_RDONLY);
	ssize_t n = f < 0 ? -1 : read(f, dir, sizeof(dir) - 1);

	if (f >= 0)
		close(f);
	dir[n > 0 ? strcspn(dir, "\n") : 0] = 0;
	snprintf(path, sizeof(path), "%s/" FIRMWARE_NAME, *dir ? dir : "/lib/firmware");
	f = open(path, O_RDONLY);
	if (f < 0) {
		printf("firmware: %s: %s\n", path, strerror(errno));
		return 1;
	}
	n = read(f, head, sizeof(head));
	close(f);
	if (n != sizeof(head) || memcmp(head + 0x200, "LPD Firmware", 12)) {
		printf("firmware: %s is not the firmware of the block\n", path);
		return 1;
	}
	memcpy(&meta, head + 0x21c, 4);
	printf("firmware: %s, metadata version %u.%u.%u\n", path, meta >> 16, meta >> 8 & 255, meta & 255);
	if (meta != LPD_META_VERSION) {
		printf("firmware: wants another metadata version\n");
		return 1;
	}
	return 0;
}

static int status(void)
{
	struct lpd_sensor s;
	int bad = check_firmware();
	int fd = open("/dev/exynos_lpd", O_RDWR);

	if (fd < 0) {
		printf("device: %s\n", strerror(errno));
		return 1;
	}
	if (ioctl(fd, LPD_GET_SENSOR, &s) >= 0)
		printf("block: drawing every %u s\n", s.tick);
	else
		printf("block: not drawing\n");
	close(fd);
	return bad;
}

static int options(struct aod_face *f, int argc, char **argv)
{
	int i;

	*f = (struct aod_face){ .width = 450, .height = 450, .color = 0xb4b4b4 };
	for (i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "12h"))
			f->hour12 = 1;
		else if (sscanf(argv[i], "shift=%d,%d", &f->shift_x, &f->shift_y) != 2 &&
			 sscanf(argv[i], "offset=%d", &f->offset) != 1)
			return -1;
	}
	return 0;
}

static int render(int argc, char **argv)
{
	struct aod_face f;
	uint8_t *mem, *out;
	int h = 0, m = 0, i, e;
	FILE *o;

	if (argc < 2 || sscanf(argv[0], "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59 ||
	    options(&f, argc - 2, argv + 2))
		return 2;
	mem = malloc(LPD_RMEM_SIZE);
	out = calloc(450 * 450, 4);
	if (!mem || !out)
		return 1;
	e = aod_draw(&f, mem, LPD_RMEM_SIZE);
	if (e) {
		printf("%s\n", strerror(-e));
		return 1;
	}
	aod_preview(&f, mem, h, m, out);
	o = fopen(argv[1], "wb");
	if (!o)
		return 1;
	fprintf(o, "P6 450 450 255\n");
	for (i = 0; i < 450 * 450; i++) {
		uint8_t rgb[3] = { out[i * 4 + 2], out[i * 4 + 1], out[i * 4] };

		fwrite(rgb, 3, 1, o);
	}
	return fclose(o) ? 1 : 0;
}

// The metadata and the reserved memory as the block would get them
static int dump(int argc, char **argv)
{
	struct aod_face f;
	struct lpd_composer m;
	uint8_t *mem;
	FILE *o;

	if (argc < 1 || options(&f, argc - 1, argv + 1))
		return 2;
	mem = calloc(1, LPD_RMEM_SIZE);
	if (!mem || aod_meta(&f, &m) || aod_draw(&f, mem, LPD_RMEM_SIZE) || !(o = fopen(argv[0], "wb")))
		return 1;
	fwrite(&m, sizeof(m), 1, o);
	fwrite(mem, LPD_RMEM_SIZE, 1, o);
	return fclose(o) ? 1 : 0;
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	int e = 2;

	if (!strcmp(cmd, "status"))
		return status();
	if (!strcmp(cmd, "start")) {
		if (check_firmware())
			return 1;
		e = aod_offload_arm(argc > 2 && !strcmp(argv[2], "12h"));
		printf("%s\n", e ? strerror(-e) : "armed: starts when the display goes to DOZE_SUSPEND");
		return e ? 1 : 0;
	}
	if (!strcmp(cmd, "stop")) {
		e = aod_offload_reset();
		printf("%s\n", e ? strerror(-e) : "disarmed: a running block stops when the display wakes up");
		return e ? 1 : 0;
	}
	if (!strcmp(cmd, "render"))
		e = render(argc - 2, argv + 2);
	if (!strcmp(cmd, "dump"))
		e = dump(argc - 2, argv + 2);
	if (e == 2)
		fprintf(stderr, "usage: aod-offload status | start [12h] | stop |\n"
			"       render HH:MM FILE.ppm [OPTIONS] | dump FILE [OPTIONS]\n"
			"options: 12h shift=X,Y offset=MINUTES\n");
	return e;
}
