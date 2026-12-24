#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
cd "$root"

status=0
while read -r expected path; do
    [ -n "$expected" ] || continue
    # The pinned engine is a macOS binary; elsewhere build-qemu.sh makes one.
    if [ "$path" = runtime/qemu-system-arm ] && [ "$(uname -s)" != Darwin ]; then
        echo "SKIP $path (macOS build)"
        continue
    fi
    if [ ! -f "$path" ]; then
        echo "MISSING $path" >&2
        status=1
        continue
    fi
    actual=$(shasum -a 256 "$path" | awk '{print $1}')
    if [ "$actual" != "$expected" ]; then
        echo "MISMATCH $path: $actual != $expected" >&2
        status=1
    else
        echo "OK $path"
    fi
done < runtime.sha256

exit "$status"
