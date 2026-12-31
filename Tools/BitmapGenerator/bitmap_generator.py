"""Converts a font, an image or a list of SVG icons to the C++ header that LCDCanvas draws.

    python bitmap_generator.py --input C:/Windows/Fonts/calibrib.ttf --size 64 --bpp 2 --output Output --glyphs "Some Characters 2 Export"
    python bitmap_generator.py --input Image.png --size 48 --bpp 2 --output Output
    python bitmap_generator.py --input Icons.json --size 48 --bpp 2 --output Output
    python bitmap_generator.py --input Icons.json --size 48 --bpp 2 --output Output --type bitmap

This makes calibrib_64_2BPP.h in the output folder. The header is not written again if nothing has
changed in it, unless --force is given. With --debug there is also a .bmp file, to check the result by eye.

A list of icons becomes a font, the .json file has the character of each icon:

    {
        "override_name": "Icons",
        "characters": [
            { "file": "Pedal.svg", "character": "a", "layers": ["Background"] },
            { "file": "Pedal.svg", "character": "b", "layers": ["Main"] },
            { "file": "Record.svg", "character": "c", "scale": 0.5 }
        ]
    }

With --type bitmap each icon becomes a bitmap instead, all of them in one header:

    {
        "override_name": "Icons",
        "bitmaps": [
            { "file": "Pedal.svg", "layers": ["Background", "Main"] },
            { "file": "Record.svg", "override_name": "Rec", "scale": 0.5 }
        ]
    }

The header has the name of the .json file and a bitmap has the name of its .svg file, "override_name" gives them
another one. The size and the bpp are added to it: Icons_48_2BPP.h, Pedal_48_2BPP and Rec_48_2BPP. Two bitmaps
can't have the same name.

At its end the header has an array of all the bitmaps, an enum class with their names, and a function that gives
the bitmap of an enum value: Get_Icons_48_2BPP(Icons_48_2BPP::Pedal).

The files are next to the .json file. "layers" are the layers to take, from back to front, and without them the
whole drawing is used, also its hidden layers. "scale" is for the page of the drawing, with 1 it is as tall as the
size, and without it the scale is 1.

A bitmap keeps each of its "layers" as a separate shape, so each can be drawn with its own color. Anything else is
one shape. The colors of the drawing don't matter, only the shapes are taken.

With --create-defaults it only makes an example of each kind of .json file, next to this script.

The libraries that it needs are in requirements.txt
"""

import argparse
import io
import json
import math
import sys
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass
from pathlib import Path

import resvg_py
from PIL import Image, ImageDraw, ImageFont

ELEMENT_BITS = 64  # Font::DataType and Bitmap::DataType are uint64_t
MAX_BYTE = 255

SIZES = range(8, 65)
BITS_PER_PIXEL = (1, 2)

SMOOTHING = 16  # Glyphs are drawn this many times bigger and then averaged
METRICS_SIZE = 2048

DEVICE_CHARACTERS = [chr(code) for code in range(32, 127)]  # The strings of the device are ASCII
MISSING_CHARACTER = "\uFFFF"  # Never in a font, so it is drawn as the missing character sign

# How LCDCanvas reads the 2 bits of a pixel, from empty to full
LEVELS = (0b00, 0b10, 0b11, 0b01)

SVG = "{http://www.w3.org/2000/svg}"
LAYER_NAME = "{http://www.inkscape.org/namespaces/inkscape}label"

# Every way to write an icon, for --create-defaults
EXAMPLES = {
    "FontExample.json": """{
	"override_name": "Icons",
	"characters": [
		{ "file": "Pedal.svg", "character": "a", "layers": ["Background"] },
		{ "file": "Pedal.svg", "character": "b", "layers": ["Main"] },
		{ "file": "Amp.svg", "character": "c", "layers": ["Background", "Main"] },
		{ "file": "Record.svg", "character": "d" },
		{ "file": "Play.svg", "character": "e", "scale": 0.5 }
	]
}
""",
    "BitmapExample.json": """{
	"override_name": "Icons",
	"bitmaps": [
		{ "file": "Pedal.svg", "layers": ["Background", "Main"] },
		{ "file": "Pedal.svg", "override_name": "PedalOutline", "layers": ["Main"] },
		{ "file": "Record.svg" },
		{ "file": "Play.svg", "scale": 0.5 }
	]
}
"""}

PREVIEW_COLUMN_COUNT = 16
PREVIEW_SPACING = 2  # Between two boxes
BACK_BRIGHTNESS = 100  # Of the layer at the back, the one at the front has 255
SHAPE_COLOR = (255, 105, 180)
ADVANCE_COLOR = (255, 255, 0)


@dataclass
class Glyph:
    advance: int
    x_offset: int
    y_offset: int
    image: Image.Image


def main():
    needed = "--create-defaults" not in sys.argv

    parser = argparse.ArgumentParser(description="Converts a font, an image or a list of SVG icons to C++ data")
    parser.add_argument("--input", type=Path, required=needed, help="a .ttf font, an image or a .json list of icons")
    parser.add_argument("--size", type=int, required=needed, help="height in pixels")
    parser.add_argument("--bpp", type=int, default=2, help="bits per pixel of each layer, 1 or 2 (default: 2)")
    parser.add_argument("--output", type=Path, required=needed, help="folder of the new files")
    parser.add_argument("--type", choices=("font", "bitmap"), default="font", help="what a list of icons becomes (default: font)")
    parser.add_argument("--glyphs", help="characters to take from the font (default: all of them)")
    parser.add_argument("--force", action="store_true", help="write the files even if they are already there")
    parser.add_argument("--debug", action="store_true", help="also save a .bmp file that shows the result")
    parser.add_argument("--create-defaults", action="store_true", help="only make an example of each kind of .json file")
    arguments = parser.parse_args()

    if arguments.create_defaults:
        create_examples(arguments.force)
        return

    if arguments.input.suffix.lower() == ".ttf":
        convert_font(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.glyphs,
                     arguments.force, arguments.debug)
    elif arguments.input.suffix.lower() == ".json" and arguments.type == "bitmap":
        convert_icons_to_bitmaps(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.force,
                                 arguments.debug)
    elif arguments.input.suffix.lower() == ".json":
        convert_icons_to_font(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.force,
                              arguments.debug)
    else:
        convert_image(arguments.input, arguments.size, arguments.bpp, arguments.output, arguments.force,
                      arguments.debug)


def create_examples(force):
    for name, text in EXAMPLES.items():
        path = Path(__file__).resolve().parent / name

        if path.exists() and not force:
            print(f"Already there {path}")
            continue

        path.write_text(text, encoding="utf-8")
        print(f"Saved {path}")


def convert_font(path, size, bits_per_pixel, output, characters, force, debug):
    check_font(size, bits_per_pixel)

    renderer = GlyphRenderer(path, size)
    characters = characters or renderer.get_characters()
    check(characters, "the font has no character that the device can draw")

    glyphs = [renderer.render(character) for character in characters]
    save_font(path.stem, size, bits_per_pixel, output, characters, glyphs, force, debug)


def convert_icons_to_font(path, size, bits_per_pixel, output, force, debug):
    check_font(size, bits_per_pixel)

    font_name, icons = read_icons(path, "characters")
    characters = [icon.get("character") for icon in icons]
    glyphs = []

    for icon, character in zip(icons, characters):
        check(character in DEVICE_CHARACTERS, f"{icon['file']}: \"character\" must be one that the device can draw")
        check(characters.count(character) == 1, f"more than one icon has the character '{character}'")

        page = render_icon(path.parent, icon, size, icon.get("layers", []))
        box = page.getbbox()
        image = page.crop(box)
        check(image.height <= size, f"{icon['file']}: the shape is taller than the size")

        glyphs.append(Glyph(min(page.width, MAX_BYTE), box[0], box[1], image))

    save_font(font_name, size, bits_per_pixel, output, "".join(characters), glyphs, force, debug)


def convert_icons_to_bitmaps(path, size, bits_per_pixel, output, force, debug):
    check_image(size, bits_per_pixel)

    list_name, icons = read_icons(path, "bitmaps")
    header_name = get_name(list_name, size, bits_per_pixel)
    names = [icon.get("override_name", Path(icon["file"]).stem) for icon in icons]
    bitmaps = {}
    previews = []

    for icon, icon_name in zip(icons, names):
        name = get_name(icon_name, size, bits_per_pixel)
        check(name not in bitmaps, f"more than one bitmap has the name {icon_name}, give one of them an override_name")

        # Without "layers" there is only one shape
        shapes = [[layer] for layer in icon["layers"]] if "layers" in icon else [[]]
        pages = [render_icon(path.parent, icon, size, layer_names) for layer_names in shapes]

        # The layers keep their places on each other, so all of them have the same area
        boxes = [page.getbbox() for page in pages]
        left, top = min(box[0] for box in boxes), min(box[1] for box in boxes)
        right, bottom = max(box[2] for box in boxes), max(box[3] for box in boxes)
        layers = [page.crop((left, top, right, bottom)) for page in pages]

        bitmaps[name] = pack_bitmap(name, layers, bits_per_pixel)
        previews.append(layers)

    check(header_name not in bitmaps, f"{list_name} can't be the name of both the list and one of its bitmaps")

    save_header(output, force, header_name, "Bitmap", bitmaps, [get_identifier(name) for name in names])

    if debug:
        save_bitmap_preview(output / f"{header_name}.bmp", previews, bits_per_pixel)


def read_icons(path, key):
    """The name for the C++ code and the icons."""
    content = json.loads(path.read_text(encoding="utf-8"))
    check(isinstance(content, dict) and key in content, f"{path.name} has no \"{key}\"")

    icons = content[key]
    check(isinstance(icons, list), f"\"{key}\" of {path.name} must be in [ ]")
    check(icons, "the list has no icon")

    for icon in icons:
        check("file" in icon, f"{icon} has no file")
        check(icon.get("layers", True), f"{icon['file']}: layers is empty")

    return content.get("override_name", path.stem), icons


def check_font(size, bits_per_pixel):
    check(size in SIZES, f"size of a font must be {SIZES[0]} to {SIZES[-1]}")
    check(bits_per_pixel in BITS_PER_PIXEL, f"bpp of a font must be one of {BITS_PER_PIXEL}")


def save_font(font_name, size, bits_per_pixel, output, characters, glyphs, force, debug):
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

    name = get_name(font_name, size, bits_per_pixel)
    escaped = characters.replace("\\", "\\\\").replace('"', '\\"')

    save_header(output, force, name, "Font", {name: (
        lines, f"{max_width}, {size}, {name}_DATA, 1, {bits_per_pixel}, true, \"{escaped}\"")})

    if debug:
        save_preview(output / f"{name}.bmp", glyphs, bits_per_pixel)


def convert_image(path, size, bits_per_pixel, output, force, debug):
    check_image(size, bits_per_pixel)

    image = Image.open(path).convert("RGBA")
    if image.height != size:
        image = image.resize((max(1, image.width * size // image.height), size))

    layers = [image.getchannel("A")]
    name = get_name(path.stem, size, bits_per_pixel)
    save_header(output, force, name, "Bitmap", {name: pack_bitmap(name, layers, bits_per_pixel)})

    if debug:
        save_bitmap_preview(output / f"{name}.bmp", [layers], bits_per_pixel)


def check_image(size, bits_per_pixel):
    check(1 <= size <= MAX_BYTE, f"size of an image must be 1 to {MAX_BYTE}")
    check(bits_per_pixel in BITS_PER_PIXEL, f"bpp of a bitmap must be one of {BITS_PER_PIXEL}, it is for each layer")


def pack_bitmap(name, layers, bits_per_pixel):
    width, height = layers[0].size
    check(max(width, height) <= MAX_BYTE, f"{name} is {width}x{height} pixels, at most {MAX_BYTE} is possible")

    pitch = count_elements(width, bits_per_pixel)
    lines = []

    for layer in layers:
        for y in range(height):
            row = [to_level(layer.getpixel((x, y)), bits_per_pixel) for x in range(width)]
            lines.append(format_elements(pack_row(row, bits_per_pixel, pitch)))

    return lines, f"{width}, {height}, {name}_DATA, {len(layers)}, {bits_per_pixel}"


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


def render_icon(folder, icon, size, layer_names):
    """The shape of the given layers together, on the page of the drawing. No names are for the whole drawing."""
    file = folder / icon["file"]
    drawing = read_drawing(file, layer_names)
    x, y, page_width, page_height = map(float, drawing.get("viewBox").split())

    height = icon.get("scale", 1) * size
    width = height * page_width / page_height
    check(height > 0, f"{file.name}: scale must be more than 0")

    # The page gets a bit bigger to fill whole pixels, the shape keeps its size
    pixel_width = math.ceil(width)
    pixel_height = math.ceil(height)
    unit = page_height / height  # Of the drawing, for each pixel
    drawing.set("viewBox", f"{x} {y} {pixel_width * unit} {pixel_height * unit}")

    # Drawn bigger and then averaged, like the glyphs
    drawing.set("width", str(pixel_width * SMOOTHING))
    drawing.set("height", str(pixel_height * SMOOTHING))

    data = resvg_py.svg_to_bytes(svg_string=ElementTree.tostring(drawing, encoding="unicode"), skip_system_fonts=True)
    page = Image.open(io.BytesIO(bytes(data))).convert("RGBA").getchannel("A").reduce(SMOOTHING)
    check(page.getbbox(), f"{file.name}: {layer_names or 'the drawing'} is empty")

    return page


def read_drawing(path, layer_names):
    """Only the given layers, or all of them. There is no photo to draw over and nothing transparent."""
    drawing = ElementTree.parse(path).getroot()
    check(drawing.get("viewBox"), f"{path.name} has no viewBox")

    for element in list(drawing.iter()):
        for photo in element.findall(f"{SVG}image"):
            element.remove(photo)

        element.attrib.pop("opacity", None)
        set_styles(element, {name: value for name, value in get_styles(element).items() if name != "opacity"})

    layers = {element.get(LAYER_NAME): element for element in drawing.findall(f"{SVG}g") if element.get(LAYER_NAME)}
    for layer in layers.values():
        layer.attrib.pop("display", None)
        set_styles(layer, {**get_styles(layer), "display": "inline"})  # The layer can be hidden in the editor

    if layer_names:
        for layer in layers.values():
            drawing.remove(layer)

        for name in layer_names:
            check(name in layers, f"{path.name} has no layer {name}, only {list(layers)}")

            drawing.append(layers[name])

    return drawing


def get_styles(element):
    pairs = [style.split(":", 1) for style in element.get("style", "").split(";") if ":" in style]

    return {name.strip(): value.strip() for name, value in pairs}


def set_styles(element, styles):
    element.set("style", ";".join(f"{name}:{value}" for name, value in styles.items()))


def to_level(value, bits_per_pixel):
    if bits_per_pixel == 1:
        return int(value >= 128)

    return LEVELS[value // 85]


def to_brightness(value, bits_per_pixel):
    if bits_per_pixel == 1:
        return to_level(value, 1) * 255

    return value // 85 * 85


def count_elements(pixel_count, bits_per_pixel):
    return max(1, math.ceil(pixel_count * bits_per_pixel / ELEMENT_BITS))


def pack_glyph_data(glyph):
    values = (glyph.advance, glyph.x_offset, glyph.y_offset, glyph.image.width, glyph.image.height)

    return sum((value & 0xFF) << (index * 8) for index, value in enumerate(values))


def pack_row(values, bits_per_pixel, pitch):
    """The first pixel is in the lowest bits of the first element."""
    row = sum(value << (index * bits_per_pixel) for index, value in enumerate(values))

    return [(row >> (index * ELEMENT_BITS)) & (2 ** ELEMENT_BITS - 1) for index in range(pitch)]


def get_name(name, size, bits_per_pixel):
    """The name of both the file and the C++ variable."""
    return f"{get_identifier(name)}_{size}_{bits_per_pixel}BPP"


def get_identifier(name):
    identifier = name.replace(" ", "").replace("-", "_")
    check(identifier.isidentifier(), f"{name}: C++ can't have a variable with this name")

    return identifier


def format_elements(elements):
    return "\t" + " ".join(f"0x{element:016X}," for element in elements)


def save_header(folder, force, file_name, type_name, variables, enum_values=()):
    """The variables are the lines of the data and the values of the C++ struct, by the name of the variable."""
    guard = f"{file_name.upper()}_H"
    path = folder / f"{file_name}.h"

    code = [
        "#pragma once",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        f"#include <DaisySeedFramework/{type_name}.h>",
        ""]

    # The array can copy the variables at compile time only if they are constexpr
    constant = "constexpr" if enum_values else "const"

    # The data is inline, so the program has one copy of it no matter how many files include the header
    for name, (lines, values) in variables.items():
        code += [
            f"inline const uint{ELEMENT_BITS}_t {name}_DATA[] = {{",
            *lines,
            "};",
            "",
            f"static {constant} {type_name} {name} = {{ {values} }};",
            ""]

    if enum_values:
        code += [
            f"inline constexpr {type_name} All_{file_name}[] = {{",
            ",\n".join(f"\t{name}" for name in variables),
            "};",
            "",
            f"enum class {file_name} : uint8_t",
            "{",
            ",\n".join(f"\t{value}" for value in enum_values),
            "};",
            "",
            f"inline const {type_name}& Get_{file_name}({file_name} Value)",
            "{",
            f"\treturn All_{file_name}[(uint8_t)Value];",
            "}",
            ""]

    code = "\n".join([*code, "#endif", ""])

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


def save_bitmap_preview(path, bitmaps, bits_per_pixel):
    """Shows the pixels as the device draws them, from gray for the layer at the back to white at the front.

    The pink box is around the area of a bitmap, its line is outside of it.
    """
    cell_width = max(layers[0].width for layers in bitmaps) + 2 + PREVIEW_SPACING
    cell_height = max(layers[0].height for layers in bitmaps) + 2 + PREVIEW_SPACING
    column_count = min(PREVIEW_COLUMN_COUNT, len(bitmaps))
    row_count = math.ceil(len(bitmaps) / column_count)

    preview = Image.new("RGB", (
        column_count * cell_width + PREVIEW_SPACING,
        row_count * cell_height + PREVIEW_SPACING))
    draw = ImageDraw.Draw(preview)

    for index, layers in enumerate(bitmaps):
        row, column = divmod(index, column_count)
        x = PREVIEW_SPACING + column * cell_width + 1
        y = PREVIEW_SPACING + row * cell_height + 1

        for layer_index, layer in enumerate(layers):
            front = layer_index / (len(layers) - 1) if len(layers) > 1 else 1
            brightness = round(BACK_BRIGHTNESS + (255 - BACK_BRIGHTNESS) * front)
            shape = layer.point(lambda value: to_brightness(value, bits_per_pixel))
            preview.paste((brightness,) * 3, (x, y, x + layer.width, y + layer.height), shape)

        draw.rectangle((x - 1, y - 1, x + layers[0].width, y + layers[0].height), outline=SHAPE_COLOR)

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
