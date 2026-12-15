#include "epaper_ui/bitmap_font.h"

#include <algorithm>

namespace epaper_font {

namespace {

constexpr uint8_t kFallbackCode = '?';

// Positions 0x80 à 0x9F de Windows-1252 (guillemets typographiques, œ, €, …).
struct Cp1252Extra {
    uint16_t codepoint;
    uint8_t code;
};

constexpr Cp1252Extra kCp1252Extras[] = {
    {0x20AC, 0x80},  // €
    {0x201A, 0x82},  // ‚
    {0x0192, 0x83},  // ƒ
    {0x201E, 0x84},  // „
    {0x2026, 0x85},  // …
    {0x2020, 0x86},  // †
    {0x2021, 0x87},  // ‡
    {0x02C6, 0x88},  // ˆ
    {0x2030, 0x89},  // ‰
    {0x0160, 0x8A},  // Š
    {0x2039, 0x8B},  // ‹
    {0x0152, 0x8C},  // Œ
    {0x017D, 0x8E},  // Ž
    {0x2018, 0x91},  // ‘
    {0x2019, 0x92},  // ’
    {0x201C, 0x93},  // “
    {0x201D, 0x94},  // ”
    {0x2022, 0x95},  // •
    {0x2013, 0x96},  // –
    {0x2014, 0x97},  // —
    {0x02DC, 0x98},  // ˜
    {0x2122, 0x99},  // ™
    {0x0161, 0x9A},  // š
    {0x203A, 0x9B},  // ›
    {0x0153, 0x9C},  // œ
    {0x017E, 0x9E},  // ž
    {0x0178, 0x9F},  // Ÿ
};

// Convertit un point de code Unicode vers sa position dans les polices
// (Windows-1252). Renvoie 0 pour un caractère à ignorer.
uint8_t CodepointToGlyphCode(uint32_t codepoint) {
    if (codepoint >= 32 && codepoint <= 126) {
        return static_cast<uint8_t>(codepoint);
    }
    if (codepoint >= 0xA0 && codepoint <= 0xFF) {
        return static_cast<uint8_t>(codepoint);
    }
    for (const Cp1252Extra& extra : kCp1252Extras) {
        if (extra.codepoint == codepoint) {
            return extra.code;
        }
    }
    switch (codepoint) {
        case 0x202F:  // espace fine insécable
        case 0x2009:  // espace fine
        case 0x2007:  // espace tabulaire
            return 0xA0;
        case 0x2010:  // trait d'union
        case 0x2011:  // trait d'union insécable
        case 0x2212:  // signe moins
            return '-';
        case 0x200B:  // espace sans chasse
        case 0xFE0F:  // sélecteur de variante (émojis)
        case 0x200D:  // liant sans chasse
            return 0;
        default:
            break;
    }
    if (codepoint < 32 || codepoint == 0x7F || (codepoint >= 0x80 && codepoint < 0xA0)) {
        return 0;  // caractères de contrôle
    }
    return kFallbackCode;
}

}  // namespace

uint8_t NextGlyphCode(std::string_view text, size_t* index) {
    const size_t start = *index;
    const unsigned char lead = static_cast<unsigned char>(text[start]);

    if (lead < 0x80) {
        *index = start + 1;
        return CodepointToGlyphCode(lead);
    }

    size_t length = 0;
    uint32_t codepoint = 0;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        codepoint = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        codepoint = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        codepoint = lead & 0x07;
    } else {
        // Octet de continuation isolé (texte coupé au milieu d'une lettre) : ignoré.
        *index = start + 1;
        return 0;
    }

    if (start + length > text.size()) {
        // Séquence tronquée en fin de texte : ignorée.
        *index = text.size();
        return 0;
    }
    for (size_t offset = 1; offset < length; ++offset) {
        const unsigned char next = static_cast<unsigned char>(text[start + offset]);
        if ((next & 0xC0) != 0x80) {
            *index = start + offset;
            return 0;
        }
        codepoint = (codepoint << 6) | (next & 0x3F);
    }

    *index = start + length;
    return CodepointToGlyphCode(codepoint);
}

size_t PreviousCharBoundary(std::string_view text, size_t index) {
    index = std::min(index, text.size());
    while (index > 0 && index < text.size() &&
           (static_cast<unsigned char>(text[index]) & 0xC0) == 0x80) {
        --index;
    }
    return index;
}

const GlyphBitmap* FindGlyph(const BitmapFont& font, uint8_t code) {
    if (code == 0) {
        return nullptr;
    }
    if (code < font.first_char || code > font.last_char) {
        code = kFallbackCode;
        if (code < font.first_char || code > font.last_char) {
            return nullptr;
        }
    }
    return &font.glyphs[code - font.first_char];
}

int MeasureText(const BitmapFont& font, std::string_view text, int tracking) {
    int width = 0;
    bool first = true;

    size_t index = 0;
    while (index < text.size()) {
        const char ch = text[index];
        if (ch == '\r' || ch == '\n') {
            break;
        }
        const GlyphBitmap* glyph = FindGlyph(font, NextGlyphCode(text, &index));
        if (glyph == nullptr) {
            continue;
        }
        if (!first) {
            width += std::max(tracking, 0);
        }
        width += glyph->advance;
        first = false;
    }

    return width;
}

}  // namespace epaper_font
