#!/usr/bin/env python3
"""
Draws the face with the watch's own LPD firmware, in an emulated Cortex-M.

    tests/firmware.py LPD.CORE.BIN OUTPUT_DIRECTORY

The firmware (from the vendor partition, build 2024-07-19) is not part of this
repository. Its digital clock drawing function gets the metadata and the images
of the library, and the result has to be what the library's preview shows.
Needs unicorn and pillow.
"""
import hashlib
import os
import struct
import subprocess
import sys

from PIL import Image
from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP)

SHA256 = "8b390a1fdd141ba1ee95616277b32a23bf42e4cba7cca3b82aae598483b2e66c"
DRAW_DIGIT, LOG, META_OPS = 0x108A08, 0x105E04, 0x120C34
SRAM, DRAM, STUB = 0x100000, 0xDA000000, 0x300000
META, TIME, STACK, RETURN = 0x180000, 0x170000, 0x1F0000, 0x300100
COMPOSER, DPU = 64, 64 + 2400
LAYOUT = META + COMPOSER + 632 + 2 * 136
TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "aod-offload")


def emulator(firmware, dump):
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    uc.mem_map(SRAM, 0x100000)
    uc.mem_map(DRAM, 0xC00000)
    uc.mem_map(STUB, 0x1000)
    uc.mem_write(SRAM, firmware)
    uc.mem_write(LOG, b"\x70\x47")  # no log
    # the metadata comes from a stub: ldr r0, [pc, #0]; bx lr
    uc.mem_write(STUB, b"\x00\x48\x70\x47" + struct.pack("<I", META))
    uc.mem_write(STUB + 0x40, struct.pack("<I", STUB | 1))
    uc.mem_write(META_OPS, struct.pack("<I", STUB + 0x40))
    uc.mem_write(META, struct.pack("<4I", 60, 0, 0, 1))
    uc.mem_write(META + COMPOSER, dump[:2400])
    uc.mem_write(META + DPU, struct.pack("<4I", 1, 450, 450, 60))
    uc.mem_write(DRAM, dump[2400:])
    return uc


def draw(uc, hour, minute, meta):
    canvas = struct.unpack_from("<I", meta, 32 + 60 + 56)[0]
    uc.mem_write(DRAM + canvas, bytes(810000))
    uc.mem_write(TIME, struct.pack("<Q", minute << 6 | hour << 12 | 1 << 17))
    uc.reg_write(UC_ARM_REG_SP, STACK)
    uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
    uc.reg_write(UC_ARM_REG_R0, DRAM + canvas)
    uc.reg_write(UC_ARM_REG_R1, LAYOUT)
    uc.reg_write(UC_ARM_REG_R2, TIME)
    uc.emu_start(DRAW_DIGIT | 1, RETURN, count=20_000_000)
    if uc.reg_read(UC_ARM_REG_R0):
        raise SystemExit("the firmware refused to draw")
    bg = Image.frombytes("RGBA", (450, 450), bytes(uc.mem_read(DRAM, 810000)), "raw", "BGRA")
    fg = Image.frombytes("RGBA", (450, 450), bytes(uc.mem_read(DRAM + canvas, 810000)), "raw", "BGRA")
    bg.alpha_composite(fg)
    return bg.convert("RGB")


def main():
    firmware = open(sys.argv[1], "rb").read()
    if hashlib.sha256(firmware).hexdigest() != SHA256:
        raise SystemExit("another build of the firmware, the addresses do not fit")
    out, ran = sys.argv[2], 0
    cases = [
        ([], [(0, 0), (9, 59), (10, 0), (12, 59), (23, 59)]),
        (["12h"], [(0, 5), (9, 59), (10, 0), (12, 59), (13, 0), (23, 59)]),
        (["offset=60"], [(22, 59), (23, 0), (23, 59)]),
        (["offset=-330"], [(0, 0), (5, 29), (5, 30), (23, 59)]),
        (["offset=345", "12h"], [(6, 14), (6, 15), (18, 15)]),
        (["shift=10,-10"], [(20, 48)]),
        (["shift=-10,10"], [(20, 48)]),
    ]
    for options, times in cases:
        path = os.path.join(out, "dump.bin")
        subprocess.run([TOOL, "dump", path, *options], check=True)
        dump = open(path, "rb").read()
        uc = emulator(firmware, dump)
        for hour, minute in times:
            name = os.path.join(out, "-".join([f"{hour:02}{minute:02}", *options]).replace("=", "").replace(",", "_"))
            image = draw(uc, hour, minute, dump)
            image.save(name + ".png")
            subprocess.run([TOOL, "render", f"{hour}:{minute}", name + ".ppm", *options], check=True)
            preview = Image.open(name + ".ppm")
            worst = max(abs(a - b) for a, b in zip(image.tobytes(), preview.tobytes()))
            for i, (a, b) in enumerate(zip(image.tobytes(), preview.tobytes())):
                x, y = i // 3 % 450, i // 3 // 450
                if a and (x - 224.5) ** 2 + (y - 224.5) ** 2 > 225 ** 2:
                    raise SystemExit(f"{name}: outside of the round panel at {x},{y}")
            print(f"{hour:02}:{minute:02} {' '.join(options) or '24h':22} largest difference {worst}")
            if worst > 3:
                raise SystemExit(f"{name}: not what the preview shows")
            ran += 1
    print(f"{ran} drawings by the firmware are right")


main()
