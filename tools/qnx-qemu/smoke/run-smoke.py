#!/usr/bin/env python3
"""Boot the bare-metal smoke guest and check devices, rendering and input.

Needs only the built QEMU and arm-none-eabi-gcc; no QNX and no firmware files.
"""
import json
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE.parent / "build" / "smoke"
QEMU = os.environ.get("QNX_QEMU_BIN", str(HERE.parent / "build" / "qemu-system-arm.rebuilt"))
CC = os.environ.get("ARM_NONE_EABI_CC", "arm-none-eabi-gcc")
KEY = 0x2A
EXPECTED = ["keypad-id", "ohci-revision", "gpu-host-ready", "vertex-shader",
            "fragment-shader", "program-link", "keypad-event"]


def connect(path, deadline):
    while True:
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(str(path))
            return s
        except OSError:
            s.close()
            if time.time() > deadline:
                raise
            time.sleep(0.05)


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    elf, serial, log, ppm = (BUILD / n for n in ("guest.elf", "serial.log", "qemu.log", "frame.ppm"))
    for old in (serial, ppm):
        old.unlink(missing_ok=True)
    subprocess.run([CC, "-mcpu=cortex-a15", "-marm", "-mfloat-abi=soft", "-mno-unaligned-access",
                    "-O2", "-Wall", "-Wextra", "-ffreestanding", "-fno-builtin", "-nostdlib",
                    "-T", str(HERE / "guest.ld"), str(HERE / "guest.c"), "-lgcc", "-o", str(elf)], check=True)
    deadline = time.time() + float(os.environ.get("SMOKE_TIMEOUT", "60"))
    with tempfile.TemporaryDirectory() as tmp, open(log, "w") as logfile:
        qmp_path, key_path = pathlib.Path(tmp, "qmp"), pathlib.Path(tmp, "key")
        proc = subprocess.Popen(
            [QEMU, "-M", "virt", "-m", "1024", "-smp", "4", "-cpu", "cortex-a15,cntfrq=12500000",
             "-L", str(HERE.parent / "vendor/qemu-upstream/pc-bios"), "-nic", "none",
             "-device", f"loader,file={elf},cpu-num=0", "-display", "none",
             "-serial", f"file:{serial}", "-qmp", f"unix:{qmp_path},server=on,wait=off",
             "-chardev", f"socket,id=keypad,path={key_path},server=on,wait=off"],
            stdout=logfile, stderr=logfile)

        def wait_for(text):
            while text not in (serial.read_text() if serial.exists() else ""):
                if proc.poll() is not None or time.time() > deadline:
                    raise RuntimeError(f"no '{text}' from guest; see {serial} and {log}")
                time.sleep(0.05)

        try:
            qmp = connect(qmp_path, deadline)
            key = connect(key_path, deadline)
            stream = qmp.makefile("rw")
            stream.readline()

            def command(name, **args):
                stream.write(json.dumps({"execute": name, "arguments": args}) + "\n")
                stream.flush()
                while True:
                    answer = json.loads(stream.readline())
                    if "error" in answer:
                        raise RuntimeError(answer["error"])
                    if "return" in answer:
                        return answer["return"]

            command("qmp_capabilities")
            wait_for("SMOKE frame-presented")
            time.sleep(0.3)  # let the main loop blit the frame to the console
            command("screendump", filename=str(ppm))
            key.sendall(bytes([KEY]))
            wait_for("SMOKE done")
        except Exception as error:  # report every failure the same way
            print(f"FAIL: {error}", file=sys.stderr)
            return 1
        finally:
            proc.kill()
            proc.wait()

    output = serial.read_text()
    print(output, end="")
    failed = [name for name in EXPECTED if f"SMOKE {name} ok " not in output]
    if f"keypad-event ok {KEY:08x}" not in output:
        failed.append("keypad byte value")
    header, size, depth, pixels = ppm.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())

    def pixel(x, y):
        at = 3 * (y * width + x)
        return tuple(pixels[at:at + 3])

    print(f"frame {width}x{height}: left={pixel(256, 240)} right={pixel(768, 240)}")
    if (width, height) != (1024, 480) or pixel(256, 240) != (255, 0, 0) or pixel(768, 240) != (0, 0, 255):
        failed.append("rendered frame")
    print("MIB2Q device smoke: " + ("FAIL " + ", ".join(failed) if failed else "PASS"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
