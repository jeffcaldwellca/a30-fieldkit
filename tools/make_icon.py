#!/usr/bin/env python3
"""Writes sdcard/FieldKit/icon.png: a '>_' prompt in the accent colour on the app background."""
import struct, sys, zlib

W = H = 128
BG, FG = (0x10, 0x14, 0x18), (0x4F, 0xC3, 0xF7)
px = [[BG] * W for _ in range(H)]

def rect(x0, y0, x1, y1):
    for y in range(max(0, y0), min(H, y1)):
        for x in range(max(0, x0), min(W, x1)):
            px[y][x] = FG

# '>' chevron: two thick diagonal strokes
for i in range(26):
    rect(26 + i, 34 + i, 38 + i, 46 + i)        # down-right stroke
    rect(26 + i, 82 - i, 38 + i, 94 - i)        # up-right stroke
rect(66, 84, 104, 96)                           # '_'

raw = b"".join(b"\x00" + bytes(c for p in row for c in p) for row in px)
def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) \
    + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
open(sys.argv[1], "wb").write(png)
