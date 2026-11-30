#!/usr/bin/env python3
"""
Draws the face with the watch's own LPD firmware, in an emulated Cortex-M.

    tests/firmware.py LPD.CORE.BIN OUTPUT_DIRECTORY
    tests/firmware.py LPD.CORE.BIN --pictures DUMP...

The second one takes pictures of other faces, as tests/fuzz.c writes them, through
the way they have in the firmware: it finds the layouts, draws all of them at several
times, and has to read and write only where it may.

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
from unicorn import (UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc, UcError)
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_SP)

SHA256 = "8b390a1fdd141ba1ee95616277b32a23bf42e4cba7cca3b82aae598483b2e66c"
DRAW_DIGIT, LOG, META_OPS = 0x108A08, 0x105E04, 0x120C34
CHECK, OVERLAY, CANVAS_INFO = 0x10AFB0, 0x109CD4, 0x109ED4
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


def call(uc, function, *arguments):
    uc.reg_write(UC_ARM_REG_SP, STACK)
    uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
    for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), arguments):
        uc.reg_write(register, value)
    uc.emu_start(function | 1, RETURN, count=50_000_000)
    if uc.reg_read(UC_ARM_REG_PC) & ~1 != RETURN:
        raise SystemExit("the firmware does not come back")
    return uc.reg_read(UC_ARM_REG_R0)


def shown(layout, hour, minute):
    """The digits of a layout: position, digit"""
    form, offset, no_zero = layout["aux"][0], layout["aux"][2], layout["aux"][5]
    total = (hour * 60 + minute + (offset - 1440 if offset else 0)) % 1440
    hour = total // 60
    if form == 0:
        hour = hour % 12 or 12
    digits = (hour // 10, hour % 10, total % 60 // 10, total % 10)
    for i, digit in enumerate(digits):
        if layout["rsc"][i] and not (i == 0 and digit == 0 and no_zero):
            yield layout["pos"][i], digit


def parse(meta):
    resources, layouts = [], []
    for i in range(struct.unpack_from("<I", meta, 24)[0]):
        fields = struct.unpack_from("<B3xIIB3x8IB3xII", meta, 32 + 60 * i)
        resources.append({"type": fields[0], "width": fields[1], "height": fields[2], "addr": fields[14]})
    for i in range(struct.unpack_from("<I", meta, 28)[0]):
        fields = struct.unpack_from("<B3x10I20I10B", meta, 632 + 136 * i)
        layouts.append({"aux": fields[3:11], "pos": list(zip(fields[11:31:2], fields[12:31:2])), "rsc": fields[31:]})
    return resources, layouts


def picture(firmware, dump):
    """Returns what is wrong"""
    resources, layouts = parse(dump[:2400])
    uc = emulator(firmware, dump)
    canvas = resources[1]["addr"]
    fonts = [(r["addr"], r["addr"] + 10 * ((r["width"] * r["height"] * 4 + 4095) & ~4095)) for r in resources[2:]]
    bad = []

    def stray(_uc, access, address, size, _value, _data):
        bad.append(f"access {access} of {size} bytes at {address:x}")

    def forbid(kind, allowed):
        """Everything of the memory but these"""
        at = 0
        for start, end in [*sorted(allowed), (0xC00000, 0xC00000)]:
            if at < start:
                uc.hook_add(kind, stray, begin=DRAM + at, end=DRAM + start - 1)
            at = end

    forbid(UC_HOOK_MEM_WRITE, [(canvas, canvas + 810000)])
    forbid(UC_HOOK_MEM_READ, [(canvas, canvas + 810000), *fonts])
    uc.hook_add(UC_HOOK_MEM_WRITE, stray, begin=META, end=META + 4095)
    uc.mem_write(META + DPU + 16, struct.pack("<5I", 1, 1, 1, 1, 1))  # clocks of the panel
    if call(uc, CHECK):
        bad.append("the firmware's own check refuses it")
    # a block for what it finds out of the metadata: the frames, then the layouts in their order
    info = 0x160000
    for kind in (1, 2):
        uc.mem_write(info, bytes(0x100))
        if call(uc, (OVERLAY, CANVAS_INFO)[kind - 1], info, kind, kind) >> 31:
            bad.append(f"layer {kind} refused")
    count = struct.unpack("<I", uc.mem_read(info + 8, 4))[0]
    found = struct.unpack(f"<{count}I", uc.mem_read(info + 0x28, 4 * count))
    if sorted(found) != [LAYOUT - 2 * 136 + 136 * i for i in range(len(layouts))]:
        bad.append(f"layouts at {found}")
    for hour, minute in ((0, 0), (9, 59), (10, 0), (12, 34), (13, 0), (23, 59)):
        uc.mem_write(DRAM + canvas, bytes(810000))
        uc.mem_write(TIME, struct.pack("<Q", minute << 6 | hour << 12 | 1 << 17))
        want, layers = Image.new("RGBA", (450, 450)), 0
        for address in found:
            i = (address - LAYOUT) // 136 + 2
            if i < 2:
                continue
            if call(uc, DRAW_DIGIT, DRAM + canvas, address, TIME):
                bad.append("the firmware refused to draw")
            r = resources[i]
            size = r["width"] * r["height"] * 4
            for pos, digit in shown(layouts[i], hour, minute):
                at = r["addr"] + digit * ((size + 4095) & ~4095)
                cell = Image.frombytes("RGBA", (r["width"], r["height"]), dump[2400 + at:2400 + at + size], "raw", "BGRA")
                want.alpha_composite(cell, pos)
                layers += 1
        got = Image.frombytes("RGBA", (450, 450), bytes(uc.mem_read(DRAM + canvas, 810000)), "raw", "BGRA")
        # over the background, where it counts
        bg = Image.frombytes("RGBA", (450, 450), dump[2400:2400 + 810000], "raw", "BGRA")
        a, b = (Image.alpha_composite(bg, image).tobytes() for image in (got, want))
        worst = max(map(abs, map(int.__sub__, a, b))) if a != b else 0
        # each of them that lies over the others is rounded down once more
        if worst > 2 + layers:
            bad.append(f"{hour}:{minute}: differs by {worst}")
    return bad


def pictures(firmware, paths):
    for path in paths:
        try:
            bad = picture(firmware, open(path, "rb").read())
        except UcError as e:
            bad = [f"fault: {e}"]
        if bad:
            raise SystemExit(f"{path}: {bad[0]}")
    print(f"{len(paths)} pictures: no access but to the canvas and the cells, and right at 6 times each")


def main():
    firmware = open(sys.argv[1], "rb").read()
    if hashlib.sha256(firmware).hexdigest() != SHA256:
        raise SystemExit("another build of the firmware, the addresses do not fit")
    if sys.argv[2] == "--pictures":
        return pictures(firmware, sys.argv[3:])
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
