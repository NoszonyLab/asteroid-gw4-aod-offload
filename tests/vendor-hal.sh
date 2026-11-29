#!/bin/bash
# The vendor's HAL and the library have to tell the kernel the same, byte by byte.
#
#   tests/vendor-hal.sh HAL SYSROOT NDK_CLANG
#
# HAL: vendor.google_clockwork.displayoffload@2.0-service of the vendor partition.
# SYSROOT: system/bin/linker and system/lib with bionic and the libraries the HAL
# needs, from the system and vendor partitions. NDK_CLANG: armv7a-linux-androideabi33-clang.
set -e
hal=$(realpath "$1") sysroot=$(realpath "$2") clang=$3
d=$(cd "$(dirname "$0")" && pwd)
w=$(mktemp -d "$d/hal-XXXXXX")
trap 'rm -rf "$w"' EXIT
"$clang" -shared -fPIC -O1 -w -o "$w/preload.so" "$d/vendor-hal.c"
install -m 755 "$hal" "$w/hal"
for options in "" "12h" "shift=10,-10" "12h shift=-7,3"; do
    "$d/../aod-offload" dump "$w/dump" $options
    vars=$(python3 -I "$d/vendor-hal.py" prepare "$w" "$w/dump")
    # bionic wants a small pid
    (
        unset QEMU_LD_PREFIX
        eval "export $vars"
        OUT=$w HOUR12=$([[ $options = *12h* ]] && echo 1 || echo 0) unshare -Urpf --mount-proc \
            qemu-arm -L "$sysroot" -E LD_LIBRARY_PATH="$sysroot/system/lib" -E LD_PRELOAD="$w/preload.so" "$w/hal"
    ) > "$w/log" 2>&1 || { cat "$w/log"; exit 1; }
    python3 -I "$d/vendor-hal.py" compare "$w" "$w/dump" || { cat "$w/log"; exit 1; }
    echo "vendor HAL, ${options:-24h}: same metadata, same memory"
done
