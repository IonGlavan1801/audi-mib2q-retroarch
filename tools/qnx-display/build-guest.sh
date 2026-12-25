#!/usr/bin/env bash
# Build the display test image from your own unit's extracted ifs_display tree.
#   build-guest.sh <ifs_display/proc/boot> <directory with optional extra libraries>
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
project="$(cd "$here/../.." && pwd)"
display=$(cd "$1" && pwd) extra=$(cd "$2" && pwd)
image=${QNX_DOCKER_IMAGE:-qnx65-armv7-toolchain:latest}
mkdir -p "$here/build"
{
    cat "$here/guest/display.build"
    # Files replaced here, or too large and unused by Screen itself.
    for file in "$display"/*; do
        name=$(basename "$file")
        [[ -f "$file" && ! -L "$file" ]] || continue
        case "$name" in libopenwfd.so|*.fw|*.xml|*.conf|libcapture*|libCamera*|libcamera*|libcsd*|bridgechip_server|screen_power_app|sw-vsync) continue ;; esac
        echo "[data=copy perms=0755] /gpu/$name=/display/$name"
    done
    for file in "$extra"/*.so*; do [[ -f "$file" ]] || continue; echo "[data=copy perms=0755] /gpu/$(basename "$file")=/extra/$(basename "$file")"; done
    for link in libWFD.so:libWFD.so.1 libgmem.so:libgmem.so.1 libm.so:libm.so.2 libcpp.so:libcpp.so.4 libEGL.so:libEGL.so.1 \
        libGLESv2.so:libGLESv2.so.1 libscreen.so:libscreen.so.1 libz.so:libz.so.2 libexpat.so:libexpat.so.2 libham.so:libham.so.2 \
        libpps.so:libpps.so.1 GSLKernel.so:GSLKernel-A320.so; do
        echo "[type=link] /gpu/${link%%:*}=${link##*:}"
    done
    echo "/gpu/libhiddi.so.1=/opt/qnx650/target/qnx6/armle-v7/lib/libhiddi.so.1"
    echo "[type=link] /gpu/libhiddi.so=libhiddi.so.1"
} > "$here/build/display.build"
docker run --rm --platform=linux/amd64 -v "$project":/src -v "$display":/display:ro -v "$extra":/extra:ro \
    -w /src/tools/qnx-display "$image" bash -euc '
inc=engine-src/toolchain/qnx65-abi/include
qcc -Vgcc_ntoarmv7le -std=gnu99 -O2 -Wall -fPIC -shared -Wl,-soname,libopenwfd.so guest/openwfd_virt.c -o build/libopenwfd.so -lc
# Import stub: only names are needed, the real libscreen comes from the unit.
grep -oE "\bscreen_[a-z_]+\(" guest/screen_test.c | sort -u | sed "s/(/(void){}/; s/^/void /" > build/screen_stub.c
qcc -Vgcc_ntoarmv7le -shared -fPIC -Wl,-soname,libscreen.so.1 build/screen_stub.c -o build/libscreen_stub.so -lc
qcc -Vgcc_ntoarmv7le -std=gnu99 -O2 -Wall -I$inc guest/screen_test.c build/libscreen_stub.so -o build/screen_test
qcc -Vgcc_ntoarmv7le -std=gnu99 -O2 -Wall guest/shmphys.c -o build/shmphys
mkifs build/display.build build/display.ifs
'
ls -l "$here/build/display.ifs"
