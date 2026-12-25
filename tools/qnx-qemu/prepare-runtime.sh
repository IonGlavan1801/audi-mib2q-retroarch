#!/usr/bin/env bash
# Assemble tools/qnx-qemu/runtime on Linux from the QNX SDP in the toolchain
# image, the vendored BSP and, optionally, libc.so.3 from your own unit.
#
#   prepare-runtime.sh [path/to/mifs-stage1/10/default/mifs.mbn]
#
# Nothing here is redistributed: runtime/ is ignored by Git. The resulting
# hashes go to runtime/local.sha256, which verify.sh and run-test.sh then use
# instead of the MU1316 set pinned in runtime.sha256.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
image=${QNX_DOCKER_IMAGE:-qnx65-armv7-toolchain:latest}
mifs=${1:-}
rom="$root/vendor/qemu-upstream/pc-bios/efi-virtio.rom"

[[ -f "$rom" ]] || { echo "run build-qemu.sh first (missing $rom)" >&2; exit 1; }
mount=()
if [[ -n "$mifs" ]]; then
    [[ -f "$mifs" ]] || { echo "missing $mifs" >&2; exit 1; }
    mount=(-v "$(cd "$(dirname "$mifs")" && pwd)/$(basename "$mifs")":/mifs.mbn:ro)
fi

mkdir -p "$root/runtime/pc-bios" "$root/runtime/firmware/proc/boot" "$root/build"
cp "$rom" "$root/runtime/pc-bios/"

docker run --rm --platform=linux/amd64 --cpus "${QNX_DOCKER_CPUS:-2}" \
    -v "$root":/qemu ${mount[@]+"${mount[@]}"} "$image" bash -euc '
export QNX_HOST=/opt/qnx650/host/linux/x86 QNX_TARGET=/opt/qnx650/target/qnx6
export PATH=$QNX_HOST/usr/bin:$PATH MAKEFLAGS=-I$QNX_TARGET/usr/include
hw=/qemu/vendor/startup/bsp-qnx65-qemu-virt-a15/src/hardware
out=/qemu/runtime/firmware/proc/boot
sdp=$QNX_TARGET/armle-v7

# A stale libstartup.a may lack the Cortex-A15 descriptor, so start clean.
find "$hw" -name "*.o" -delete
rm -f "$hw"/startup/lib/arm/a.le.v7/libstartup.a \
      "$hw"/startup/boards/virt/arm/le.v7/startup-virt
# qcc passes these to GCC as bare operands, which must exist.
mkdir -p "$hw"/../../install/usr/lib/xilinx "$hw"/../../install/armle-v7/lib \
         "$hw"/../../install/armle-v7/usr/lib
make -C "$hw/startup/lib/arm/a.le.v7"
make -C "$hw/startup/boards/virt/arm/le.v7"
make -C "$hw/devc/serdebug/arm/le.v7"
test -f "$hw/startup/lib/arm/a.le.v7/libstartup.a"
test -f "$hw/startup/boards/virt/arm/le.v7/startup-virt"

cp "$hw/devc/serdebug/arm/le.v7/devc-serdebug" "$out/"
cp "$sdp/bin/waitfor" "$sdp/lib/libm.so.2" "$out/"
if [ -f /mifs.mbn ]; then
    tmp=$(mktemp -d); cd "$tmp"
    dumpifs -x -b /mifs.mbn >/qemu/build/dumpifs.log 2>&1
    cp libc.so.3 "$out/"
    echo "libc.so.3: from mifs.mbn"
else
    cp "$sdp/lib/libc.so.3" "$out/"
    echo "libc.so.3: generic QNX SDP"
fi
chmod 0755 "$out"/*
' 2>&1 | tee "$root/build/prepare-runtime.log" | tail -n 3

cd "$root"
{
    shasum -a 256 runtime/pc-bios/efi-virtio.rom runtime/firmware/proc/boot/{libc.so.3,libm.so.2,devc-serdebug,waitfor}
    grep ' vendor/' runtime.sha256
} > runtime/local.sha256
./verify.sh
