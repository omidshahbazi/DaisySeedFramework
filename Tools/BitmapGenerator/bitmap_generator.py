"""Converts a font, an image or a list of SVG icons to the C++ header that LCDCanvas draws.

    python bitmap_generator.py --input C:/Windows/Fonts/calibrib.ttf --size 64 --bpp 2 --output Output --glyphs "Some Characters 2 Export"
    python bitmap_generator.py --input Image.png --size 48 --bpp 4 --output Output
    python bitmap_generator.py --input Icons.json --size 48 --bpp 2 --output Output

This makes calibrib_64_2BPP.h in the output folder. The header is not written again if nothing has
changed in it, unless --force is given. With --debug a font or a list of icons also gets a .bmp file, to
check its characters by eye.

A list of icons becomes a font, the .json file has the character of each icon:

    {
        "a": { "file": "Pedal.svg", "layer": "Background" },
        "b": { "file": "Pedal.svg", "layer": "Main" },
        "c": { "file": "Record.svg", "height": 0.5 }
    }

The files are next to the .json file. Without a layer the whole drawing is used. The height is for the page
of the drawing, 1 is as tall as the font. The colors don't matter, only the shape is taken.

The libraries that it needs are in requirements.txt
"""

import argparse
import io
import json
import math
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass
from pathlib import Path

import resvg_py
from PIL import Image, ImageDraw, ImageFont

ELEMENT_BITS = 64  # Font::DataType and Bitmap::DataType are uint64_t
MAX_BYTE = 255

SIZES = range(8, 65)
BITS_PER_PIXEL = (1, 2)
IMAGE_BITS_PER_PIXEL = (1, 2, 4)

SMOOTHING = 16  # Glyphs are drawn this many times bigger and then averaged
METRICS_SIZE = 2048

DEVICE_CHARACTERS = [chr(code) for code in range(32, 127)]  # The strings of the device are ASCII
MISSING_CHARACTER = "\uFFFF"  # Never in a font, so it is drawn as the missing character sign

# How LCDCanvas reads the 2 bits of a pixel, from empty to full
LEVELS = (0b00, 0b10, 0b11, 0b01)

SVG = "{http://www.w3.org/2000/svg}"
LAYER_NAME = "{http://www.inkscape.org/namespaces/inkscape}label"

PREVIEW_COLUMN_COUNT = 16
PREVIEW_SPACING = 2  # Between the boxes of two characters
SHAPE_COLOR = (255, 105, 180)
ADVANCE_COLOR = (255, 255, 0)


@dataclass
class Glyph:
    advance: int
    x_offset: int
    y_offset: int
    image: Image.Image


def main():
    parser = argparse.ArgumentParser(description="Converts a font, an image or a list of SVG icons to C++ data")
    parser.add_argument("--input", type=Path, required=True, help="a .ttf font, an image or a .json list of icons")
    parser.add_argument("--size", type=int, required=True, help="height in pixels")
    parser.add_argument("--bpp", type=int, default=2, help="bits per pixel, 1 or 2, images can also have 4 (default: 2)")
    parser.add_argument("--output", type=Path, required=True, help="folder of the new files")
    parser.add_argument("--glyphs", help="characters to take from the font (default: all of them)")
    parser.add_argument("--force", action="store_true", help="write the header even if it has not changed")
    parser.add_argument("--debug", action="store_true", help="also save a .bmp file that shows the characters of the font")
    arguments = parser.parse_args()

    if arguments.input.suffix.lower() == ".ttf":
        convert_font(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.glyphs,
                     arguments.force, arguments.debug)
    elif arguments.input.suffix.lower() == ".json":
        convert_icons(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.force, arguments.debug)
    else:
        convert_image(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.force)


def convert_font(path, size, bits_per_pixel, output, characters, force, debug):
    check_font(size, bits_per_pixel)

    renderer = GlyphRenderer(path, size)
    characters = characters or renderer.get_characters()
    check(characters, "the font has no character that the device can draw")

    glyphs = [renderer.render(character) for character in characters]
    save_font(path, size, bits_per_pixel, output, characters, glyphs, force, debug)


def convert_icons(path, size, bits_per_pixel, output, force, debug):
    check_font(size, bits_per_pixel)

    icons = json.loads(path.read_text(encoding="utf-8"))
    check(icons, "the list has no icon")

    for character in icons:
        check(character in DEVICE_CHARACTERS, f"'{character}' is not a character that the device can draw")
        check("file" in icons[character], f"'{character}' has no file")

    glyphs = [render_icon(path.parent, icon, size) for icon in icons.values()]
    save_font(path, size, bits_per_pixel, output, "".join(icons), glyphs, force, debug)


def check_font(size, bits_per_pixel):
    check(size in SIZES, f"size of a font must be {SIZES[0]} to {SIZES[-1]}")
    check(bits_per_pixel in BITS_PER_PIXEL, f"bpp of a font must be one of {BITS_PER_PIXEL}")


def save_font(path, size, bits_per_pixel, output, characters, glyphs, force, debug):
    pitch = count_elements(size, bits_per_pixel)  # LCDCanvas finds the rows from the height of the font
    max_width = 0
    lines = []

    for character, glyph in zip(characters, glyphs):
        width, height = glyph.image.size
        max_width = max(max_width, width)

        check(count_elements(width, bits_per_pixel) <= pitch, f"'{character}' is too wide for this size")

        elements = [pack_glyph_data(glyph)]
        for y in range(size):
            row = [to_level(glyph.image.getpixel((x, y)), bits_per_pixel) for x in range(width)] if y < height else []
            elements += pack_row(row, bits_per_pixel, pitch)

        lines.append(
            f"{format_elements(elements)} // [{ord(character)} '{character}'] Advance [{glyph.advance}] "
            f"Offset [{glyph.x_offset}, {glyph.y_offset}] Dimensions [{width}, {height}]")

    name = get_name(path, size, bits_per_pixel)
    escaped = characters.replace("\\", "\\\\").replace('"', '\\"')

    save_header(output, force, name, "Font", lines,
                f"{max_width}, {size}, {name}_DATA, 1, {bits_per_pixel}, true, \"{escaped}\"")

    if debug:
        save_preview(output / f"{name}.bmp", glyphs, bits_per_pixel)


def convert_image(path, size, bits_per_pixel, output, force):
    check(1 <= size <= MAX_BYTE, f"size of an image must be 1 to {MAX_BYTE}")
    check(bits_per_pixel in IMAGE_BITS_PER_PIXEL, f"bpp of an image must be one of {IMAGE_BITS_PER_PIXEL}")

    image = Image.open(path).convert("RGBA")
    if image.height != size:
        image = image.resize((max(1, image.width * size // image.height), size))

    check(image.width <= MAX_BYTE, f"the image is {image.width} pixels wide, at most {MAX_BYTE} is possible")

    pitch = count_elements(image.width, bits_per_pixel)
    lines = []

    for y in range(image.height):
        row = [to_image_value(image.getpixel((x, y)), bits_per_pixel) for x in range(image.width)]
        lines.append(format_elements(pack_row(row, bits_per_pixel, pitch)))

    name = get_name(path, size, bits_per_pixel)

    save_header(output, force, name, "Bitmap", lines,
                f"{image.width}, {image.height}, {name}_DATA, {bits_per_pixel}")


class GlyphRenderer:
    """The size is the distance from the top to the bottom of the font, but Pillow wants the em size."""

    def __init__(self, path, size):
        self._size = size
        self._metrics_font = ImageFont.truetype(path, METRICS_SIZE, layout_engine=ImageFont.Layout.BASIC)

        ascent, descent = self._metrics_font.getmetrics()
        self._scale = size / (ascent + descent)
        self._font = self._metrics_font.font_variant(size=METRICS_SIZE * self._scale * SMOOTHING)

    def get_characters(self):
        missing = self._draw(MISSING_CHARACTER)

        return "".join(character for character in DEVICE_CHARACTERS if self._draw(character) != missing)

    def _draw(self, character):
        return self._font.getlength(character), self._font.getbbox(character), bytes(self._font.getmask(character))

    def render(self, character):
        advance = int(self._metrics_font.getlength(character) * self._scale)

        # Relative to the start of the character on the baseline. It can have empty space around the shape
        left, top, right, bottom = self._font.getbbox(character, anchor="ls")
        shape = Image.new("L", (math.ceil(right - left), math.ceil(bottom - top)))
        ImageDraw.Draw(shape).text((-left, -top), character, fill=255, font=self._font, anchor="ls")

        box = shape.getbbox()
        if box is None:
            return Glyph(advance, 0, 0, Image.new("L", (0, 0)))

        return self._reduce(shape.crop(box), left + box[0], top + box[1], advance)

    def _reduce(self, shape, left, top, advance):
        """Averaging a big drawing keeps the real shape, a small one would be bent to fit the pixels."""
        x = math.floor(left / SMOOTHING)
        y = math.floor(top / SMOOTHING)
        width = math.ceil((left + shape.width) / SMOOTHING) - x
        height = math.ceil((top + shape.height) / SMOOTHING) - y

        aligned = Image.new("L", (width * SMOOTHING, height * SMOOTHING))
        aligned.paste(shape, (int(left - x * SMOOTHING), int(top - y * SMOOTHING)))
        image = aligned.reduce(SMOOTHING)

        return Glyph(advance, x, self._size + y, image.crop((0, 0, width, min(height, self._size))))


def render_icon(folder, icon, size):
    file = folder / icon["file"]
    drawing = read_drawing(file, icon.get("layer"))
    x, y, page_width, page_height = map(float, drawing.get("viewBox").split())

    height = icon.get("height", 1) * size
    width = height * page_width / page_height
    check(height > 0, f"{file.name}: height must be more than 0")

    # The page gets a bit bigger to fill whole pixels, the shape keeps its size
    pixel_width = math.ceil(width)
    pixel_height = math.ceil(height)
    scale = page_height / height
    drawing.set("viewBox", f"{x} {y} {pixel_width * scale} {pixel_height * scale}")

    # Drawn bigger and then averaged, like the glyphs
    drawing.set("width", str(pixel_width * SMOOTHING))
    drawing.set("height", str(pixel_height * SMOOTHING))

    data = resvg_py.svg_to_bytes(svg_string=ElementTree.tostring(drawing, encoding="unicode"), skip_system_fonts=True)
    page = Image.open(io.BytesIO(bytes(data))).convert("RGBA").getchannel("A").reduce(SMOOTHING)

    box = page.getbbox()
    check(box, f"{file.name}: layer {icon.get('layer')} is empty")

    image = page.crop(box)
    check(image.height <= size, f"{file.name}: the shape is taller than the size")

    return Glyph(min(pixel_width, MAX_BYTE), box[0], box[1], image)


def read_drawing(path, layer_name):
    """The drawing as a plain shape: only the given layer, no photo to draw over and nothing transparent."""
    drawing = ElementTree.parse(path).getroot()
    check(drawing.get("viewBox"), f"{path.name} has no viewBox")

    if layer_name is not None:
        layers = [element for element in drawing.findall(f"{SVG}g") if element.get(LAYER_NAME)]
        names = [layer.get(LAYER_NAME) for layer in layers]
        check(layer_name in names, f"{path.name} has no layer {layer_name}, only {names}")

        for layer in layers:
            if layer.get(LAYER_NAME) == layer_name:
                layer.set("style", "display:inline")  # The layer can be hidden in the editor
            else:
                drawing.remove(layer)

    for element in list(drawing.iter()):
        for photo in element.findall(f"{SVG}image"):
            element.remove(photo)

        element.attrib.pop("opacity", None)
        styles = element.get("style", "").split(";")
        element.set("style", ";".join(style for style in styles if style.split(":")[0].strip() != "opacity"))

    return drawing


def to_level(value, bits_per_pixel):
    if bits_per_pixel == 1:
        return int(value >= 128)

    return LEVELS[value // 85]


def to_brightness(value, bits_per_pixel):
    if bits_per_pixel == 1:
        return to_level(value, 1) * 255

    return value // 85 * 85


def to_image_value(pixel, bits_per_pixel):
    red, _, _, alpha = pixel

    if bits_per_pixel == 4:
        return to_level(alpha, 2) | (to_level(red, 2) << 2)

    return to_level(alpha, bits_per_pixel)


def count_elements(pixel_count, bits_per_pixel):
    return max(1, math.ceil(pixel_count * bits_per_pixel / ELEMENT_BITS))


def pack_glyph_data(glyph):
    values = (glyph.advance, glyph.x_offset, glyph.y_offset, glyph.image.width, glyph.image.height)

    return sum((value & 0xFF) << (index * 8) for index, value in enumerate(values))


def pack_row(values, bits_per_pixel, pitch):
    """The first pixel is in the lowest bits of the first element."""
    row = sum(value << (index * bits_per_pixel) for index, value in enumerate(values))

    return [(row >> (index * ELEMENT_BITS)) & (2 ** ELEMENT_BITS - 1) for index in range(pitch)]


def get_name(path, size, bits_per_pixel):
    """The name of both the file and the C++ variable."""
    name = path.stem.replace(" ", "").replace("-", "_")
    check(name.isidentifier(), f"{path.name}: C++ can't have a variable with this name")

    return f"{name}_{size}_{bits_per_pixel}BPP"


def format_elements(elements):
    return "\t" + " ".join(f"0x{element:016X}," for element in elements)


def save_header(folder, force, name, type_name, lines, values):
    guard = f"{name.upper()}_H"
    path = folder / f"{name}.h"

    # The data is inline, so the program has one copy of it no matter how many files include the header
    code = "\n".join([
        "#pragma once",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        f"#include <DaisySeedFramework/{type_name}.h>",
        "",
        f"inline const uint{ELEMENT_BITS}_t {name}_DATA[] = {{",
        *lines,
        "};",
        "",
        f"static const {type_name} {name} = {{ {values} }};",
        "",
        "#endif",
        ""])

    if not force and path.exists() and path.read_text(encoding="utf-8", errors="replace") == code:
        print(f"Not changed {path}")
        return

    folder.mkdir(parents=True, exist_ok=True)
    path.write_text(code, encoding="utf-8")
    print(f"Saved {path}")


def save_preview(path, glyphs, bits_per_pixel):
    """Shows the pixels as the device draws them.

    The pink box is around the shape of a character. The yellow one is as wide as its advance, so the next
    character starts at the end of it. Both lines are outside of the area that they show.
    """
    shapes = [glyph for glyph in glyphs if glyph.image.width]  # Space has no shape
    left = min([0] + [glyph.x_offset for glyph in shapes])
    right = max([glyph.advance for glyph in glyphs] + [glyph.x_offset + glyph.image.width for glyph in shapes])
    top = min((glyph.y_offset for glyph in shapes), default=0)
    bottom = max((glyph.y_offset + glyph.image.height for glyph in shapes), default=PREVIEW_SPACING)

    # One pixel for each line. The yellow box is taller, so its top and bottom are never under the pink one
    cell_width = right - left + 2 + PREVIEW_SPACING
    cell_height = bottom - top + 4 + PREVIEW_SPACING
    column_count = min(PREVIEW_COLUMN_COUNT, len(glyphs))
    row_count = math.ceil(len(glyphs) / column_count)

    preview = Image.new("RGB", (
        column_count * cell_width + PREVIEW_SPACING,
        row_count * cell_height + PREVIEW_SPACING))
    draw = ImageDraw.Draw(preview)

    for index, glyph in enumerate(glyphs):
        row, column = divmod(index, column_count)
        x = PREVIEW_SPACING + column * cell_width + 1 - left
        y = PREVIEW_SPACING + row * cell_height + 2 - top

        draw.rectangle((x - 1, y + top - 2, x + glyph.advance, y + bottom + 1), outline=ADVANCE_COLOR)

        if not glyph.image.width:
            continue

        x += glyph.x_offset
        y += glyph.y_offset
        width, height = glyph.image.size
        shape = glyph.image.point(lambda value: to_brightness(value, bits_per_pixel))

        # A shape can be wider than the advance, only its own pixels hide the yellow line
        preview.paste(shape, (x, y), shape.point(lambda value: 255 if value else 0))
        draw.rectangle((x - 1, y - 1, x + width, y + height), outline=SHAPE_COLOR)

    preview.save(path)
    print(f"Saved {path}")


def check(condition, message):
    if not condition:
        raise ValueError(message)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as error:
        raise SystemExit(f"Error: {error}")
