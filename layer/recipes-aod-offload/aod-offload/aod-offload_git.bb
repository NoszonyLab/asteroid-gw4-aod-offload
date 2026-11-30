SUMMARY = "Hardware always-on display of the Galaxy Watch4"
DESCRIPTION = "Library for the compositor and a tool to test it: the sensor hub's \
Cortex-M55 draws the time (/dev/exynos_lpd) while the rest of the watch sleeps."
HOMEPAGE = "https://github.com/NoszonyLab/asteroid-gw4-aod-offload"
LICENSE = "GPL-2.0-only & OFL-1.1"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6 \
                    file://${COMMON_LICENSE_DIR}/OFL-1.1;md5=fac3a519e5e9eb96316656e0ca4f2b90"
COMPATIBLE_MACHINE = "fresh"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "${AOD_OFFLOAD_SRC_URI}"
SRCREV = "${AUTOREV}"
PV = "1.0+git"

AOD_SRC = "${S}/src/face.c ${S}/src/picture.c ${S}/src/check.c ${S}/src/offload.c"

do_compile() {
    ${CC} ${CFLAGS} -std=gnu11 -Wall -Wextra ${LDFLAGS} -shared -fPIC -Wl,-soname,libaodoffload.so.0 \
        -o libaodoffload.so.0 ${AOD_SRC}
    ${CC} ${CFLAGS} -std=gnu11 -Wall -Wextra ${LDFLAGS} -o aod-offload ${S}/src/main.c ${AOD_SRC}
}

do_install() {
    install -D -m 0755 libaodoffload.so.0 ${D}${libdir}/libaodoffload.so.0
    install -D -m 0755 aod-offload ${D}${bindir}/aod-offload
    install -D -m 0644 ${S}/data/71-aod-offload.rules ${D}${nonarch_base_libdir}/udev/rules.d/71-aod-offload.rules
}

FILES:${PN} += "${nonarch_base_libdir}/udev/rules.d"
