#!/usr/bin/env bash
# Boot build/display.ifs in the MU1316 engine and save a screenshot.
#   run-display.sh [seconds] [serial marker to wait for] [extra QEMU arguments]
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ifs=${DISPLAY_IFS:-$here/build/display.ifs}
engine=${MHI2Q_ENGINE:-$here/engine-src/build/mhi2q-lab/engine/qemu-9.1.0/build/qemu-system-arm}
seconds=${1:-20} marker=${2:-SCREEN posted}
out="$here/build/run"; mkdir -p "$out"; cd "$out"
rm -f serial.log host.log frame.ppm
"$engine" -L "$(dirname "$engine")/../pc-bios" -M virt -m "${DISPLAY_RAM:-1024}" -smp 1 -cpu cortex-a15,cntfrq=12500000 \
    -icount shift=auto,sleep=off -display none -nic none -chardev null,id=keypad \
    -serial file:serial.log -monitor unix:monitor.sock,server=on,wait=off \
    -device "loader,file=$ifs,addr=0x40200000,force-raw=on,cpu-num=0" "${@:3}" >host.log 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true; rm -f monitor.sock' EXIT
for ((i = 0; i < seconds * 5; i++)); do
    grep -q "$marker" serial.log 2>/dev/null && break
    kill -0 $pid 2>/dev/null || break
    sleep 0.2
done
sleep 1
python3 - <<'P'
import socket, time
s = socket.socket(socket.AF_UNIX); s.settimeout(3); s.connect("monitor.sock")
s.sendall(b"screendump frame.ppm\n"); time.sleep(1)
P
sed -n '/=== QNX Screen/,$p' serial.log
