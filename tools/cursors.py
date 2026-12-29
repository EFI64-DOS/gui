# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
"""Compile Kenney Cursor Pack 1.1 (CC0) for the desktop and boot-time Setup."""
from pathlib import Path
import sys

from PIL import Image

# Hotspots in the original 32x32 canvas. Both UIs receive the same click point.
shapes = {
    "Arrow": ("pointer_b", 10, 7),
    "Link": ("hand_small_point", 11, 6),
    "Grab": ("hand_small_open", 16, 16),
    "Drag": ("hand_small_closed", 16, 16),
    "Resize": ("resize_a_diagonal_mirror", 16, 16),
}
root = Path(__file__).resolve().parents[1] / "cursor-pack/PNG/Outline/Default"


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
        image = Image.open(root / (name + ".png")).convert("RGBA")
        if image.size != (32, 32):
            raise ValueError(f"Unexpected dimensions for {name}")
        yield f"static const Pointer pointer{role} = {{{x}, {y}, {{"
        # The desktop's framebuffer API is write-only. Reserve zero for
        # transparency and retain the grayscale shading within the outline.
        for row in range(32):
            values = []
            for col in range(32):
                r, g, b, a = image.getpixel((col, row))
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
