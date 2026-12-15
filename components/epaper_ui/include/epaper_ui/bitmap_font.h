#ifndef BITMAP_FONT_H
#define BITMAP_FONT_H

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace epaper_font {

struct GlyphBitmap {
    uint32_t bitmap_offset;
    uint16_t bitmap_byte_count;
    uint8_t width;
    uint8_t height;
    int16_t bearing_x;
    int16_t bearing_y;
    uint8_t advance;
};

struct BitmapFont {
    const char* name;
    uint8_t first_char;
    uint8_t last_char;
    uint8_t line_height;
    uint8_t ascent;
    const GlyphBitmap* glyphs;
    const uint8_t* bitmaps;
};

// Le texte est en UTF-8. Les glyphes des polices sont rangés selon l'encodage
// Windows-1252 (codes 32 à 255), ce qui couvre les accents français.

// Décode le caractère UTF-8 qui commence à `*index`, avance `*index` jusqu'au
// caractère suivant et renvoie sa position dans les polices (0 = à ignorer).
uint8_t NextGlyphCode(std::string_view text, size_t* index);

// Recule `index` jusqu'au début du caractère UTF-8 qui le contient, pour ne
// jamais couper un texte au milieu d'une lettre accentuée.
size_t PreviousCharBoundary(std::string_view text, size_t index);

const GlyphBitmap* FindGlyph(const BitmapFont& font, uint8_t code);
int MeasureText(const BitmapFont& font, std::string_view text, int tracking = 0);

}  // namespace epaper_font

#endif  // BITMAP_FONT_H
