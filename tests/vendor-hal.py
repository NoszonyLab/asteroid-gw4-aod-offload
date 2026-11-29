#!/usr/bin/env python3
"""The files of vendor-hal.sh: the HAL's input from a dump, and the comparison."""
import os
import struct
import sys

mode, directory, dump = sys.argv[1:]
data = open(dump, "rb").read()
meta, rmem = data[:2400], data[2400:]
RESOURCE = [struct.unpack_from("<B3xIIB3x8IB3xII", meta, 32 + 60 * i) for i in range(3)]
width, height, font = RESOURCE[2][1], RESOURCE[2][2], RESOURCE[2][14]
cell = (width * height * 4 + 4095) & ~4095


def rgba(bgra):
    out = bytearray(bgra)
    out[0::4], out[2::4] = bgra[2::4], bgra[0::4]
    return bytes(out)


if mode == "prepare":
    sheet = bytearray(10 * width * height * 4)
    for digit in range(10):
        glyph = rgba(rmem[font + digit * cell:][:width * height * 4])
        for y in range(height):
            offset = (10 * y + digit) * width * 4
            sheet[offset:offset + width * 4] = glyph[y * width * 4:][:width * 4]
    open(os.path.join(directory, "glyphs"), "wb").write(sheet)
    open(os.path.join(directory, "bg"), "wb").write(rgba(rmem[:810000]))
    pos = struct.unpack_from("<8I", meta, 632 + 2 * 136 + 44)
    print(f"GLYPH_W={width} GLYPH_H={height} GLYPH_FILE='{directory}/glyphs' BG_FILE='{directory}/bg' "
          f"POSITIONS={pos[0]}:{pos[1]}:{pos[4]}:{pos[5]}")
else:
    names = [n for n in os.listdir(directory) if n.endswith("-49606cca")]
    if len(names) != 1 or open(os.path.join(directory, names[0]), "rb").read() != meta:
        raise SystemExit("the metadata is different")
    if open(os.path.join(directory, "rmem"), "rb").read() != rmem:
        raise SystemExit("the memory is different")
