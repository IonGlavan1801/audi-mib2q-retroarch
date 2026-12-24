#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
tag=v9.1.0
commit=fd1952d814da738ed107e05583b3e02ac11e88ff
patch="$root/vendor/qemu/patches/mib2q-qemu-v9.1.0.patch"
src="$root/vendor/qemu-upstream"
build="$src/build-mib2q"
glpass_src="$root/vendor/qemu/glpass"
glpass_build_src="$root/vendor/glpass"
render_build="$glpass_build_src/build"
output=${QNX_QEMU_OUTPUT:-$root/build/qemu-system-arm.rebuilt}

host_os=$(uname -s)
linux_patch="$root/vendor/qemu/patches/mib2q-qemu-v9.1.0-linux.patch"
qemu_url=${QEMU_GIT_URL:-https://gitlab.com/qemu-project/qemu.git}

# Apple ld rejects Mach-O object archives emitted by Homebrew GNU binutils.
# Keep Homebrew libraries/pkg-config available, but force /usr/bin/ar through
# PATH for QEMU's Meson/Ninja archive rules.
if [[ "$host_os" == Darwin ]]; then
    PATH=$(printf '%s' "$PATH" | tr ':' '\n' | grep -v '/binutils/' | paste -sd: -)
    export PATH
    cc=clang ar=/usr/bin/ar ranlib=/usr/bin/ranlib
    render_cflags=(-DGL_SILENCE_DEPRECATION)
    pie_flag=(--disable-pie)
    python=${QEMU_PYTHON:-/opt/homebrew/bin/python3.12}
else
    # Ubuntu 24.04: see README.md for the package list.
    cc=${CC:-cc} ar=${AR:-ar} ranlib=${RANLIB:-ranlib}
    render_cflags=()
    pie_flag=()  # Ubuntu's compiler links PIE by default
    python=${QEMU_PYTHON:-/usr/bin/python3}
    for module in glib-2.0 pixman-1 opengl egl; do
        pkg-config --exists "$module" || {
            echo "missing development package for $module (see tools/qnx-qemu/README.md)" >&2
            exit 1
        }
    done
fi

[[ "$(shasum -a 256 "$patch" | awk '{print $1}')" == \
    060c3ca739c01b6f889656b89220445354a49e74c8360f775836d4b56c6e17e7 ]] || {
    echo "MIB2Q QEMU patch hash mismatch" >&2
    exit 1
}

if [[ ! -d "$src/.git" ]]; then
    git clone --depth 1 --branch "$tag" "$qemu_url" "$src"
fi
[[ "$(git -C "$src" rev-parse HEAD)" == "$commit" ]] || {
    echo "unexpected QEMU source commit" >&2
    exit 1
}

marker="$src/.mib2q-patch-sha256"
patches=("$patch")
[[ "$host_os" == Darwin ]] || patches+=("$linux_patch")
patch_hash=$(cat "${patches[@]}" | shasum -a 256 | awk '{print $1}')
if [[ ! -f "$marker" || "$(<"$marker")" != "$patch_hash" ]]; then
    if [[ -f "$marker" ]]; then
        echo "patch set changed; remove $src and run again" >&2
        exit 1
    fi
    for item in "${patches[@]}"; do
        git -C "$src" apply --check "$item"
        git -C "$src" apply "$item"
    done
    printf '%s\n' "$patch_hash" > "$marker"
fi

mkdir -p "$glpass_build_src"
rsync -a --delete "$glpass_src/" "$glpass_build_src/"
mkdir -p "$render_build/obj"
for unit in backend_gl decoder gl2_dispatch glpass_gpu_device_gl server_shm; do
    "$cc" -O2 -fPIC ${render_cflags[@]+"${render_cflags[@]}"} \
        -I"$glpass_build_src" \
        -I"$glpass_build_src/host" \
        -c "$glpass_build_src/host/$unit.c" \
        -o "$render_build/obj/$unit.o"
done
"$ar" rcs "$render_build/libglpassrender_gl.a" "$render_build"/obj/*.o
"$ranlib" "$render_build/libglpassrender_gl.a"

mkdir -p "$build"
if [[ ! -f "$build/config-host.mak" ]]; then
    (cd "$build" && ../configure --python="$python" \
        --target-list=arm-softmmu --disable-capstone --disable-docs \
        --disable-fuse --enable-plugins --disable-werror ${pie_flag[@]+"${pie_flag[@]}"})
fi
ninja -C "$build" qemu-system-arm
mkdir -p "$(dirname "$output")"
staged="${output}.staged"
if [[ "$host_os" == Darwin ]]; then
    cp -X "$build/qemu-system-arm" "$staged"
else
    cp "$build/qemu-system-arm" "$staged"
fi
chmod 0755 "$staged"
mv -f "$staged" "$output"
echo "built QEMU: $output"
echo "QEMU size: $(wc -c < "$output" | tr -d ' ')"
shasum -a 256 "$output"
