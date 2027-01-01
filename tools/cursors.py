# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
"""Compile Kenney Cursor Pack 1.1 (CC0) for the desktop and boot-time Setup."""
from pathlib import Path
import struct
import sys
import zlib

# Hotspots in the original 32x32 canvas. Both UIs receive the same click point.
shapes = {
    "Arrow": ("pointer_b", 10, 7),
    "Link": ("hand_small_point", 11, 6),
    "Grab": ("hand_small_open", 16, 16),
    "Drag": ("hand_small_closed", 16, 16),
    "Resize": ("resize_a_diagonal_mirror", 16, 16),
}
root = Path(__file__).resolve().parents[1] / "cursor-pack/PNG/Outline/Default"


def rgba_rows(path):
    """Read the tracked 32x32 RGBA PNGs without a host Pillow install."""
    data = path.read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"Not PNG: {path}")
    compressed = bytearray()
    position = 8
    dimensions = None
    palette = b""
    transparency = b""
    while position + 12 <= len(data):
        size = struct.unpack_from(">I", data, position)[0]
        kind = data[position + 4:position + 8]
        payload = data[position + 8:position + 8 + size]
        checksum = struct.unpack_from(">I", data, position + 8 + size)[0]
        if zlib.crc32(kind + payload) & 0xffffffff != checksum:
            raise ValueError(f"Bad PNG checksum: {path}")
        position += size + 12
        if kind == b"IHDR":
            dimensions = struct.unpack(">IIBBBBB", payload)
        elif kind == b"PLTE":
            palette = payload
        elif kind == b"tRNS":
            transparency = payload
        elif kind == b"IDAT":
            compressed.extend(payload)
        elif kind == b"IEND":
            break
    if dimensions not in ((32, 32, 8, 6, 0, 0, 0), (32, 32, 8, 3, 0, 0, 0)):
        raise ValueError(f"Expected non-interlaced 32x32 RGBA or palette: {path}")
    indexed = dimensions[3] == 3
    stride = 32 if indexed else 32 * 4
    bpp = 1 if indexed else 4
    raw = zlib.decompress(compressed)
    if len(raw) != 32 * (1 + stride):
        raise ValueError(f"Invalid PNG data size: {path}")
    rows = []
    prior = bytearray(stride)
    for y in range(32):
        offset = y * (1 + stride)
        filtering = raw[offset]
        scan = raw[offset + 1:offset + 1 + stride]
        row = bytearray(len(scan))
        for i, value in enumerate(scan):
            left = row[i - bpp] if i >= bpp else 0
            above = prior[i]
            upper_left = prior[i - bpp] if i >= bpp else 0
            if filtering == 0:
                predictor = 0
            elif filtering == 1:
                predictor = left
            elif filtering == 2:
                predictor = above
            elif filtering == 3:
                predictor = (left + above) // 2
            elif filtering == 4:
                estimate = left + above - upper_left
                distances = (abs(estimate - left), abs(estimate - above), abs(estimate - upper_left))
                predictor = (left, above, upper_left)[distances.index(min(distances))]
            else:
                raise ValueError(f"Unsupported PNG filter {filtering}: {path}")
            row[i] = (value + predictor) & 255
        if indexed:
            pixels = bytearray()
            for index in row:
                pos = index * 3
                if pos + 3 > len(palette):
                    raise ValueError(f"Invalid palette index in {path}")
                pixels.extend(palette[pos:pos + 3])
                pixels.append(transparency[index] if index < len(transparency) else 255)
            rows.append(pixels)
        else:
            rows.append(row)
        prior = row
    return rows


def generate():
    yield """// Generated from Kenney Cursor Pack 1.1 (CC0).
#pragma once
enum { POINTER_SIZE = 32 };
typedef struct {
    int hotX, hotY;
    unsigned char pixels[POINTER_SIZE][POINTER_SIZE];
} Pointer;
"""
    for role, (name, x, y) in shapes.items():
        image = rgba_rows(root / (name + ".png"))
        yield f"static const Pointer pointer{role} = {{{x}, {y}, {{"
        # The desktop's framebuffer API is write-only. Reserve zero for
        # transparency and retain the grayscale shading within the outline.
        for row in range(32):
            values = []
            for col in range(32):
                r, g, b, a = image[row][col * 4:col * 4 + 4]
                values.append(0 if a < 128 else 1 + (r + g + b) * 254 // 765)
            yield "    {" + ",".join(map(str, values)) + "},"
        yield "}};"
    yield """
static inline unsigned pointerColor(unsigned shade) {
    return ((shade - 1) * 255 / 254) * 0x010101u;
}
"""


if __name__ == "__main__":
    Path(sys.argv[1]).write_text("\n".join(generate()))
