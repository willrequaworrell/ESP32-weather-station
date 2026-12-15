"""Rasterize the prototype's Arial typography into a shared monochrome glyph atlas."""

import hashlib
import sys
from io import StringIO
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

font_dir = Path("/System/Library/Fonts/Supplemental")
characters = [chr(i) for i in range(32, 127)] + ["°", "·"]
fonts = [("small", 14, False), ("heading", 15, True), ("condition", 20, True),
         ("temperature", 68, True), ("compactTemperature", 48, True), ("unit", 23, True),
         ("displayTime", 30, True), ("rangeFont", 17, True), ("daylightTime", 26, True)]

with StringIO() as out:
    out.write("#pragma once\n")
    for name, size, bold in fonts:
        font = ImageFont.truetype(str(font_dir / ("Arial Bold.ttf" if bold else "Arial.ttf")), size)
        bitmap, glyphs = [], []
        for char in characters:
            left, top, right, bottom = font.getbbox(char, anchor="ls")
            width, height = right - left, bottom - top
            image = Image.new("1", (width, height))
            if width and height:
                ImageDraw.Draw(image).text((-left, -top), char, font=font, anchor="ls", fill=1)
            glyphs.append((len(bitmap), width, height, left, top, round(font.getlength(char))))
            bits = [int(pixel != 0) for pixel in image.get_flattened_data()]
            bits += [0] * (-len(bits) % 8)
            bitmap.extend(sum(bit << (7 - index) for index, bit in enumerate(bits[start:start+8]))
                          for start in range(0, len(bits), 8))
        out.write(f"static const uint8_t {name}Pixels[] = {{\n")
        for start in range(0, len(bitmap), 24):
            out.write(",".join(map(str, bitmap[start:start+24])) + ",\n")
        out.write(f"}};\nstatic const Glyph {name}Glyphs[] = {{\n")
        for glyph in glyphs:
            out.write("{" + ",".join(map(str, glyph)) + "},\n")
        out.write(f"}};\nstatic const Font {name} = {{{name}Pixels, {name}Glyphs}};\n")
    atlas = out.getvalue().encode("ascii")

if hashlib.sha256(atlas).hexdigest() != "5096e82108c9b76601ac2f11089804a564cfae91bd6a36df9d53ca6e4d00c41e":
    sys.exit("Unexpected font atlas. Check macOS Arial, Arial Bold and Pillow 13.0.0 (see dashboard/README.md).")
Path(sys.argv[1]).write_bytes(atlas)
