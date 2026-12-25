# QNX Screen from an MHI2Q unit on QEMU

Boots QNX 6.5 with the unit's own graphics server (`screen`, `libscreen.so.1`,
`libWFD.so.1`) and shows a picture on the emulated 1024x480 display.

Screen drives displays through an OpenWF Display driver. The stock one programs
the APQ8064 display controller, which QEMU does not model.
[guest/openwfd_virt.c](guest/openwfd_virt.c) replaces it: it reports the two
displays of `graphics_MMX2.conf` (1440x542 cluster, 1024x480 centre) and copies
committed frames for the centre display to the scanout plane of luka-dev's
MU1316 QEMU engine.

| Step | State |
| --- | --- |
| Stock `screen` starts and lists both displays | works |
| Picture posted through `libscreen` reaches the console, compared pixel by pixel | works |
| Stock J9 virtual machine starts and prints its version | works, but the process does not exit afterwards |
| OpenGL ES through the unit's Adreno libraries | not started: needs `/dev/kgsl-3D` |
| Audi HMI | not started |

Tested on Ubuntu 24.04 with files from MHI2Q_ER_AUG22_P5092 (MU1329). The machine
is QEMU's generic `virt` with a generic QNX kernel, not an APQ8064 model.

## Run

First follow the Linux section of [../qnx-qemu/README.md](../qnx-qemu/README.md)
up to `prepare-runtime.sh`. Then build the engine and run the tests:

```sh
cd tools/qnx-display
git clone --filter=blob:none --no-checkout https://github.com/luka-dev/mib2q-carplay-rgi.git engine-src
git -C engine-src sparse-checkout set --no-cone /tests/ /toolchain/qnx65-abi/
git -C engine-src checkout ac6817a38d68e34a8e8d38f08e84f2a08644af89
engine-src/tests/carplay_lab/mhi2q/lab.sh build

export QNX_DOCKER_IMAGE=qnx65-armv7-toolchain:8.5
mkdir -p firmware/extra
./build-guest.sh <ifs_display>/proc/boot firmware/extra
./run-display.sh && ./check-frame.py build/run/frame.ppm
./probe-j9.sh <ifs_hmi>/ifs
```

The engine also needs `libavcodec-dev libavutil-dev libswscale-dev`.
The `ifs_*` trees come from `mifs-stage2/10/default/ifs2.img` of your own unit's
firmware. `build/`, `engine-src/` and `firmware/` are ignored by Git. Nothing here
is meant to be installed in a car.

`openwfd_virt.c` is GPL-3.0: its image layout and scanout protocol follow
`engine/wfd-ports.patch` in luka-dev/mib2q-carplay-rgi.
