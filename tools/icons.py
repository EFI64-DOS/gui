# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
"""Build a fixed-layout palette and two native resolutions per Chicago95 icon."""
import hashlib
import io
import os
from pathlib import Path
import struct
import sys
from urllib.request import urlopen

from PIL import Image

REV = "5da19b8b1e2a886ebf6628403023d5fac3acc3ee"
BASE = f"https://raw.githubusercontent.com/grassmunk/Chicago95/{REV}/Icons/Chicago95/"
ROOT = Path(__file__).resolve().parents[1]


def load(name, digest):
    path = ROOT / "upstream" / name
    if path.exists():
        data = path.read_bytes()
    else:
        if os.getenv("EDOS_OFFLINE") == "ON":
            sys.exit(f"Missing offline icon {path}")
        with urlopen(BASE + name, timeout=30) as response:
            data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Unexpected Chicago95 icon contents: {name}")
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return Image.open(io.BytesIO(data)).convert("RGBA")


def build():
    # Each pair follows the icon IDs in gui.h. Index zero is transparent.
    colors = {None: 0}
    pixels = bytearray()
    for i, line in enumerate((ROOT / "tools/icons.sha256").read_text().splitlines()):
        # Keep the EDICONS1 Start slot transparent so older packs still
        # share the same logout icon offset. GUI supplies Start itself.
        if i == 2 * 8:
            pixels.extend(bytes(16 * 16 + 32 * 32))
        digest, name = line.split()
        image = load(name, digest)
        size = 16 if i % 2 == 0 else 32
        if image.size != (size, size):
            raise ValueError(name)
        for r, g, b, a in image.getdata():
            if a not in (0, 255):
                raise ValueError(f"Unsupported partial alpha in {name}")
            color = (r << 16 | g << 8 | b) if a else None
            pixels.append(colors.setdefault(color, len(colors)))
    palette = b"".join(struct.pack("<I", color or 0) for color in colors)
    notice = (f"Chicago95 icons, Grassmunk, AdrianoML, EMH-Mark-I and contributors. "
              f"Upstream license notice: GPL-3.0+/MIT. "
              f"https://github.com/grassmunk/Chicago95/tree/{REV}/Icons/Chicago95")
    return b"EDICONS1" + palette.ljust(1024, b"\0") + pixels + notice.encode("ascii")


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(build())
