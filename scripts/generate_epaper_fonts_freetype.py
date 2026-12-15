#!/usr/bin/env python3
"""Générateur de polices bitmap e-Paper multiplateforme (Windows, Linux, macOS).

Équivalent de generate_epaper_fonts.py (réservé à macOS, CoreText), mais basé sur
FreeType. Il couvre en plus les caractères accentués : les glyphes sont rangés selon
l'encodage Windows-1252 (codes 32 à 255), ce qui inclut tout le français
(é è ê ë à â î ï ô ù û ü ç œ æ « » € ’ “ ” … et leurs majuscules).

Le firmware décode le texte UTF-8 et le convertit vers ces positions au moment de
l'affichage (voir components/epaper_ui/bitmap_font.cpp).

Installation :  pip install freetype-py

Utilisation (même syntaxe que le script d'origine, plus un suffixe facultatif) :
    python scripts/generate_epaper_fonts_freetype.py \
        --output components/epaper_ui/generated_epaper_fonts.cpp \
        fonts/Inter_18pt-SemiBold.ttf:kInter22SemiBold:22 \
        fonts/Inter_28pt-Black.ttf:kInter165Black:165:ascii

Le suffixe « :ascii » limite une police aux codes 32 à 126 (pour économiser la
mémoire flash sur les très grandes tailles, qui n'affichent que des chiffres).
"""

from __future__ import annotations

import math
import sys
from dataclasses import dataclass
from pathlib import Path

try:
    import freetype
except ImportError:  # pragma: no cover
    raise SystemExit("freetype-py est requis : pip install freetype-py")


kFirstChar = 32
kAsciiLast = 126
kExtendedLast = 255


@dataclass(frozen=True)
class FontSpec:
    path: str
    symbol: str
    size: float
    ascii_only: bool


@dataclass(frozen=True)
class GlyphRecord:
    width: int
    height: int
    bearing_x: int
    bearing_y: int
    advance: int
    bitmap: list[int]


class FontGenError(RuntimeError):
    pass


def parse_args(argv: list[str]) -> tuple[Path, list[FontSpec]]:
    if len(argv) < 4 or argv[1] != "--output":
        raise FontGenError(
            "usage: generate_epaper_fonts_freetype.py --output <file> "
            "<font-path:symbol:size[:ascii]>..."
        )

    output_path = Path(argv[2])
    specs: list[FontSpec] = []
    for raw in argv[3:]:
        # Le chemin peut contenir « C: » sous Windows : on découpe par la droite.
        ascii_only = False
        if raw.endswith(":ascii"):
            ascii_only = True
            raw = raw[: -len(":ascii")]
        parts = raw.rsplit(":", 2)
        if len(parts) != 3:
            raise FontGenError(f"invalid font spec: {raw}")
        try:
            size = float(parts[2])
        except ValueError as exc:
            raise FontGenError(f"invalid font size in spec: {raw}") from exc
        specs.append(FontSpec(path=parts[0], symbol=parts[1], size=size, ascii_only=ascii_only))

    return output_path, specs


def code_to_unicode(code: int) -> str | None:
    """Caractère Unicode rangé à la position `code` (encodage Windows-1252)."""
    if code < 128:
        return chr(code)
    try:
        return bytes([code]).decode("cp1252")
    except UnicodeDecodeError:
        return None  # positions non attribuées : 0x81, 0x8D, 0x8F, 0x90, 0x9D


def load_face(spec: FontSpec) -> freetype.Face:
    try:
        face = freetype.Face(spec.path)
    except freetype.FT_Exception as exc:
        raise FontGenError(f"unable to load font: {spec.path}") from exc
    # Taille en points à 72 ppp : 1 point = 1 pixel, comme CoreText.
    face.set_char_size(int(round(spec.size * 64)), 0, 72, 72)
    return face


def font_metrics(face: freetype.Face, size: float) -> tuple[int, int, int]:
    scale = size / face.units_per_EM
    ascent = face.ascender * scale
    descent = -face.descender * scale
    leading = max(0.0, (face.height - face.ascender + face.descender) * scale)
    return max(1, math.ceil(ascent)), max(0, math.ceil(descent)), max(0, math.ceil(leading))


def render_glyph(face: freetype.Face, size: float, character: str | None) -> GlyphRecord:
    if character is None or face.get_char_index(character) == 0:
        character = "?"
        if face.get_char_index(character) == 0:
            raise FontGenError("font is missing fallback glyph '?'")

    face.load_char(character, freetype.FT_LOAD_NO_HINTING | freetype.FT_LOAD_RENDER)
    slot = face.glyph
    bitmap = slot.bitmap
    # Avance exacte (non arrondie par l'hinting), arrondie au pixel supérieur
    # comme le faisait le générateur CoreText.
    advance = max(1, math.ceil(slot.linearHoriAdvance / 65536.0 - 1e-6))

    width = bitmap.width
    height = bitmap.rows
    pitch = bitmap.pitch
    buffer = bitmap.buffer  # copie complète à chaque accès : on ne la lit qu'une fois
    pixels = []
    for row in range(height):
        start = row * pitch
        pixels.extend(value >= 128 for value in buffer[start : start + width])

    if width == 0 or height == 0 or not any(pixels):
        return GlyphRecord(0, 0, slot.bitmap_left, slot.bitmap_top, advance, [])

    packed: list[int] = []
    current_byte = 0
    bit_index = 0
    for on in pixels:
        if on:
            current_byte |= 0x80 >> bit_index
        bit_index += 1
        if bit_index == 8:
            packed.append(current_byte)
            current_byte = 0
            bit_index = 0
    if bit_index:
        packed.append(current_byte)

    return GlyphRecord(width, height, slot.bitmap_left, slot.bitmap_top, advance, packed)


def emit_byte_array(values: list[int], indent: str) -> str:
    lines: list[str] = []
    line = indent
    for index, value in enumerate(values):
        entry = f"0x{value:02X}"
        if index == 0:
            line += entry
        elif len(line) + len(entry) + 2 > 100:
            lines.append(line + ",")
            line = indent + entry
        else:
            line += ", " + entry
    lines.append(line)
    return "\n".join(lines)


def generate_source(specs: list[FontSpec]) -> str:
    out = [
        "// Fichier généré par scripts/generate_epaper_fonts_freetype.py : ne pas modifier à la main.",
        "// Glyphes rangés selon l'encodage Windows-1252 (voir bitmap_font.cpp).",
        '#include "epaper_ui/generated_epaper_fonts.h"',
        "",
        "namespace epaper_fonts {",
        "",
    ]

    for spec in specs:
        face = load_face(spec)
        ascent, descent, leading = font_metrics(face, spec.size)
        line_height = max(1, ascent + descent + leading)
        last_char = kAsciiLast if spec.ascii_only else kExtendedLast

        all_bitmap_bytes: list[int] = []
        glyph_lines: list[str] = []
        for code in range(kFirstChar, last_char + 1):
            glyph = render_glyph(face, spec.size, code_to_unicode(code))
            offset = len(all_bitmap_bytes)
            all_bitmap_bytes.extend(glyph.bitmap)
            glyph_lines.append(
                "    { %5u, %4u, %3u, %3u, %4d, %4d, %3u },"
                % (
                    offset,
                    len(glyph.bitmap),
                    glyph.width,
                    glyph.height,
                    glyph.bearing_x,
                    glyph.bearing_y,
                    glyph.advance,
                )
            )

        out.extend(
            [
                "namespace {",
                f"const epaper_font::GlyphBitmap {spec.symbol}_glyphs[] = {{",
                *glyph_lines,
                "};",
                "",
                f"const uint8_t {spec.symbol}_bitmaps[] = {{",
            ]
        )
        if all_bitmap_bytes:
            out.append(emit_byte_array(all_bitmap_bytes, indent="    "))
        out.extend(
            [
                "};",
                "}  // namespace",
                "",
                f"const epaper_font::BitmapFont {spec.symbol} = {{",
                f'    "{spec.symbol}",',
                f"    {kFirstChar},",
                f"    {last_char},",
                f"    {line_height},",
                f"    {ascent},",
                f"    {spec.symbol}_glyphs,",
                f"    {spec.symbol}_bitmaps,",
                "};",
                "",
            ]
        )

    out.append("}  // namespace epaper_fonts")
    out.append("")
    return "\n".join(out)


def main(argv: list[str]) -> int:
    try:
        output_path, specs = parse_args(argv)
        source = generate_source(specs)
        output_path.write_text(source, encoding="utf-8", newline="\n")
        return 0
    except FontGenError as exc:
        sys.stderr.write(f"font generation failed: {exc}\n")
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
