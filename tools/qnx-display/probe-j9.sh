#!/usr/bin/env bash
# Start the unit's J9 virtual machine and print its version.
#   probe-j9.sh <ifs_hmi/ifs>      (run build-guest.sh first)
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
project="$(cd "$here/../.." && pwd)"
hmi=$(cd "$1" && pwd)
image=${QNX_DOCKER_IMAGE:-qnx65-armv7-toolchain:latest}
mkdir -p "$here/build/j9"
python3 - "$hmi" "$here/guest/display.build" > "$here/build/j9/j9.build" <<'P'
import os, sys
hmi, base = sys.argv[1:]
text = open(base).read()
start, end = text.index("    GRAPHICS_ROOT="), text.index('    display_msg "=== end of script')
size = os.path.getsize(hmi + "/lsd.jxe")
text = text[:start] + f"""    /proc/boot/shmphys 0x80000000 {size} /lsd.jxe &
    waitfor /dev/shmem/lsd.jxe 3
    LD_LIBRARY_PATH=/ifs/jre/bin:/proc/boot
    /proc/boot/sh /lab/j9.sh
""" + text[end:text.index("/proc/boot/screen_test=")]
sdk = "/opt/qnx650/target/qnx6/armle-v7"
text += f"""/proc/boot/sh={sdk}/bin/ksh
/proc/boot/libsocket.so.3={sdk}/lib/libsocket.so.3
/proc/boot/libm.so.2=/src/tools/qnx-qemu/runtime/firmware/proc/boot/libm.so.2
/proc/boot/shmphys=/src/tools/qnx-display/build/shmphys
/lab/j9.sh=/src/tools/qnx-display/guest/j9.sh
"""
for folder, _, files in os.walk(hmi + "/jre"):
    for name in files:
        rel = os.path.relpath(os.path.join(folder, name), hmi)
        text += f"[data=copy perms=0755] /ifs/{rel}=/hmi/{rel}\n"
print(text, end="")
P
docker run --rm --platform=linux/amd64 -v "$project":/src -v "$hmi":/hmi:ro -w /src/tools/qnx-display "$image" \
    mkifs build/j9/j9.build build/j9/j9.ifs
# Stop at the last banner line: J9 prints its version but does not exit here yet.
# lsd.jxe is too large for the boot image, so QEMU places it above the 1 GiB QNX manages.
DISPLAY_RAM=2048 DISPLAY_IFS="$here/build/j9/j9.ifs" "$here/run-display.sh" 40 'trademarks of Sun' \
    -device "loader,file=$hmi/lsd.jxe,addr=0x80000000,force-raw=on"
