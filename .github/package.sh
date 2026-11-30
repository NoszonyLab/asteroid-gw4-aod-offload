#!/bin/bash
# package.sh <output directory>: the packages, built with the SDK
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck source=/dev/null
. "$ASTEROID_SDK_ENV"

# From the environment above.
: "${sdk_work:?}"
out=$1
version=$(sdk_version layer/recipes-aod-offload/aod-offload/aod-offload_git.bb)
root=$sdk_work/root
src=(src/face.c src/picture.c src/check.c src/offload.c)
install -d "$root/usr/lib" "$root/usr/bin"
# shellcheck disable=SC2086
$CC $CFLAGS -fPIC $LDFLAGS -std=gnu11 -Wall -Wextra -shared -Wl,-soname,libaodoffload.so.0 \
    -o "$root/usr/lib/libaodoffload.so.0" "${src[@]}"
sdk_cc -std=gnu11 -Wall -Wextra -o "$root/usr/bin/aod-offload" src/main.c "${src[@]}"
install -Dm 644 -t "$root/usr/lib/udev/rules.d" data/71-aod-offload.rules
sdk_text "$root" aod-offload COPYING third_party/outfit/OFL.txt
sdk_ipk .github/packages/aod-offload "$root" "$version" "$out"
