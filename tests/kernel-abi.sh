#!/bin/sh
# The layout of lpd.h against the kernel's own header:
# KERNEL=tree/of/the/4.19/kernel tests/kernel-abi.sh
[ -n "$KERNEL" ] || { echo "kernel ABI: skipped, no KERNEL"; exit 0; }
d=$(cd "$(dirname "$0")" && pwd)
{
    cat <<'C'
#include <stddef.h>
#include <linux/types.h>
#include "drivers/staging/lpd/lpd_fw_meta_1.1.2.h"
#define K_SET_COMPOSER _IOW('l', 202, struct lpd_composer_meta)
#define K_SET_SENSOR _IOW('l', 203, struct lpd_sensor_meta)
#define K_GET_SENSOR _IOW('l', 205, struct lpd_sensor_meta)
#include "src/lpd.h"
#define S(a, b) _Static_assert(sizeof(a) == sizeof(b), #a)
#define O(a, f, b, g) _Static_assert(offsetof(a, f) == offsetof(b, g), #a "." #f)
S(struct lpd_resource_info, struct lpd_resource); S(struct lpd_layout_info, struct lpd_layout);
S(struct lpd_composer_meta, struct lpd_composer); S(struct lpd_sensor_meta, struct lpd_sensor);
O(struct lpd_resource_info, width, struct lpd_resource, width);
O(struct lpd_resource_info, pixel_format, struct lpd_resource, format);
O(struct lpd_resource_info, aux_info, struct lpd_resource, aux);
O(struct lpd_resource_info, buf_type, struct lpd_resource, buf_type);
O(struct lpd_resource_info, buf_size, struct lpd_resource, size);
O(struct lpd_resource_info, addr, struct lpd_resource, addr);
O(struct lpd_layout_info, z_order, struct lpd_layout, z);
O(struct lpd_layout_info, rotation, struct lpd_layout, rotation);
O(struct lpd_layout_info, aux_info, struct lpd_layout, aux);
O(struct lpd_layout_info, pos_info, struct lpd_layout, pos);
O(struct lpd_layout_info, pos_rsc, struct lpd_layout, rsc);
O(struct lpd_composer_meta, enable, struct lpd_composer, enable);
O(struct lpd_composer_meta, resource_cnt, struct lpd_composer, resource_cnt);
O(struct lpd_composer_meta, layout_cnt, struct lpd_composer, layout_cnt);
O(struct lpd_composer_meta, resources, struct lpd_composer, resources);
O(struct lpd_composer_meta, layouts, struct lpd_composer, layouts);
O(struct lpd_sensor_meta, br_mode, struct lpd_sensor, br_mode);
O(struct lpd_sensor_meta, lux_info, struct lpd_sensor, lux);
O(struct lpd_sensor_meta, id_list, struct lpd_sensor, id);
O(struct lpd_sensor_meta, data, struct lpd_sensor, data);
_Static_assert(LPD_RSC_TYPE_BG == LPD_RSC_BG && LPD_RSC_TYPE_CANVAS == LPD_RSC_CANVAS &&
    LPD_RSC_TYPE_NUM_FONT1 == LPD_RSC_FONT1, "resource types");
_Static_assert(LPD_LAYOUT_TYPE_BG == LPD_LAYOUT_BG && LPD_LAYOUT_TYPE_CANVAS == LPD_LAYOUT_CANVAS &&
    LPD_LAYOUT_TYPE_DIGITALCLOCK == LPD_LAYOUT_DIGITAL, "layout types");
_Static_assert(ARGB8888 == LPD_ARGB8888 && LPD_RSC_BUF_TYPE_DRAM == LPD_BUF_DRAM &&
    MANUAL_BR_MODE == LPD_BR_MANUAL && LPD_METADATA_API_VERSION == LPD_META_VERSION, "values");
_Static_assert(K_SET_COMPOSER == LPD_SET_COMPOSER && K_SET_SENSOR == LPD_SET_SENSOR &&
    K_GET_SENSOR == LPD_GET_SENSOR, "ioctls");
C
} | ${CC:-cc} -std=gnu11 -Wno-attributes -w -iquote "$KERNEL" -iquote "$d/.." -x c -fsyntax-only - &&
    echo "kernel ABI: ok"
