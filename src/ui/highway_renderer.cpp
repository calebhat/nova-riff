#include "nova_riff_highway.h"

#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace nova_riff {

namespace {

// ============================================================================
// Crisp Built-in 8x12 Studio Bitmap Font (ASCII 32..126)
// Generated from clean geometric pixel glyph bitmaps (row 0 = top, MSB = left)
// ============================================================================
using Glyph8x12 = std::array<uint8_t, 12>;

const Glyph8x12& getGlyph(char ch) {
    static const std::array<Glyph8x12, 95> kFont = {{
        // 32 ' '
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 33 '!'
        {{0x00,0x18,0x3C,0x3C,0x3C,0x18,0x18,0x00,0x18,0x18,0x00,0x00}},
        // 34 '"'
        {{0x00,0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 35 '#'
        {{0x00,0x24,0x24,0x7E,0x24,0x24,0x7E,0x24,0x24,0x00,0x00,0x00}},
        // 36 '$'
        {{0x18,0x3E,0x60,0x60,0x3C,0x06,0x06,0x7C,0x18,0x00,0x00,0x00}},
        // 37 '%'
        {{0x00,0x62,0x64,0x08,0x10,0x20,0x4C,0x8C,0x00,0x00,0x00,0x00}},
        // 38 '&'
        {{0x00,0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00,0x00,0x00,0x00}},
        // 39 '\''
        {{0x00,0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 40 '('
        {{0x00,0x0C,0x18,0x30,0x30,0x30,0x30,0x18,0x0C,0x00,0x00,0x00}},
        // 41 ')'
        {{0x00,0x30,0x18,0x0C,0x0C,0x0C,0x0C,0x18,0x30,0x00,0x00,0x00}},
        // 42 '*'
        {{0x00,0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00,0x00,0x00,0x00}},
        // 43 '+'
        {{0x00,0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00,0x00,0x00,0x00}},
        // 44 ','
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30,0x00,0x00}},
        // 45 '-'
        {{0x00,0x00,0x00,0x00,0x7E,0x7E,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 46 '.'
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00}},
        // 47 '/'
        {{0x00,0x02,0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00,0x00,0x00}},
        // 48 '0'
        {{0x00,0x3C,0x66,0x6E,0x76,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 49 '1'
        {{0x00,0x18,0x38,0x78,0x18,0x18,0x18,0x18,0x7E,0x00,0x00,0x00}},
        // 50 '2'
        {{0x00,0x3C,0x66,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00,0x00,0x00}},
        // 51 '3'
        {{0x00,0x3C,0x66,0x06,0x1C,0x06,0x06,0x66,0x3C,0x00,0x00,0x00}},
        // 52 '4'
        {{0x00,0x0C,0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x0C,0x00,0x00,0x00}},
        // 53 '5'
        {{0x00,0x7E,0x60,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00,0x00,0x00}},
        // 54 '6'
        {{0x00,0x1C,0x30,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 55 '7'
        {{0x00,0x7E,0x66,0x06,0x0C,0x18,0x18,0x18,0x18,0x00,0x00,0x00}},
        // 56 '8'
        {{0x00,0x3C,0x66,0x66,0x3C,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 57 '9'
        {{0x00,0x3C,0x66,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00,0x00,0x00}},
        // 58 ':'
        {{0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00,0x00,0x00}},
        // 59 ';'
        {{0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30,0x00,0x00}},
        // 60 '<'
        {{0x00,0x06,0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x06,0x00,0x00}},
        // 61 '='
        {{0x00,0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00}},
        // 62 '>'
        {{0x00,0x60,0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x60,0x00,0x00}},
        // 63 '?'
        {{0x00,0x3C,0x66,0x06,0x0C,0x18,0x18,0x00,0x18,0x00,0x00,0x00}},
        // 64 '@'
        {{0x00,0x3C,0x66,0x6E,0x6A,0x6E,0x60,0x62,0x3C,0x00,0x00,0x00}},
        // 65 'A'
        {{0x00,0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 66 'B'
        {{0x00,0x7C,0x66,0x66,0x7C,0x66,0x66,0x66,0x7C,0x00,0x00,0x00}},
        // 67 'C'
        {{0x00,0x3C,0x66,0x60,0x60,0x60,0x60,0x66,0x3C,0x00,0x00,0x00}},
        // 68 'D'
        {{0x00,0x78,0x6C,0x66,0x66,0x66,0x66,0x6C,0x78,0x00,0x00,0x00}},
        // 69 'E'
        {{0x00,0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x7E,0x00,0x00,0x00}},
        // 70 'F'
        {{0x00,0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x60,0x00,0x00,0x00}},
        // 71 'G'
        {{0x00,0x3C,0x66,0x60,0x60,0x6E,0x66,0x66,0x3E,0x00,0x00,0x00}},
        // 72 'H'
        {{0x00,0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 73 'I'
        {{0x00,0x3C,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00}},
        // 74 'J'
        {{0x00,0x1E,0x0C,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00,0x00,0x00}},
        // 75 'K'
        {{0x00,0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x66,0x00,0x00,0x00}},
        // 76 'L'
        {{0x00,0x60,0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00,0x00,0x00}},
        // 77 'M'
        {{0x00,0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0xC6,0x00,0x00,0x00}},
        // 78 'N'
        {{0x00,0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 79 'O'
        {{0x00,0x3C,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 80 'P'
        {{0x00,0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x60,0x00,0x00,0x00}},
        // 81 'Q'
        {{0x00,0x3C,0x66,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00,0x00,0x00}},
        // 82 'R'
        {{0x00,0x7C,0x66,0x66,0x7C,0x78,0x6C,0x66,0x66,0x00,0x00,0x00}},
        // 83 'S'
        {{0x00,0x3C,0x66,0x60,0x3C,0x06,0x06,0x66,0x3C,0x00,0x00,0x00}},
        // 84 'T'
        {{0x00,0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00,0x00}},
        // 85 'U'
        {{0x00,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 86 'V'
        {{0x00,0x66,0x66,0x66,0x66,0x66,0x3C,0x3C,0x18,0x00,0x00,0x00}},
        // 87 'W'
        {{0x00,0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0xC6,0x00,0x00,0x00}},
        // 88 'X'
        {{0x00,0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 89 'Y'
        {{0x00,0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x18,0x00,0x00,0x00}},
        // 90 'Z'
        {{0x00,0x7E,0x06,0x0C,0x18,0x30,0x60,0x60,0x7E,0x00,0x00,0x00}},
        // 91 '['
        {{0x00,0x3C,0x30,0x30,0x30,0x30,0x30,0x30,0x3C,0x00,0x00,0x00}},
        // 92 '\\'
        {{0x00,0x80,0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00,0x00,0x00}},
        // 93 ']'
        {{0x00,0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00,0x00,0x00}},
        // 94 '^'
        {{0x00,0x18,0x3C,0x66,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 95 '_'
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x00}},
        // 96 '`'
        {{0x00,0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        // 97 'a'
        {{0x00,0x00,0x00,0x3C,0x06,0x3E,0x66,0x66,0x3E,0x00,0x00,0x00}},
        // 98 'b'
        {{0x00,0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x7C,0x00,0x00,0x00}},
        // 99 'c'
        {{0x00,0x00,0x00,0x3C,0x66,0x60,0x60,0x66,0x3C,0x00,0x00,0x00}},
        // 100 'd'
        {{0x00,0x06,0x06,0x3E,0x66,0x66,0x66,0x66,0x3E,0x00,0x00,0x00}},
        // 101 'e'
        {{0x00,0x00,0x00,0x3C,0x66,0x7E,0x60,0x66,0x3C,0x00,0x00,0x00}},
        // 102 'f'
        {{0x00,0x1C,0x36,0x30,0x7C,0x30,0x30,0x30,0x30,0x00,0x00,0x00}},
        // 103 'g'
        {{0x00,0x00,0x00,0x3E,0x66,0x66,0x66,0x3E,0x06,0x66,0x3C,0x00}},
        // 104 'h'
        {{0x00,0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 105 'i'
        {{0x00,0x18,0x00,0x38,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00}},
        // 106 'j'
        {{0x00,0x0C,0x00,0x1C,0x0C,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}},
        // 107 'k'
        {{0x00,0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x66,0x00,0x00,0x00}},
        // 108 'l'
        {{0x00,0x38,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00}},
        // 109 'm'
        {{0x00,0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0xC6,0x00,0x00,0x00}},
        // 110 'n'
        {{0x00,0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x66,0x00,0x00,0x00}},
        // 111 'o'
        {{0x00,0x00,0x00,0x3C,0x66,0x66,0x66,0x66,0x3C,0x00,0x00,0x00}},
        // 112 'p'
        {{0x00,0x00,0x00,0x7C,0x66,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}},
        // 113 'q'
        {{0x00,0x00,0x00,0x3E,0x66,0x66,0x66,0x3E,0x06,0x06,0x06,0x00}},
        // 114 'r'
        {{0x00,0x00,0x00,0x6E,0x76,0x60,0x60,0x60,0x60,0x00,0x00,0x00}},
        // 115 's'
        {{0x00,0x00,0x00,0x3E,0x60,0x3C,0x06,0x66,0x3C,0x00,0x00,0x00}},
        // 116 't'
        {{0x00,0x30,0x30,0x7C,0x30,0x30,0x30,0x36,0x1C,0x00,0x00,0x00}},
        // 117 'u'
        {{0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x66,0x3E,0x00,0x00,0x00}},
        // 118 'v'
        {{0x00,0x00,0x00,0x66,0x66,0x66,0x3C,0x3C,0x18,0x00,0x00,0x00}},
        // 119 'w'
        {{0x00,0x00,0x00,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00,0x00,0x00}},
        // 120 'x'
        {{0x00,0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00,0x00,0x00}},
        // 121 'y'
        {{0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x06,0x66,0x3C,0x00}},
        // 122 'z'
        {{0x00,0x00,0x00,0x7E,0x0C,0x18,0x30,0x60,0x7E,0x00,0x00,0x00}},
        // 123 '{'
        {{0x00,0x0E,0x18,0x18,0x70,0x18,0x18,0x18,0x0E,0x00,0x00,0x00}},
        // 124 '|'
        {{0x00,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00,0x00}},
        // 125 '}'
        {{0x00,0x70,0x18,0x18,0x0E,0x18,0x18,0x18,0x70,0x00,0x00,0x00}},
        // 126 '~'
        {{0x00,0x00,0x00,0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    }};

    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc < 32 || uc > 126) return kFont[0];
    return kFont[uc - 32];
}

// Replace non-ASCII punctuation (like em-dash) and literal u2014/u2013 escapes with clean ASCII
std::string sanitizeAsciiText(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '\\' && i + 5 < sv.size() && sv[i + 1] == 'u' &&
            sv[i + 2] == '2' && sv[i + 3] == '0' && sv[i + 4] == '1' &&
            (sv[i + 5] == '3' || sv[i + 5] == '4')) {
            out.push_back('-');
            i += 5;
            continue;
        }
        if (sv[i] == 'u' && i + 4 < sv.size() &&
            sv[i + 1] == '2' && sv[i + 2] == '0' && sv[i + 3] == '1' &&
            (sv[i + 4] == '3' || sv[i + 4] == '4')) {
            out.push_back('-');
            i += 4;
            continue;
        }
        unsigned char c = static_cast<unsigned char>(sv[i]);
        if (c >= 32 && c <= 126) {
            out.push_back(static_cast<char>(c));
        } else if (c == 0xE2 && i + 2 < sv.size()) {
            unsigned char c1 = static_cast<unsigned char>(sv[i + 1]);
            unsigned char c2 = static_cast<unsigned char>(sv[i + 2]);
            if (c1 == 0x80 && (c2 == 0x93 || c2 == 0x94)) { // en/em dash
                out.push_back('-');
            } else {
                out.push_back('.');
            }
            i += 2;
        } else if (c == 0xC2 && i + 1 < sv.size() && static_cast<unsigned char>(sv[i + 1]) == 0xB7) {
            out.push_back('|');
            ++i;
        }
    }
    return out;
}

// ============================================================================
// Anti-Aliased Software RGBA Canvas
// ============================================================================
struct Canvas {
    int w = 1440;
    int h = 900;
    uint8_t* px = nullptr;
    int clip_x0 = 0;
    int clip_y0 = 0;
    int clip_x1 = 1440;
    int clip_y1 = 900;

    void setClipRect(int x0, int y0, int x1, int y1) {
        clip_x0 = std::clamp(x0, 0, w);
        clip_y0 = std::clamp(y0, 0, h);
        clip_x1 = std::clamp(x1, clip_x0, w);
        clip_y1 = std::clamp(y1, clip_y0, h);
    }

    void resetClipRect() {
        clip_x0 = 0;
        clip_y0 = 0;
        clip_x1 = w;
        clip_y1 = h;
    }

    inline void blendPixel(int x, int y, ColorRGBA c) {
        if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1 || c.a == 0) {
            return;
        }
        uint8_t* dst = px + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
        if (c.a == 255) {
            dst[0] = c.r;
            dst[1] = c.g;
            dst[2] = c.b;
            dst[3] = 255;
            return;
        }
        uint32_t a = c.a;
        uint32_t inv = 255u - a;
        dst[0] = static_cast<uint8_t>((c.r * a + dst[0] * inv + 127u) / 255u);
        dst[1] = static_cast<uint8_t>((c.g * a + dst[1] * inv + 127u) / 255u);
        dst[2] = static_cast<uint8_t>((c.b * a + dst[2] * inv + 127u) / 255u);
        dst[3] = 255;
    }

    inline void addGlowPixel(int x, int y, ColorRGBA c, float weight) {
        if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1 || weight <= 0.001f) {
            return;
        }
        uint8_t* dst = px + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
        float k = weight * (c.a / 255.0f);
        dst[0] = static_cast<uint8_t>(std::min(255.0f, dst[0] + c.r * k));
        dst[1] = static_cast<uint8_t>(std::min(255.0f, dst[1] + c.g * k));
        dst[2] = static_cast<uint8_t>(std::min(255.0f, dst[2] + c.b * k));
        dst[3] = 255;
    }

    void fillVerticalGradient(int x0, int y0, int rw, int rh, ColorRGBA top, ColorRGBA bot) {
        int xa = std::max(clip_x0, x0);
        int ya = std::max(clip_y0, y0);
        int xb = std::min(clip_x1, x0 + rw);
        int yb = std::min(clip_y1, y0 + rh);
        if (xa >= xb || ya >= yb) return;
        float inv_h = (rh > 1) ? (1.0f / static_cast<float>(rh - 1)) : 0.0f;
        for (int y = ya; y < yb; ++y) {
            float t = static_cast<float>(y - y0) * inv_h;
            ColorRGBA row_col = ColorRGBA::lerp(top, bot, t);
            if (row_col.a == 255) {
                uint8_t* dst = px + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(xa)) * 4;
                for (int x = xa; x < xb; ++x) {
                    dst[0] = row_col.r;
                    dst[1] = row_col.g;
                    dst[2] = row_col.b;
                    dst[3] = 255;
                    dst += 4;
                }
            } else {
                for (int x = xa; x < xb; ++x) blendPixel(x, y, row_col);
            }
        }
    }

    void fillRadialGlow(float cx, float cy, float rx, float ry, ColorRGBA col, float intensity = 0.45f) {
        if (rx <= 1.0f || ry <= 1.0f) return;
        int xa = std::max(clip_x0, static_cast<int>(std::floor(cx - rx)));
        int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(cx + rx)));
        int ya = std::max(clip_y0, static_cast<int>(std::floor(cy - ry)));
        int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(cy + ry)));
        float inv_rx = 1.0f / rx;
        float inv_ry = 1.0f / ry;
        for (int y = ya; y <= yb; ++y) {
            float dy = (y + 0.5f - cy) * inv_ry;
            float dy2 = dy * dy;
            if (dy2 >= 1.0f) continue;
            for (int x = xa; x <= xb; ++x) {
                float dx = (x + 0.5f - cx) * inv_rx;
                float d2 = dx * dx + dy2;
                if (d2 >= 1.0f) continue;
                float falloff = (1.0f - d2);
                addGlowPixel(x, y, col, falloff * falloff * intensity);
            }
        }
    }

    static inline float sdRoundedBox(float px_f, float py_f, float cx, float cy, float hw, float hh, float rad) {
        float qx = std::fabs(px_f - cx) - (hw - rad);
        float qy = std::fabs(py_f - cy) - (hh - rad);
        if (qx > 0.0f && qy > 0.0f) {
            return std::sqrt(qx * qx + qy * qy) - rad;
        }
        return std::max(qx, qy) - rad;
    }

    void fillRoundedRect(float x, float y, float rw, float rh, float radius, ColorRGBA fill,
                         ColorRGBA border = {0, 0, 0, 0}, float border_w = 0.0f) {
        if (rw <= 0.5f || rh <= 0.5f) return;
        float rad = std::clamp(radius, 0.0f, 0.5f * std::min(rw, rh));
        float cx = x + 0.5f * rw;
        float cy = y + 0.5f * rh;
        float hw = 0.5f * rw;
        float hh = 0.5f * rh;

        int xa = std::max(clip_x0, static_cast<int>(std::floor(x - 1.0f)));
        int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(x + rw + 1.0f)));
        int ya = std::max(clip_y0, static_cast<int>(std::floor(y - 1.0f)));
        int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(y + rh + 1.0f)));
        if (xa > xb || ya > yb) return;

        // Fast interior span bounds: pixels strictly inside rounded corners & border need ZERO sqrt!
        float inset = std::max(rad, border_w) + 1.5f;
        int ix0 = std::clamp(static_cast<int>(std::ceil(x + inset)), xa, xb + 1);
        int ix1 = std::clamp(static_cast<int>(std::floor(x + rw - inset)), xa - 1, xb);
        int iy0 = std::clamp(static_cast<int>(std::ceil(y + inset)), ya, yb + 1);
        int iy1 = std::clamp(static_cast<int>(std::floor(y + rh - inset)), ya - 1, yb);
        const bool has_fast_interior = (ix0 <= ix1 && iy0 <= iy1);

        auto evalEdgePixel = [&](int px_i, int py_i, float py_f) {
            float d = sdRoundedBox(px_i + 0.5f, py_f, cx, cy, hw, hh, rad);
            if (d >= 0.75f) return;
            float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (fill.a > 0) {
                blendPixel(px_i, py_i, fill.withAlpha(static_cast<uint8_t>(fill.a * cov)));
            }
            if (border_w > 0.05f && border.a > 0) {
                float bd = std::fabs(d + 0.5f * border_w) - 0.5f * border_w;
                if (bd < 0.75f) {
                    float bcov = std::clamp(0.5f - bd, 0.0f, 1.0f);
                    blendPixel(px_i, py_i, border.withAlpha(static_cast<uint8_t>(border.a * bcov)));
                }
            }
        };

        for (int py_i = ya; py_i <= yb; ++py_i) {
            float py_f = py_i + 0.5f;
            if (has_fast_interior && py_i >= iy0 && py_i <= iy1) {
                for (int px_i = xa; px_i < ix0; ++px_i) evalEdgePixel(px_i, py_i, py_f);
                if (fill.a > 0) {
                    if (fill.a == 255) {
                        uint8_t* dst = px + (static_cast<size_t>(py_i) * static_cast<size_t>(w) + static_cast<size_t>(ix0)) * 4;
                        for (int px_i = ix0; px_i <= ix1; ++px_i) {
                            dst[0] = fill.r; dst[1] = fill.g; dst[2] = fill.b; dst[3] = 255;
                            dst += 4;
                        }
                    } else {
                        const uint32_t a = fill.a;
                        const uint32_t inv = 255u - a;
                        const uint32_t ra = fill.r * a + 127u;
                        const uint32_t ga = fill.g * a + 127u;
                        const uint32_t ba = fill.b * a + 127u;
                        uint8_t* dst = px + (static_cast<size_t>(py_i) * static_cast<size_t>(w) + static_cast<size_t>(ix0)) * 4;
                        for (int px_i = ix0; px_i <= ix1; ++px_i) {
                            dst[0] = static_cast<uint8_t>((ra + dst[0] * inv) / 255u);
                            dst[1] = static_cast<uint8_t>((ga + dst[1] * inv) / 255u);
                            dst[2] = static_cast<uint8_t>((ba + dst[2] * inv) / 255u);
                            dst[3] = 255;
                            dst += 4;
                        }
                    }
                }
                for (int px_i = ix1 + 1; px_i <= xb; ++px_i) evalEdgePixel(px_i, py_i, py_f);
            } else {
                for (int px_i = xa; px_i <= xb; ++px_i) evalEdgePixel(px_i, py_i, py_f);
            }
        }
    }

    void drawLineAA(float x0, float y0, float x1, float y1, float thickness, ColorRGBA col) {
        if (col.a == 0 || thickness <= 0.05f) return;
        float r = 0.5f * thickness;

        // Ultra-fast zero-sqrt horizontal line path (glowing front strings, barlines, strum bars!)
        if (std::fabs(y1 - y0) < 0.02f) {
            float xl = std::min(x0, x1);
            float xr = std::max(x0, x1);
            int xa = std::max(clip_x0, static_cast<int>(std::floor(xl - r - 1.0f)));
            int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(xr + r + 1.0f)));
            int ya = std::max(clip_y0, static_cast<int>(std::floor(y0 - r - 1.0f)));
            int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(y0 + r + 1.0f)));
            if (xa > xb || ya > yb) return;
            int ixl = std::clamp(static_cast<int>(std::ceil(xl)), xa, xb + 1);
            int ixr = std::clamp(static_cast<int>(std::floor(xr)), xa - 1, xb);
            for (int py_i = ya; py_i <= yb; ++py_i) {
                float dy = std::fabs((py_i + 0.5f) - y0);
                float ycov = std::clamp(0.5f - (dy - r), 0.0f, 1.0f);
                if (ycov <= 0.001f) continue;
                ColorRGBA row_col = col.withAlpha(static_cast<uint8_t>(col.a * ycov));
                for (int px_i = xa; px_i < ixl; ++px_i) {
                    float dx = xl - (px_i + 0.5f);
                    float cov = std::clamp(0.5f - (std::sqrt(dx * dx + dy * dy) - r), 0.0f, 1.0f);
                    if (cov > 0.001f) blendPixel(px_i, py_i, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
                }
                if (row_col.a > 0 && ixl <= ixr) {
                    const uint32_t a = row_col.a;
                    const uint32_t inv = 255u - a;
                    const uint32_t ra = row_col.r * a + 127u;
                    const uint32_t ga = row_col.g * a + 127u;
                    const uint32_t ba = row_col.b * a + 127u;
                    uint8_t* dst = px + (static_cast<size_t>(py_i) * static_cast<size_t>(w) + static_cast<size_t>(ixl)) * 4;
                    for (int px_i = ixl; px_i <= ixr; ++px_i) {
                        dst[0] = static_cast<uint8_t>((ra + dst[0] * inv) / 255u);
                        dst[1] = static_cast<uint8_t>((ga + dst[1] * inv) / 255u);
                        dst[2] = static_cast<uint8_t>((ba + dst[2] * inv) / 255u);
                        dst[3] = 255;
                        dst += 4;
                    }
                }
                for (int px_i = ixr + 1; px_i <= xb; ++px_i) {
                    float dx = (px_i + 0.5f) - xr;
                    float cov = std::clamp(0.5f - (std::sqrt(dx * dx + dy * dy) - r), 0.0f, 1.0f);
                    if (cov > 0.001f) blendPixel(px_i, py_i, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
                }
            }
            return;
        }

        // Ultra-fast zero-sqrt vertical line path (gold/steel front fret posts, needles!)
        if (std::fabs(x1 - x0) < 0.02f) {
            float yt = std::min(y0, y1);
            float yb_f = std::max(y0, y1);
            int xa = std::max(clip_x0, static_cast<int>(std::floor(x0 - r - 1.0f)));
            int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(x0 + r + 1.0f)));
            int ya = std::max(clip_y0, static_cast<int>(std::floor(yt - r - 1.0f)));
            int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(yb_f + r + 1.0f)));
            if (xa > xb || ya > yb) return;
            for (int py_i = ya; py_i <= yb; ++py_i) {
                float py_f = py_i + 0.5f;
                float dy = (py_f < yt) ? (yt - py_f) : ((py_f > yb_f) ? (py_f - yb_f) : 0.0f);
                for (int px_i = xa; px_i <= xb; ++px_i) {
                    float dx = std::fabs((px_i + 0.5f) - x0);
                    float dist = (dy == 0.0f) ? (dx - r) : (std::sqrt(dx * dx + dy * dy) - r);
                    if (dist < 0.75f) {
                        float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
                        blendPixel(px_i, py_i, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
                    }
                }
            }
            return;
        }

        // Steep / diagonal AA line with tight per-row X-span (50x faster on perspective fret wires!)
        float vx = x1 - x0;
        float vy = y1 - y0;
        float len2 = vx * vx + vy * vy;
        float min_y = std::min(y0, y1) - r - 1.5f;
        float max_y = std::max(y0, y1) + r + 1.5f;
        int ya = std::max(clip_y0, static_cast<int>(std::floor(min_y)));
        int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(max_y)));
        if (ya > yb) return;
        float abs_vy = std::fabs(vy);
        float inv_vy = (abs_vy > 1e-4f) ? (1.0f / vy) : 0.0f;
        float inv_len2 = (len2 > 1e-5f) ? (1.0f / len2) : 0.0f;
        // Horizontal half-width of line cross-section at a given scanline y
        float slope_pad = (abs_vy > 1e-4f) ? ((r + 1.5f) * std::sqrt(len2) / abs_vy + 1.5f) : (std::fabs(vx) + r + 2.0f);
        float seg_min_x = std::min(x0, x1) - r - 1.5f;
        float seg_max_x = std::max(x0, x1) + r + 1.5f;
        float r_outer2 = (r + 0.75f) * (r + 0.75f);

        for (int py_i = ya; py_i <= yb; ++py_i) {
            float py_f = py_i + 0.5f;
            float row_lo = seg_min_x;
            float row_hi = seg_max_x;
            if (abs_vy > 1e-4f) {
                float t_row = std::clamp((py_f - y0) * inv_vy, 0.0f, 1.0f);
                float xc = x0 + t_row * vx;
                row_lo = std::max(seg_min_x, xc - slope_pad);
                row_hi = std::min(seg_max_x, xc + slope_pad);
            }
            int xa = std::max(clip_x0, static_cast<int>(std::floor(row_lo)));
            int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(row_hi)));
            for (int px_i = xa; px_i <= xb; ++px_i) {
                float px_f = px_i + 0.5f;
                float t = std::clamp(((px_f - x0) * vx + (py_f - y0) * vy) * inv_len2, 0.0f, 1.0f);
                float dx = px_f - (x0 + t * vx);
                float dy = py_f - (y0 + t * vy);
                float d2 = dx * dx + dy * dy;
                if (d2 < r_outer2) {
                    float cov = std::clamp(0.5f - (std::sqrt(d2) - r), 0.0f, 1.0f);
                    blendPixel(px_i, py_i, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
                }
            }
        }
    }

    struct Vec2 {
        float x = 0.0f;
        float y = 0.0f;
    };

    // Anti-aliased convex quad filler with tight per-row scanline clipping + fast interior span blit!
    void fillQuadAA(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, ColorRGBA col) {
        if (col.a == 0) return;
        float min_y = std::min({p0.y, p1.y, p2.y, p3.y}) - 1.0f;
        float max_y = std::max({p0.y, p1.y, p2.y, p3.y}) + 1.0f;

        int ya = std::max(clip_y0, static_cast<int>(std::floor(min_y)));
        int yb = std::min(clip_y1 - 1, static_cast<int>(std::ceil(max_y)));
        if (ya > yb) return;

        Vec2 pts[4] = {p0, p1, p2, p3};
        float area2 = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
        float sign = (area2 >= 0.0f) ? 1.0f : -1.0f;

        Vec2 en[4];
        for (int i = 0; i < 4; ++i) {
            Vec2 a = pts[i];
            Vec2 b = pts[(i + 1) & 3];
            float ex = b.x - a.x;
            float ey = b.y - a.y;
            float elen = std::sqrt(ex * ex + ey * ey);
            if (elen < 1e-4f) {
                en[i] = {0.0f, 0.0f};
            } else {
                en[i] = {sign * (-ey / elen), sign * (ex / elen)};
            }
        }

        const uint32_t ca = col.a;
        const uint32_t cinv = 255u - ca;
        const uint32_t cra = col.r * ca + 127u;
        const uint32_t cga = col.g * ca + 127u;
        const uint32_t cba = col.b * ca + 127u;

        auto evalQuadPixel = [&](int x, int y, float py_f) {
            float px_f = x + 0.5f;
            float min_inward = 1e6f;
            for (int i = 0; i < 4; ++i) {
                if (en[i].x == 0.0f && en[i].y == 0.0f) continue;
                float d = (px_f - pts[i].x) * en[i].x + (py_f - pts[i].y) * en[i].y;
                if (d < min_inward) min_inward = d;
            }
            if (min_inward > -0.6f) {
                float cov = std::clamp(min_inward + 0.5f, 0.0f, 1.0f);
                blendPixel(x, y, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
            }
        };

        float quad_top_y = std::min({p0.y, p1.y, p2.y, p3.y});
        float quad_bot_y = std::max({p0.y, p1.y, p2.y, p3.y});

        for (int y = ya; y <= yb; ++y) {
            float py_f = y + 0.5f;
            float row_min_x = 1e9f;
            float row_max_x = -1e9f;
            for (int i = 0; i < 4; ++i) {
                Vec2 a = pts[i];
                Vec2 b = pts[(i + 1) & 3];
                float dy = b.y - a.y;
                if (std::fabs(dy) < 1e-4f) {
                    if (std::fabs(py_f - a.y) <= 1.2f) {
                        row_min_x = std::min({row_min_x, a.x, b.x});
                        row_max_x = std::max({row_max_x, a.x, b.x});
                    }
                } else {
                    float ymin = std::min(a.y, b.y) - 1.0f;
                    float ymax = std::max(a.y, b.y) + 1.0f;
                    if (py_f >= ymin && py_f <= ymax) {
                        float t = std::clamp((py_f - a.y) / dy, 0.0f, 1.0f);
                        float ix = a.x + t * (b.x - a.x);
                        row_min_x = std::min(row_min_x, ix);
                        row_max_x = std::max(row_max_x, ix);
                    }
                }
            }
            if (row_min_x > row_max_x) continue;

            int xa = std::max(clip_x0, static_cast<int>(std::floor(row_min_x - 1.5f)));
            int xb = std::min(clip_x1 - 1, static_cast<int>(std::ceil(row_max_x + 1.5f)));
            if (xa > xb) continue;

            // Fast interior span when cleanly away from top/bottom horizontal edges
            const bool safe_y = (py_f > quad_top_y + 1.5f && py_f < quad_bot_y - 1.5f);
            int ix0 = std::clamp(static_cast<int>(std::ceil(row_min_x + 2.0f)), xa, xb + 1);
            int ix1 = std::clamp(static_cast<int>(std::floor(row_max_x - 2.0f)), xa - 1, xb);
            if (safe_y && ix0 <= ix1) {
                for (int x = xa; x < ix0; ++x) evalQuadPixel(x, y, py_f);
                uint8_t* dst = px + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(ix0)) * 4;
                if (ca == 255u) {
                    for (int x = ix0; x <= ix1; ++x) {
                        dst[0] = col.r; dst[1] = col.g; dst[2] = col.b; dst[3] = 255;
                        dst += 4;
                    }
                } else {
                    for (int x = ix0; x <= ix1; ++x) {
                        dst[0] = static_cast<uint8_t>((cra + dst[0] * cinv) / 255u);
                        dst[1] = static_cast<uint8_t>((cga + dst[1] * cinv) / 255u);
                        dst[2] = static_cast<uint8_t>((cba + dst[2] * cinv) / 255u);
                        dst[3] = 255;
                        dst += 4;
                    }
                }
                for (int x = ix1 + 1; x <= xb; ++x) evalQuadPixel(x, y, py_f);
            } else {
                for (int x = xa; x <= xb; ++x) evalQuadPixel(x, y, py_f);
            }
        }
    }

    static int measureText(std::string_view text, int scale = 1) {
        if (text.empty()) return 0;
        int adv = 8 * scale + scale; // 9px at scale 1, 18px at scale 2
        return static_cast<int>(text.size()) * adv - scale;
    }

    void drawChar(int x, int y, char ch, ColorRGBA col, int scale, bool shadow) {
        const Glyph8x12& g = getGlyph(ch);
        if (scale == 1 && x >= clip_x0 && y >= clip_y0 && x + 9 < clip_x1 && y + 13 < clip_y1) {
            if (shadow) {
                const uint32_t sa = (static_cast<uint32_t>(col.a) * 170u) / 255u;
                const uint32_t sinv = 255u - sa;
                for (int row = 0; row < 12; ++row) {
                    uint8_t bits = g[static_cast<size_t>(row)];
                    if (!bits) continue;
                    uint8_t* row_ptr = px + (static_cast<size_t>(y + row + 1) * static_cast<size_t>(w) + static_cast<size_t>(x + 1)) * 4;
                    for (int bit = 0; bit < 8; ++bit) {
                        if (bits & (0x80u >> bit)) {
                            uint8_t* dst = row_ptr + bit * 4;
                            dst[0] = static_cast<uint8_t>((dst[0] * sinv + 127u) / 255u);
                            dst[1] = static_cast<uint8_t>((dst[1] * sinv + 127u) / 255u);
                            dst[2] = static_cast<uint8_t>((dst[2] * sinv + 127u) / 255u);
                        }
                    }
                }
            }
            const uint32_t ca = col.a;
            const uint32_t cinv = 255u - ca;
            const uint32_t cra = col.r * ca + 127u;
            const uint32_t cga = col.g * ca + 127u;
            const uint32_t cba = col.b * ca + 127u;
            for (int row = 0; row < 12; ++row) {
                uint8_t bits = g[static_cast<size_t>(row)];
                if (!bits) continue;
                uint8_t* row_ptr = px + (static_cast<size_t>(y + row) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
                if (ca == 255u) {
                    for (int bit = 0; bit < 8; ++bit) {
                        if (bits & (0x80u >> bit)) {
                            uint8_t* dst = row_ptr + bit * 4;
                            dst[0] = col.r; dst[1] = col.g; dst[2] = col.b; dst[3] = 255;
                        }
                    }
                } else {
                    for (int bit = 0; bit < 8; ++bit) {
                        if (bits & (0x80u >> bit)) {
                            uint8_t* dst = row_ptr + bit * 4;
                            dst[0] = static_cast<uint8_t>((cra + dst[0] * cinv) / 255u);
                            dst[1] = static_cast<uint8_t>((cga + dst[1] * cinv) / 255u);
                            dst[2] = static_cast<uint8_t>((cba + dst[2] * cinv) / 255u);
                            dst[3] = 255;
                        }
                    }
                }
            }
            return;
        }
        if (shadow) {
            ColorRGBA sh{0, 0, 0, static_cast<uint8_t>((col.a * 170) / 255)};
            for (int row = 0; row < 12; ++row) {
                uint8_t bits = g[static_cast<size_t>(row)];
                if (!bits) continue;
                for (int bit = 0; bit < 8; ++bit) {
                    if (bits & (0x80u >> bit)) {
                        for (int sy = 0; sy < scale; ++sy) {
                            for (int sx = 0; sx < scale; ++sx) {
                                blendPixel(x + bit * scale + sx + 1, y + row * scale + sy + 1, sh);
                            }
                        }
                    }
                }
            }
        }
        for (int row = 0; row < 12; ++row) {
            uint8_t bits = g[static_cast<size_t>(row)];
            if (!bits) continue;
            for (int bit = 0; bit < 8; ++bit) {
                if (bits & (0x80u >> bit)) {
                    for (int sy = 0; sy < scale; ++sy) {
                        for (int sx = 0; sx < scale; ++sx) {
                            blendPixel(x + bit * scale + sx, y + row * scale + sy, col);
                        }
                    }
                }
            }
        }
    }

    void drawTextClipped(int x, int y, int max_w, std::string_view raw_text, ColorRGBA col,
                         int scale = 1, bool shadow = true) {
        if (max_w <= 0 || raw_text.empty()) return;
        std::string s = sanitizeAsciiText(raw_text);
        int adv = 9 * scale;
        int max_chars = std::max(0, (max_w + scale) / adv);
        if (max_chars == 0) return;
        if (static_cast<int>(s.size()) > max_chars) {
            if (max_chars >= 3) {
                s = s.substr(0, static_cast<size_t>(max_chars - 2)) + "..";
            } else {
                s = s.substr(0, static_cast<size_t>(max_chars));
            }
        }
        for (size_t i = 0; i < s.size(); ++i) {
            drawChar(x + static_cast<int>(i) * adv, y, s[i], col, scale, shadow);
        }
    }

    void drawTextCentered(int cx, int y, int max_w, std::string_view raw_text, ColorRGBA col,
                          int scale = 1, bool shadow = true) {
        std::string s = sanitizeAsciiText(raw_text);
        int adv = 9 * scale;
        int max_chars = std::max(0, (max_w + scale) / adv);
        if (max_chars == 0) return;
        if (static_cast<int>(s.size()) > max_chars) {
            s = (max_chars >= 3) ? (s.substr(0, static_cast<size_t>(max_chars - 2)) + "..")
                                 : s.substr(0, static_cast<size_t>(max_chars));
        }
        int tw = measureText(s, scale);
        drawTextClipped(cx - tw / 2, y, max_w, s, col, scale, shadow);
    }

    void drawTextWrapped(int x, int y, int max_w, int line_h, int max_lines,
                         std::string_view raw_text, ColorRGBA col,
                         int scale = 1, bool shadow = true) {
        if (max_w <= 0 || max_lines <= 0 || raw_text.empty()) return;
        std::string s = sanitizeAsciiText(raw_text);
        int adv = 9 * scale;
        int max_chars = std::max(1, (max_w + scale) / adv);
        size_t pos = 0;
        for (int line = 0; line < max_lines && pos < s.size(); ++line) {
            while (pos < s.size() && s[pos] == ' ' && line > 0) ++pos;
            if (pos >= s.size()) break;
            size_t rem = s.size() - pos;
            if (rem <= static_cast<size_t>(max_chars)) {
                drawTextClipped(x, y + line * line_h, max_w,
                                std::string_view(s).substr(pos), col, scale, shadow);
                break;
            }
            if (line == max_lines - 1) {
                drawTextClipped(x, y + line * line_h, max_w,
                                std::string_view(s).substr(pos), col, scale, shadow);
                break;
            }
            size_t take = static_cast<size_t>(max_chars);
            size_t sp = s.rfind(' ', pos + take);
            if (sp != std::string::npos && sp > pos + 4) {
                take = sp - pos;
            }
            drawTextClipped(x, y + line * line_h, max_w,
                            std::string_view(s).substr(pos, take), col, scale, shadow);
            pos += take;
        }
    }

    void drawCheckIcon(float cx, float cy, float sz, ColorRGBA col) {
        drawLineAA(cx - sz * 0.45f, cy + sz * 0.05f, cx - sz * 0.10f, cy + sz * 0.40f, 2.2f, col);
        drawLineAA(cx - sz * 0.10f, cy + sz * 0.40f, cx + sz * 0.50f, cy - sz * 0.35f, 2.2f, col);
    }

    // Smoothly morphing chevron: open_t=0 -> down 'v', open_t=1 -> up '^'
    void drawChevron(float cx, float cy, float sz, ColorRGBA col, float open_t = 0.0f) {
        float dir = 1.0f - 2.0f * std::clamp(open_t, 0.0f, 1.0f);
        float hw = sz * 0.50f;
        float hh = sz * 0.30f * dir;
        drawLineAA(cx - hw, cy - hh, cx, cy + hh, 1.9f, col);
        drawLineAA(cx + hw, cy - hh, cx, cy + hh, 1.9f, col);
    }

    // Crisp minimalist vector star icon for Loop Comper pass rating
    void drawStarIcon(float cx, float cy, float r, ColorRGBA col, bool filled) {
        constexpr float kPi = 3.14159265f;
        float ox[5], oy[5], ix[5], iy[5];
        for (int i = 0; i < 5; ++i) {
            float a_out = -0.5f * kPi + static_cast<float>(i) * (2.0f * kPi / 5.0f);
            float a_in = a_out + (kPi / 5.0f);
            ox[i] = cx + std::cos(a_out) * r;
            oy[i] = cy + std::sin(a_out) * r;
            ix[i] = cx + std::cos(a_in) * (r * 0.44f);
            iy[i] = cy + std::sin(a_in) * (r * 0.44f);
        }
        if (filled) {
            fillCircleAA(cx, cy, r * 0.48f, col);
            for (int i = 0; i < 5; ++i) {
                int prev = (i + 4) % 5;
                fillQuadAA({ox[i], oy[i]}, {ix[i], iy[i]}, {cx, cy}, {ix[prev], iy[prev]}, col);
            }
        } else {
            for (int i = 0; i < 5; ++i) {
                int prev = (i + 4) % 5;
                drawLineAA(ix[prev], iy[prev], ox[i], oy[i], 1.5f, col);
                drawLineAA(ox[i], oy[i], ix[i], iy[i], 1.5f, col);
            }
        }
    }

    // Crisp minimalist vector trash/exclude icon
    void drawTrashIcon(float cx, float cy, float sz, ColorRGBA col) {
        float hw = sz * 0.42f;
        float hh = sz * 0.46f;
        // Lid bar + handle
        drawLineAA(cx - hw - 1.5f, cy - hh * 0.55f, cx + hw + 1.5f, cy - hh * 0.55f, 1.7f, col);
        drawLineAA(cx - hw * 0.42f, cy - hh, cx + hw * 0.42f, cy - hh, 1.6f, col);
        // Can body
        drawLineAA(cx - hw * 0.85f, cy - hh * 0.45f, cx - hw * 0.68f, cy + hh, 1.6f, col);
        drawLineAA(cx + hw * 0.85f, cy - hh * 0.45f, cx + hw * 0.68f, cy + hh, 1.6f, col);
        drawLineAA(cx - hw * 0.68f, cy + hh, cx + hw * 0.68f, cy + hh, 1.6f, col);
        // Inner vertical ribs
        drawLineAA(cx - hw * 0.25f, cy - hh * 0.15f, cx - hw * 0.22f, cy + hh * 0.68f, 1.3f, col.withAlpha(200));
        drawLineAA(cx + hw * 0.25f, cy - hh * 0.15f, cx + hw * 0.22f, cy + hh * 0.68f, 1.3f, col.withAlpha(200));
    }

    // Crisp vector Play triangle or Pause dual bars
    void drawPlayPauseIcon(float cx, float cy, float sz, ColorRGBA col, bool is_playing) {
        if (is_playing) {
            float bw = std::max(2.6f, sz * 0.28f);
            float bh = sz * 0.92f;
            float gap = sz * 0.24f;
            fillRoundedRect(cx - gap * 0.5f - bw, cy - bh * 0.5f, bw, bh, 1.2f, col);
            fillRoundedRect(cx + gap * 0.5f, cy - bh * 0.5f, bw, bh, 1.2f, col);
        } else {
            float hw = sz * 0.45f;
            float hh = sz * 0.50f;
            fillQuadAA({cx - hw * 0.8f, cy - hh},
                       {cx + hw, cy},
                       {cx + hw, cy + 0.1f},
                       {cx - hw * 0.8f, cy + hh},
                       col);
        }
    }

    // Ultra-fast full-canvas dark backdrop scrim (single flat loop, ~0.2ms for 1440x900)
    void fillScrim(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (a == 0) return;
        const uint32_t ua = a;
        const uint32_t inv = 255u - ua;
        const uint32_t ra = static_cast<uint32_t>(r) * ua + 127u;
        const uint32_t ga = static_cast<uint32_t>(g) * ua + 127u;
        const uint32_t ba = static_cast<uint32_t>(b) * ua + 127u;
        const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
        uint8_t* dst = px;
        for (size_t i = 0; i < total; ++i) {
            dst[0] = static_cast<uint8_t>((ra + dst[0] * inv) / 255u);
            dst[1] = static_cast<uint8_t>((ga + dst[1] * inv) / 255u);
            dst[2] = static_cast<uint8_t>((ba + dst[2] * inv) / 255u);
            dst += 4;
        }
    }

    // Soft multi-layer elevation shadow for modals & floating Select dropdown popovers
    void fillSoftShadow(float x, float y, float rw, float rh, float radius, float alpha_scale = 1.0f) {
        alpha_scale = std::clamp(alpha_scale, 0.0f, 1.0f);
        if (alpha_scale <= 0.01f) return;
        fillRoundedRect(x - 4.0f, y + 8.0f, rw + 8.0f, rh + 6.0f, radius + 5.0f,
                        ColorRGBA{0, 0, 0, static_cast<uint8_t>(68.0f * alpha_scale)});
        fillRoundedRect(x - 1.0f, y + 3.0f, rw + 2.0f, rh + 3.0f, radius + 2.0f,
                        ColorRGBA{0, 0, 0, static_cast<uint8_t>(105.0f * alpha_scale)});
    }

    // Apple-style frosted glass surface with 1px inner top specular highlight
    void fillGlassCard(float x, float y, float rw, float rh, float radius,
                       ColorRGBA fill, ColorRGBA border, float border_w = 1.1f,
                       float hover_t = 0.0f, uint8_t sheen_a = 30) {
        ColorRGBA f = (hover_t > 0.01f) ? ColorRGBA::lerp(fill, fill.brighten(1.22f), hover_t) : fill;
        ColorRGBA b = (hover_t > 0.01f) ? ColorRGBA::lerp(border, border.brighten(1.30f), hover_t) : border;
        fillRoundedRect(x, y, rw, rh, radius, f, b, border_w);
        if (sheen_a > 0 && rw > radius * 2.0f + 6.0f) {
            int sy = static_cast<int>(std::round(y + 1.5f));
            int sx0 = std::max(0, static_cast<int>(std::ceil(x + radius)));
            int sx1 = std::min(w - 1, static_cast<int>(std::floor(x + rw - radius)));
            if (sy >= 0 && sy < h && sx0 <= sx1) {
                const uint32_t a = static_cast<uint32_t>(std::min<int>(255, sheen_a + static_cast<int>(hover_t * 24.0f)));
                const uint32_t inv = 255u - a;
                const uint32_t hi = 255u * a + 127u;
                uint8_t* dst = px + (static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(sx0)) * 4;
                for (int sx = sx0; sx <= sx1; ++sx) {
                    dst[0] = static_cast<uint8_t>((hi + dst[0] * inv) / 255u);
                    dst[1] = static_cast<uint8_t>((hi + dst[1] * inv) / 255u);
                    dst[2] = static_cast<uint8_t>((hi + dst[2] * inv) / 255u);
                    dst += 4;
                }
            }
        }
    }

    // Apple iOS/macOS sliding pill toggle switch (t in 0..1)
    void drawToggleSwitch(float x, float y, float rw, float rh, float t,
                          ColorRGBA on_col, ColorRGBA off_col, ColorRGBA border_col) {
        t = std::clamp(t, 0.0f, 1.0f);
        float rad = rh * 0.5f;
        ColorRGBA track = ColorRGBA::lerp(off_col, on_col, t);
        ColorRGBA bd = ColorRGBA::lerp(border_col, on_col.brighten(1.25f), t);
        fillRoundedRect(x, y, rw, rh, rad, track, bd, 1.1f);
        float thumb_r = rad - 3.0f;
        float thumb_cx = (x + rad) + (rw - 2.0f * rad) * t;
        float thumb_cy = y + rad;
        fillCircleAA(thumb_cx, thumb_cy + 1.0f, thumb_r, ColorRGBA{0, 0, 0, 58});
        fillCircleAA(thumb_cx, thumb_cy, thumb_r, ColorRGBA{248, 250, 255, 252},
                     ColorRGBA{255, 255, 255, 200}, 0.8f);
    }

    // Styled Apple-grade Select dropdown trigger (readable label + optional dot + rotating chevron)
    void drawSelectControl(float x, float y, float rw, float rh,
                           std::string_view label, ColorRGBA text_col,
                           ColorRGBA accent_col, const OmarchyTheme& theme,
                           bool is_open, bool is_hovered, float open_t,
                           ColorRGBA dot_col = {0, 0, 0, 0}) {
        float h_amt = is_open ? 1.0f : (is_hovered ? 0.85f : 0.0f);
        ColorRGBA bg = is_open ? ColorRGBA::lerp(theme.bg_panel_elev, accent_col, 0.16f).withAlpha(248)
                               : theme.bg_panel_elev.withAlpha(242);
        ColorRGBA bd = is_open ? accent_col.brighten(1.15f)
                               : (is_hovered ? accent_col.withAlpha(200) : theme.border_subtle);
        fillGlassCard(x, y, rw, rh, 8.0f, bg, bd, is_open ? 1.5f : 1.1f, h_amt, 32);

        int tx = static_cast<int>(x + 10.0f);
        int text_max_w = static_cast<int>(rw - 30.0f);
        if (dot_col.a > 0) {
            fillCircleAA(x + 13.0f, y + rh * 0.5f, 3.8f, dot_col);
            tx += 12;
            text_max_w -= 12;
        }
        int ty = static_cast<int>(std::round(y + (rh - 12.0f) * 0.5f));
        drawTextClipped(tx, ty, std::max(16, text_max_w), label, text_col, 1, is_open);

        ColorRGBA chev_col = is_open ? accent_col.brighten(1.3f)
                                     : (is_hovered ? theme.fg_primary : theme.fg_muted);
        drawChevron(x + rw - 14.0f, y + rh * 0.5f, 7.5f, chev_col, is_open ? open_t : 0.0f);
    }

    void fillCircleAA(float cx, float cy, float radius, ColorRGBA fill,
                      ColorRGBA border = {0, 0, 0, 0}, float border_w = 0.0f) {
        if (radius <= 0.5f) return;
        int xa = std::max(0, static_cast<int>(std::floor(cx - radius - border_w - 1.5f)));
        int xb = std::min(w - 1, static_cast<int>(std::ceil(cx + radius + border_w + 1.5f)));
        int ya = std::max(0, static_cast<int>(std::floor(cy - radius - border_w - 1.5f)));
        int yb = std::min(h - 1, static_cast<int>(std::ceil(cy + radius + border_w + 1.5f)));
        for (int py_i = ya; py_i <= yb; ++py_i) {
            float dy = (py_i + 0.5f) - cy;
            for (int px_i = xa; px_i <= xb; ++px_i) {
                float dx = (px_i + 0.5f) - cx;
                float d = std::sqrt(dx * dx + dy * dy) - radius;
                if (d >= 0.75f) continue;
                float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (fill.a > 0) {
                    blendPixel(px_i, py_i, fill.withAlpha(static_cast<uint8_t>(fill.a * cov)));
                }
                if (border_w > 0.05f && border.a > 0) {
                    float bd = std::fabs(d + 0.5f * border_w) - 0.5f * border_w;
                    if (bd < 0.75f) {
                        float bcov = std::clamp(0.5f - bd, 0.0f, 1.0f);
                        blendPixel(px_i, py_i, border.withAlpha(static_cast<uint8_t>(border.a * bcov)));
                    }
                }
            }
        }
    }

    void drawDashedLineAA(float x0, float y0, float x1, float y1, float thickness,
                          ColorRGBA col, float dash_len = 8.0f, float gap_len = 5.0f) {
        float dx = x1 - x0;
        float dy = y1 - y0;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < 1.0f) return;
        float ux = dx / dist;
        float uy = dy / dist;
        float step = std::max(2.0f, dash_len + gap_len);
        for (float t = 0.0f; t < dist; t += step) {
            float t1 = std::min(dist, t + dash_len);
            drawLineAA(x0 + ux * t, y0 + uy * t, x0 + ux * t1, y0 + uy * t1, thickness, col);
        }
    }

    void drawDashedRectAA(float x, float y, float rw, float rh, float thickness,
                          ColorRGBA col, float dash_len = 7.0f, float gap_len = 5.0f) {
        drawDashedLineAA(x, y, x + rw, y, thickness, col, dash_len, gap_len);
        drawDashedLineAA(x + rw, y, x + rw, y + rh, thickness, col, dash_len, gap_len);
        drawDashedLineAA(x + rw, y + rh, x, y + rh, thickness, col, dash_len, gap_len);
        drawDashedLineAA(x, y + rh, x, y, thickness, col, dash_len, gap_len);
    }
};

// ============================================================================
// 3D Perspective Highway Camera & Coordinate Projector (Continuous Zero-Jump)
// ============================================================================
struct HighwayProjector {
    float cx = 720.0f;
    float y_front = 796.0f;
    float y_far = 216.0f;
    float half_w_front = 412.0f; // 15 frets -> ~54.9 px per fret at z=0, clear of side panels
    float z_max = 8.0f;          // 8 beats (2 bars) lookahead
    float focal = 4.3f;
    float fret_start = 1.0f;     // continuous floating-point left-most fret
    float num_frets = 15.0f;     // default 15 frets visible [1..15] -> zero jumps for normal riffs
    int num_strings = 6;
    bool invert_strings = false;

    float scaleAt(float z) const {
        return focal / (focal + std::max(-0.35f, z));
    }

    float floorY(float z) const {
        float s = scaleAt(z);
        float s_far = focal / (focal + z_max);
        float t = (1.0f - s) / (1.0f - s_far);
        return y_front + (y_far - y_front) * t;
    }

    float halfW(float z) const {
        return half_w_front * scaleAt(z);
    }

    // Fret boundary wire X (slot_edge in 0..num_frets)
    float fretWireX(float slot_edge, float z) const {
        float hw = halfW(z);
        float u = std::clamp(slot_edge / std::max(1.0f, num_frets), 0.0f, 1.0f);
        return (cx - hw) + u * (2.0f * hw);
    }

    float slotForFret(float fret) const {
        return fret - fret_start;
    }

    float fretCenterX(float fret, float z) const {
        if (fret <= 0.0f) return cx;
        float rel = (fret - fret_start) + 0.5f;
        rel = std::clamp(rel, 0.25f, num_frets - 0.25f);
        return fretWireX(rel, z);
    }

    // Visual vertical lane index: 0 = top wire, num_strings-1 = bottom wire
    int stringToVisualLane(int str_idx) const {
        if (!invert_strings) {
            // Rocksmith default: Low E (string 0) at TOP, High e at BOTTOM
            return std::clamp(str_idx, 0, num_strings - 1);
        }
        // Standard Tab orientation: High e at TOP, Low E at BOTTOM
        return std::clamp((num_strings - 1) - str_idx, 0, num_strings - 1);
    }

    float stringSpacingFront() const {
        return (num_strings <= 4) ? 28.0f : 23.5f;
    }

    float stringY(int str_idx, float z) const {
        int lane = stringToVisualLane(str_idx);
        float s = scaleAt(z);
        float spacing = stringSpacingFront() * s;
        float bottom_pad = 18.0f * s;
        int from_bottom = (num_strings - 1) - lane;
        return floorY(z) - bottom_pad - static_cast<float>(from_bottom) * spacing;
    }
};

} // namespace

HighwayRenderer::~HighwayRenderer() {
    shutdownOpenGL();
}

HighwayRenderer::LetterboxRect HighwayRenderer::computeLetterboxRect(int viewport_w, int viewport_h) noexcept {
    const int vw = std::max(1, viewport_w);
    const int vh = std::max(1, viewport_h);
    const float sx = static_cast<float>(vw) / static_cast<float>(kDesignWidth);
    const float sy = static_cast<float>(vh) / static_cast<float>(kDesignHeight);
    const float scale = std::min(sx, sy);
    const int fw = std::clamp(static_cast<int>(std::lround(static_cast<float>(kDesignWidth) * scale)), 1, vw);
    const int fh = std::clamp(static_cast<int>(std::lround(static_cast<float>(kDesignHeight) * scale)), 1, vh);
    return LetterboxRect{(vw - fw) / 2, (vh - fh) / 2, fw, fh, scale};
}

bool HighwayRenderer::mapWindowToCanonical(float wx,
                                           float wy,
                                           int win_w,
                                           int win_h,
                                           float& out_cx,
                                           float& out_cy) noexcept {
    if (win_w <= 0 || win_h <= 0) {
        out_cx = -1000.0f;
        out_cy = -1000.0f;
        return false;
    }
    const LetterboxRect lb = computeLetterboxRect(win_w, win_h);
    if (wx < static_cast<float>(lb.x) || wx >= static_cast<float>(lb.x + lb.w) ||
        wy < static_cast<float>(lb.y) || wy >= static_cast<float>(lb.y + lb.h)) {
        out_cx = -1000.0f;
        out_cy = -1000.0f;
        return false;
    }
    out_cx = ((wx - static_cast<float>(lb.x)) / static_cast<float>(lb.w)) * static_cast<float>(kDesignWidth);
    out_cy = ((wy - static_cast<float>(lb.y)) / static_cast<float>(lb.h)) * static_cast<float>(kDesignHeight);
    return true;
}

std::string HighwayRenderer::midiToNoteName(int midi_note, bool prefer_flats) {
    static const char* kSharpNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    static const char* kFlatNames[12]  = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
    int clamped = std::clamp(midi_note, 0, 127);
    int pc = clamped % 12;
    int oct = (clamped / 12) - 1;
    return std::string(prefer_flats ? kFlatNames[pc] : kSharpNames[pc]) + std::to_string(oct);
}

std::string HighwayRenderer::formatPipeWireSourceLabel(std::string_view raw_label) {
    std::string s(raw_label);
    const std::string_view pw_pfx = "PIPEWIRE:";
    bool is_pw = false;
    if (raw_label.size() >= pw_pfx.size() && raw_label.substr(0, pw_pfx.size()) == pw_pfx) {
        is_pw = true;
        s = std::string(raw_label.substr(pw_pfx.size()));
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    }
    // Extract AUX channel token if present (e.g. "UMC404HD 192k Capture AUX2" or "capture_AUX1")
    auto aux_pos = s.find("AUX");
    if (aux_pos == std::string::npos) aux_pos = s.find("aux");
    std::string aux_tok;
    if (aux_pos != std::string::npos) {
        size_t end = aux_pos + 3;
        while (end < s.size() && std::isdigit(static_cast<unsigned char>(s[end]))) ++end;
        aux_tok = s.substr(aux_pos, end - aux_pos);
        for (char& c : aux_tok) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        }
    }
    if (is_pw || !aux_tok.empty()) {
        std::string dev;
        if (s.find("UMC404HD") != std::string::npos || s.find("umc404hd") != std::string::npos ||
            s.rfind("capture_", 0) == 0) {
            dev = "UMC404HD";
        } else {
            size_t sp = s.find(' ');
            dev = (sp != std::string::npos) ? s.substr(0, sp) : s;
            if (dev.size() > 12) dev.resize(12);
        }
        if (!aux_tok.empty()) {
            return dev + " | " + aux_tok;
        }
        return "PW: " + dev;
    }
    return s;
}

HighwayRenderer::UiRect HighwayRenderer::zoneBBarTileRect(int tile_idx, int num_loop_bars) noexcept {
    const int n = std::clamp(num_loop_bars, 1, 8);
    const int i = std::clamp(tile_idx, 0, n - 1);
    const float tiles_x0 = 244.0f;
    const float tiles_total_w = 888.0f;
    const float tile_gap = 10.0f;
    const float tile_w = (tiles_total_w - tile_gap * static_cast<float>(n - 1)) / static_cast<float>(n);
    return UiRect{tiles_x0 + static_cast<float>(i) * (tile_w + tile_gap), 80.0f, tile_w, 52.0f};
}

HighwayRenderer::UiRect HighwayRenderer::comperStarBtnRect(int row_idx) noexcept {
    const float ry = 242.0f + static_cast<float>(std::clamp(row_idx, 0, 5)) * 66.0f;
    return UiRect{384.0f, ry + 12.0f, 34.0f, 34.0f};
}

HighwayRenderer::UiRect HighwayRenderer::comperTrashBtnRect(int row_idx) noexcept {
    const float ry = 242.0f + static_cast<float>(std::clamp(row_idx, 0, 5)) * 66.0f;
    return UiRect{424.0f, ry + 12.0f, 34.0f, 34.0f};
}

HighwayRenderer::UiRect HighwayRenderer::comperCellRect(int row_idx, int bar_idx, int num_bars) noexcept {
    const int nb = std::clamp(num_bars, 1, 8);
    const int b = std::clamp(bar_idx, 0, nb - 1);
    const float ry = 242.0f + static_cast<float>(std::clamp(row_idx, 0, 5)) * 66.0f;
    const float gx0 = 472.0f;
    const float gw = 668.0f;
    const float gap = 8.0f;
    const float cw = (gw - gap * static_cast<float>(nb - 1)) / static_cast<float>(nb);
    return UiRect{gx0 + static_cast<float>(b) * (cw + gap), ry + 6.0f, cw, 48.0f};
}

std::string HighwayRenderer::friendlyAmpRigName(std::string_view rig_slug) {
    if (rig_slug == "guitar_cheerleader_punk") return "Cheerleader Punk";
    if (rig_slug == "guitar_crash_rock") return "Crash Rock";
    if (rig_slug == "guitar_clean_indie_sparkle") return "Indie Sparkle";
    if (rig_slug == "guitar_ambient_shimmer") return "Ambient Shimmer";
    if (rig_slug == "bass_pop_punk_pick") return "Pop-Punk Pick";
    if (rig_slug == "bass_warm_finger_pocket") return "Warm Finger";
    if (rig_slug == "bass_gritty_ampeg_drive") return "Ampeg Drive";
    if (rig_slug == "bass_sub_blend") return "Sub Blend";
    if (rig_slug.empty()) return "Ready";
    std::string out(rig_slug);
    for (char& c : out) {
        if (c == '_') c = ' ';
    }
    return out;
}

std::vector<HighwayRenderer::TuningPreset> HighwayRenderer::tuningPresetsForInstrument(bool is_bass) {
    if (is_bass) {
        return {
            {"e_std", "E Standard (EADG)", "E Standard (EADG)", {40, 45, 50, 55}},
            {"drop_d", "Drop D (DADG)", "Drop D (DADG)", {38, 45, 50, 55}},
            {"eb_std", "Eb Standard (Eb Ab Db Gb)", "Eb Standard", {39, 44, 49, 54}},
            {"d_std", "D Standard (DGCF)", "D Standard (DGCF)", {38, 43, 48, 53}},
        };
    }
    return {
        {"e_std", "E Standard (EADGBE)", "E Standard (EADGBE)", {40, 45, 50, 55, 59, 64}},
        {"drop_d", "Drop D (DADGBE)", "Drop D (DADGBE)", {38, 45, 50, 55, 59, 64}},
        {"eb_std", "Eb Standard (Half Down)", "Eb Standard", {39, 44, 49, 54, 58, 63}},
        {"d_std", "D Standard (DGCFAD)", "D Standard (DGCFAD)", {38, 43, 48, 53, 57, 62}},
        {"dadgad", "DADGAD (Open Dsus4)", "DADGAD", {38, 45, 50, 55, 57, 62}},
    };
}

std::string HighwayRenderer::tuningShortLabel(const RiffChart& chart) {
    const bool is_bass = (chart.instrument == "bass" || chart.strings == 4);
    const auto presets = tuningPresetsForInstrument(is_bass);
    for (const auto& p : presets) {
        if (chart.tuning == p.midi_notes) return p.short_label;
    }
    if (!chart.tuning.empty()) {
        std::string s = "Custom (";
        const bool flats = (chart.tuning[0] == 39 || chart.tuning[0] == 27 ||
                            chart.key.find('b') != std::string::npos);
        static const char* kPcS[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
        static const char* kPcF[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
        for (size_t i = 0; i < chart.tuning.size(); ++i) {
            int pc = ((chart.tuning[i] % 12) + 12) % 12;
            s += (flats ? kPcF[pc] : kPcS[pc]);
        }
        s += ")";
        return s;
    }
    return is_bass ? "E Standard (EADG)" : "E Standard (EADGBE)";
}

bool HighwayRenderer::applyTuningPreset(RiffChart& chart, std::string_view preset_id) {
    const bool is_bass = (chart.instrument == "bass" || chart.strings == 4);
    const auto presets = tuningPresetsForInstrument(is_bass);
    for (const auto& p : presets) {
        if (p.id == preset_id) {
            chart.tuning = p.midi_notes;
            for (auto& ev : chart.events) {
                ev.pitches.clear();
                for (int s = 0; s < chart.strings && s < static_cast<int>(ev.frets.size()); ++s) {
                    if (ev.frets[static_cast<size_t>(s)] >= 0) {
                        ev.pitches.push_back(chart.tuning[static_cast<size_t>(s)] + ev.frets[static_cast<size_t>(s)]);
                    }
                }
            }
            for (auto& ev : chart.full_difficulty_events) {
                ev.pitches.clear();
                for (int s = 0; s < chart.strings && s < static_cast<int>(ev.frets.size()); ++s) {
                    if (ev.frets[static_cast<size_t>(s)] >= 0) {
                        ev.pitches.push_back(chart.tuning[static_cast<size_t>(s)] + ev.frets[static_cast<size_t>(s)]);
                    }
                }
            }
            return true;
        }
    }
    return false;
}

std::string HighwayRenderer::activeAmpRigSlug(const HighwayHudState& state, bool is_bass) {
    if (!state.selected_amp_rig_override.empty()) return state.selected_amp_rig_override;
    if (!state.latest_amp_rig.empty()) return state.latest_amp_rig;
    return is_bass ? "bass_pop_punk_pick" : "guitar_cheerleader_punk";
}

HighwayRenderer::UiRect HighwayRenderer::selectTriggerRect(HighwayHudState::SelectId id) noexcept {
    switch (id) {
        case HighwayHudState::SelectId::Instrument:    return SelectHitboxes::kInstrument;
        case HighwayHudState::SelectId::Tuning:        return SelectHitboxes::kTuning;
        case HighwayHudState::SelectId::StringView:    return SelectHitboxes::kStringView;
        case HighwayHudState::SelectId::DropMode:      return SelectHitboxes::kDropMode;
        case HighwayHudState::SelectId::AmpRig:        return SelectHitboxes::kAmpRig;
        case HighwayHudState::SelectId::PracticeSpeed: return SelectHitboxes::kPracticeSpeed;
        case HighwayHudState::SelectId::Difficulty:    return SelectHitboxes::kDifficulty;
        case HighwayHudState::SelectId::ComperFilter:  return SelectHitboxes::kComperFilter;
        case HighwayHudState::SelectId::ComperSort:    return SelectHitboxes::kComperSort;
        case HighwayHudState::SelectId::TunerTuning:   return SelectHitboxes::kTunerTuning;
        case HighwayHudState::SelectId::None:
        default:                                       return UiRect{};
    }
}

std::vector<HighwayRenderer::SelectOption> HighwayRenderer::selectOptions(HighwayHudState::SelectId id,
                                                                          const RiffChart& chart,
                                                                          const HighwayHudState& state) {
    const bool is_bass = (chart.instrument == "bass" || chart.strings == 4);
    const int eff_spd = (state.active_speed_pct > 0) ? state.active_speed_pct : chart.speed_pct;
    switch (id) {
        case HighwayHudState::SelectId::Instrument:
            return {
                {"6-Str Guitar", "guitar", 6, !is_bass},
                {"4-Str Bass", "bass", 4, is_bass},
            };
        case HighwayHudState::SelectId::Tuning:
        case HighwayHudState::SelectId::TunerTuning: {
            std::vector<SelectOption> out;
            const auto presets = tuningPresetsForInstrument(is_bass);
            for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
                const auto& p = presets[static_cast<size_t>(i)];
                out.push_back(SelectOption{p.label, p.id, i, chart.tuning == p.midi_notes});
            }
            return out;
        }
        case HighwayHudState::SelectId::StringView:
            return {
                {"Rocksmith (E Top)", "rocksmith", 0, !state.invert_strings},
                {"Tablature (E Bot)", "tab", 1, state.invert_strings},
            };
        case HighwayHudState::SelectId::DropMode:
            return {
                {"Replace Loop Clip", "replace", 1, state.recomp_replace_mode},
                {"Layer New Clip", "layer", 0, !state.recomp_replace_mode},
            };
        case HighwayHudState::SelectId::AmpRig: {
            std::vector<SelectOption> out;
            out.push_back(SelectOption{"Auto Fit (Auditor)", "", 0, state.selected_amp_rig_override.empty()});
            if (is_bass) {
                const std::array<const char*, 4> slugs = {{
                    "bass_pop_punk_pick", "bass_warm_finger_pocket",
                    "bass_gritty_ampeg_drive", "bass_sub_blend"
                }};
                for (int i = 0; i < 4; ++i) {
                    out.push_back(SelectOption{friendlyAmpRigName(slugs[static_cast<size_t>(i)]),
                                               slugs[static_cast<size_t>(i)], i + 1,
                                               state.selected_amp_rig_override == slugs[static_cast<size_t>(i)]});
                }
            } else {
                const std::array<const char*, 4> slugs = {{
                    "guitar_cheerleader_punk", "guitar_crash_rock",
                    "guitar_clean_indie_sparkle", "guitar_ambient_shimmer"
                }};
                for (int i = 0; i < 4; ++i) {
                    out.push_back(SelectOption{friendlyAmpRigName(slugs[static_cast<size_t>(i)]),
                                               slugs[static_cast<size_t>(i)], i + 1,
                                               state.selected_amp_rig_override == slugs[static_cast<size_t>(i)]});
                }
            }
            return out;
        }
        case HighwayHudState::SelectId::PracticeSpeed: {
            const std::array<std::pair<int, const char*>, 7> spds = {{
                {50, "50%  Half Speed"},
                {65, "65%  Slow Drill"},
                {75, "75%  Practice"},
                {85, "85%  Tight Groove"},
                {95, "95%  Near Tempo"},
                {100, "100% Full Speed"},
                {110, "110% Push Tempo"},
            }};
            std::vector<SelectOption> out;
            out.reserve(spds.size());
            for (const auto& [pct, lbl] : spds) {
                out.push_back(SelectOption{lbl, std::to_string(pct), pct, std::abs(eff_spd - pct) <= 2});
            }
            return out;
        }
        case HighwayHudState::SelectId::Difficulty: {
            const std::array<const char*, 5> lvls = {{
                "1/5  Roots Only",
                "2/5  Essential",
                "3/5  Solid Riff",
                "4/5  Pro Voicings",
                "5/5  Master Full",
            }};
            std::vector<SelectOption> out;
            out.reserve(5);
            for (int i = 0; i < 5; ++i) {
                out.push_back(SelectOption{lvls[static_cast<size_t>(i)], std::to_string(i + 1), i + 1,
                                           chart.difficulty == (i + 1)});
            }
            return out;
        }
        case HighwayHudState::SelectId::ComperFilter:
            return {
                {"All Passes", "all", 0, state.comper_filter_mode == 0},
                {"Starred Only", "starred", 1, state.comper_filter_mode == 1},
                {"Clean (KEEP)", "clean", 2, state.comper_filter_mode == 2},
                {"Needs Redo", "redo", 3, state.comper_filter_mode == 3},
            };
        case HighwayHudState::SelectId::ComperSort:
            return {
                {"Pass Order", "pass", 0, state.comper_sort_mode == 0},
                {"Highest Tech", "tech", 1, state.comper_sort_mode == 1},
                {"Highest DI", "di", 2, state.comper_sort_mode == 2},
            };
        case HighwayHudState::SelectId::None:
        default:
            return {};
    }
}

HighwayRenderer::UiRect HighwayRenderer::selectMenuRect(HighwayHudState::SelectId id,
                                                        size_t option_count,
                                                        bool* out_opens_upward) noexcept {
    if (id == HighwayHudState::SelectId::None || option_count == 0) {
        if (out_opens_upward) *out_opens_upward = false;
        return UiRect{};
    }
    const UiRect trig = selectTriggerRect(id);
    const float row_h = 30.0f;
    const float pad = 6.0f;
    const float menu_h = pad * 2.0f + static_cast<float>(option_count) * row_h;
    const float menu_w = std::max(
        trig.w,
        (id == HighwayHudState::SelectId::Instrument) ? 166.0f
            : ((id == HighwayHudState::SelectId::Tuning || id == HighwayHudState::SelectId::TunerTuning)
                   ? 280.0f
                   : trig.w));
    float mx = std::clamp(trig.x, 12.0f, 1428.0f - menu_w);
    const bool force_up = (id == HighwayHudState::SelectId::Tuning ||
                           id == HighwayHudState::SelectId::StringView ||
                           id == HighwayHudState::SelectId::DropMode);
    bool open_up = force_up || (trig.y + trig.h + 6.0f + menu_h > 842.0f);
    float my = open_up ? std::max(12.0f, trig.y - 6.0f - menu_h) : (trig.y + trig.h + 6.0f);
    if (out_opens_upward) *out_opens_upward = open_up;
    return UiRect{mx, my, menu_w, menu_h};
}

HighwayRenderer::UiRect HighwayRenderer::selectOptionRect(HighwayHudState::SelectId id,
                                                          size_t option_count,
                                                          size_t option_idx) noexcept {
    const UiRect menu = selectMenuRect(id, option_count, nullptr);
    const float row_h = 30.0f;
    const float pad = 6.0f;
    return UiRect{menu.x + 5.0f, menu.y + pad + static_cast<float>(option_idx) * row_h + 1.0f,
                  menu.w - 10.0f, row_h - 2.0f};
}

void HighwayRenderer::updateUiAnimations(const RiffChart& /*chart*/,
                                         HighwayHudState& state,
                                         double dt_sec,
                                         bool snap) noexcept {
    auto& a = state.ui_anim;
    const int active_mode = state.show_help_overlay ? 3
                            : (state.tuner_focus ? 2
                            : (state.show_comper_overlay ? 1 : 0));
    const UiRect target_seg = (active_mode == 3) ? HeaderHitboxes::kModeKeys
                              : (active_mode == 2) ? HeaderHitboxes::kModeTuner
                              : (active_mode == 1) ? HeaderHitboxes::kModeComper
                              : HeaderHitboxes::kModeHighway;

    const float tgt_prac = state.practice_mode ? 1.0f : 0.0f;
    const float tgt_wait = state.wait_for_note ? 1.0f : 0.0f;
    const float tgt_loop = state.is_looping ? 1.0f : 0.0f;
    const float tgt_drop = (state.open_select != HighwayHudState::SelectId::None) ? 1.0f : 0.0f;
    const float tgt_comp = state.show_comper_overlay ? 1.0f : 0.0f;
    const float tgt_tun = state.tuner_focus ? 1.0f : 0.0f;
    const float tgt_help = state.show_help_overlay ? 1.0f : 0.0f;
    const float tgt_di = static_cast<float>(std::clamp((state.input_peak_dbfs + 48.0) / 48.0, 0.0, 1.0));
    const float tgt_cents = static_cast<float>(std::clamp(state.detected_cents, -50.0, 50.0));
    const float tgt_bend = static_cast<float>(std::clamp(state.active_bend_cents, 0.0, 300.0));

    if (state.open_select != HighwayHudState::SelectId::None) {
        if (a.animating_select != state.open_select) {
            a.animating_select = state.open_select;
            if (!snap) a.dropdown_open_t = 0.0f;
        }
    }

    if (snap || !a.initialized) {
        a.initialized = true;
        a.mode_pill_x = target_seg.x;
        a.mode_pill_w = target_seg.w;
        a.practice_switch_t = tgt_prac;
        a.wait_switch_t = tgt_wait;
        a.loop_switch_t = tgt_loop;
        a.dropdown_open_t = tgt_drop;
        a.animating_select = state.open_select;
        a.comper_modal_t = tgt_comp;
        a.tuner_modal_t = tgt_tun;
        a.help_modal_t = tgt_help;
        a.smooth_di_bar_norm = tgt_di;
        a.smooth_tuner_cents = tgt_cents;
        a.smooth_bend_cents = tgt_bend;
        a.hover_glow_t = (a.hovered_widget_id != 0) ? 1.0f : 0.0f;
        return;
    }

    const float dt = static_cast<float>(std::clamp(dt_sec, 0.001, 0.08));
    auto expApproach = [dt](float& cur, float tgt, float rate, float eps = 0.002f) {
        const float k = 1.0f - std::exp(-dt * rate);
        cur += (tgt - cur) * k;
        if (std::fabs(tgt - cur) < eps) cur = tgt;
    };

    expApproach(a.mode_pill_x, target_seg.x, 18.0f, 0.25f);
    expApproach(a.mode_pill_w, target_seg.w, 18.0f, 0.25f);
    expApproach(a.practice_switch_t, tgt_prac, 18.0f);
    expApproach(a.wait_switch_t, tgt_wait, 18.0f);
    expApproach(a.loop_switch_t, tgt_loop, 18.0f);
    expApproach(a.dropdown_open_t, tgt_drop, 22.0f);
    if (state.open_select == HighwayHudState::SelectId::None && a.dropdown_open_t <= 0.005f) {
        a.animating_select = HighwayHudState::SelectId::None;
    }
    expApproach(a.comper_modal_t, tgt_comp, 18.0f);
    expApproach(a.tuner_modal_t, tgt_tun, 18.0f);
    expApproach(a.help_modal_t, tgt_help, 18.0f);
    expApproach(a.smooth_di_bar_norm, tgt_di, (tgt_di > a.smooth_di_bar_norm) ? 28.0f : 10.0f);
    expApproach(a.smooth_tuner_cents, tgt_cents, 16.0f, 0.05f);
    expApproach(a.smooth_bend_cents, tgt_bend, 18.0f, 0.2f);
    expApproach(a.hover_glow_t, (a.hovered_widget_id != 0) ? 1.0f : 0.0f, 16.0f);
}

bool HighwayRenderer::hasActiveUiAnimations(const HighwayHudState& state) noexcept {
    const auto& a = state.ui_anim;
    if (!a.initialized) return true;
    const int active_mode = state.show_help_overlay ? 3
                            : (state.tuner_focus ? 2
                            : (state.show_comper_overlay ? 1 : 0));
    const UiRect target_seg = (active_mode == 3) ? HeaderHitboxes::kModeKeys
                              : (active_mode == 2) ? HeaderHitboxes::kModeTuner
                              : (active_mode == 1) ? HeaderHitboxes::kModeComper
                              : HeaderHitboxes::kModeHighway;
    if (std::fabs(a.mode_pill_x - target_seg.x) > 0.3f) return true;
    if (std::fabs(a.practice_switch_t - (state.practice_mode ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.wait_switch_t - (state.wait_for_note ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.loop_switch_t - (state.is_looping ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.dropdown_open_t - (state.open_select != HighwayHudState::SelectId::None ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.comper_modal_t - (state.show_comper_overlay ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.tuner_modal_t - (state.tuner_focus ? 1.0f : 0.0f)) > 0.004f) return true;
    if (std::fabs(a.help_modal_t - (state.show_help_overlay ? 1.0f : 0.0f)) > 0.004f) return true;
    return false;
}

void HighwayRenderer::updateSmoothFretCamera(const RiffChart& chart,
                                             HighwayHudState& state,
                                             double dt_sec,
                                             bool snap) {
    // 6-bar (24-beat) phrase lookahead eliminates fret-to-fret camera jitter completely
    HandBox cur_hb = chart.activeHandBoxAtBeat(state.current_beat);
    int min_f = 99;
    int max_f = 0;

    for (const auto& ev : chart.events) {
        double dz = ev.beat - state.current_beat;
        if (dz >= -0.5 && dz <= 24.0) {
            for (int f : ev.frets) {
                if (f > 0) {
                    min_f = std::min(min_f, f);
                    max_f = std::max(max_f, f);
                }
            }
            if (ev.slide_to_fret > 0) {
                min_f = std::min(min_f, ev.slide_to_fret);
                max_f = std::max(max_f, ev.slide_to_fret);
            }
        }
    }
    if (cur_hb.fret > 0 && state.current_beat >= cur_hb.start_beat - 0.5 &&
        state.current_beat <= cur_hb.end_beat + 0.5) {
        min_f = std::min(min_f, cur_hb.fret);
        max_f = std::max(max_f, cur_hb.fret + std::max(1, cur_hb.span) - 1);
    }
    if (min_f > max_f) {
        min_f = 1;
        max_f = 12;
    }

    double target_start = 1.0;
    double target_span = 15.0;

    if (max_f <= 15) {
        // Default home lock: frets [1..15] stay 100% motionless for chords & riffs!
        target_start = 1.0;
        target_span = 15.0;
    } else {
        target_span = std::clamp(static_cast<double>(max_f - min_f + 4), 15.0, 17.0);
        if (!snap && state.cam_initialized &&
            static_cast<double>(min_f) >= state.cam_fret_start + 0.5 &&
            static_cast<double>(max_f) <= state.cam_fret_start + state.cam_num_frets - 1.2) {
            // Hysteresis deadzone: upcoming phrase already fits cleanly -> zero movement
            target_start = state.cam_fret_start;
            target_span = state.cam_num_frets;
        } else {
            double mid = 0.5 * static_cast<double>(min_f + max_f);
            double centered = mid - 0.5 * target_span + 0.5;
            double ensure_max = static_cast<double>(max_f) - target_span + 2.0;
            double desired = std::max(centered, ensure_max);
            target_start = std::clamp(desired, 1.0, std::max(1.0, 25.0 - target_span));
        }
    }

    if (snap || !state.cam_initialized) {
        state.cam_fret_start = target_start;
        state.cam_num_frets = target_span;
        state.cam_initialized = true;
        return;
    }

    double dt = std::clamp(dt_sec, 0.0, 0.1);
    double alpha = 1.0 - std::exp(-dt * 3.5);
    double max_step = 6.0 * dt;

    double d_start = (target_start - state.cam_fret_start) * alpha;
    d_start = std::clamp(d_start, -max_step, max_step);
    state.cam_fret_start += d_start;
    if (std::fabs(target_start - state.cam_fret_start) < 0.005) {
        state.cam_fret_start = target_start;
    }

    double d_span = (target_span - state.cam_num_frets) * alpha;
    d_span = std::clamp(d_span, -max_step, max_step);
    state.cam_num_frets += d_span;
    if (std::fabs(target_span - state.cam_num_frets) < 0.005) {
        state.cam_num_frets = target_span;
    }
}

void HighwayRenderer::renderToRgbaBuffer(int width,
                                         int height,
                                         const RiffChart& chart,
                                         const HighwayHudState& state,
                                         const OmarchyTheme& theme,
                                         std::vector<uint8_t>& out_rgba) {
    width = std::max(64, width);
    height = std::max(64, height);
    const size_t out_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (out_rgba.size() != out_bytes) {
        out_rgba.resize(out_bytes);
    }

    // Render at canonical 1440x900 design grid scaled proportionally if window is resized
    std::vector<uint8_t> design_buf;
    const bool direct_1440 = (width == 1440 && height == 900);
    if (!direct_1440) {
        design_buf.resize(1440u * 900u * 4u);
    }

    Canvas cv;
    cv.w = 1440;
    cv.h = 900;
    cv.px = direct_1440 ? out_rgba.data() : design_buf.data();

    const int n_strings = (chart.instrument == "bass" || chart.strings == 4) ? 4 : 6;
    const double eff_bpm = (state.live_bpm > 1.0) ? state.live_bpm : chart.bpm;
    const int eff_spd_pct = (state.active_speed_pct > 0) ? state.active_speed_pct : chart.speed_pct;
    const bool in_practice = state.practice_mode || (eff_spd_pct <= 96);

    // 1. Cached 1440x900 Studio Atmospheric Backdrop (memcpy in ~0.12 ms vs ~1.9M pixel ops!)
    const uint32_t theme_sig =
        (static_cast<uint32_t>(theme.bg_deep.r) << 24) ^
        (static_cast<uint32_t>(theme.bg_deep.g) << 16) ^
        (static_cast<uint32_t>(theme.accent.r) << 8) ^
        static_cast<uint32_t>(theme.warm.b);
    if (bg_cache_rgba_.size() != 1440u * 900u * 4u ||
        bg_cache_theme_mtime_ != theme.loaded_mtime ||
        bg_cache_theme_sig_ != theme_sig) {
        bg_cache_rgba_.resize(1440u * 900u * 4u);
        Canvas bg_cv{1440, 900, bg_cache_rgba_.data()};
        ColorRGBA bg_top = ColorRGBA::lerp(theme.bg_deep, ColorRGBA{16, 24, 44, 255}, 0.45f);
        ColorRGBA bg_bot = theme.bg_deep;
        bg_cv.fillVerticalGradient(0, 0, 1440, 900, bg_top, bg_bot);
        bg_cv.fillRadialGlow(720.0f, 225.0f, 440.0f, 165.0f, theme.accent, 0.22f);
        bg_cv.fillRadialGlow(720.0f, 760.0f, 520.0f, 140.0f, theme.warm, 0.10f);
        bg_cache_theme_mtime_ = theme.loaded_mtime;
        bg_cache_theme_sig_ = theme_sig;
    }
    std::memcpy(cv.px, bg_cache_rgba_.data(), bg_cache_rgba_.size());

    // Use smooth continuous camera window (default locked [1..15] with hysteresis for high solos)
    HandBox cur_hb = chart.activeHandBoxAtBeat(state.current_beat);
    double cam_start = state.cam_fret_start;
    double cam_span = state.cam_num_frets;
    if (!state.cam_initialized) {
        HighwayHudState tmp_cam = state;
        updateSmoothFretCamera(chart, tmp_cam, 0.0, true);
        cam_start = tmp_cam.cam_fret_start;
        cam_span = tmp_cam.cam_num_frets;
    }

    HighwayProjector proj;
    proj.num_strings = n_strings;
    proj.fret_start = static_cast<float>(std::clamp(cam_start, 1.0, 20.0));
    proj.num_frets = static_cast<float>(std::clamp(cam_span, 12.0, 18.0));
    proj.invert_strings = state.invert_strings;

    // Resolve settled UI animation state when rendering static offscreen frames without prior updateUiAnimations()
    HighwayHudState::UiAnimState anim = state.ui_anim;
    if (!anim.initialized) {
        HighwayHudState tmp_anim = state;
        updateUiAnimations(chart, tmp_anim, 0.0, true);
        anim = tmp_anim.ui_anim;
    }

    const bool any_modal_open = state.show_comper_overlay || state.tuner_focus || state.show_help_overlay;
    auto isHovered = [&](const UiRect& r) -> bool {
        if (state.open_select != HighwayHudState::SelectId::None) return false;
        return r.contains(state.mouse_x, state.mouse_y);
    };
    auto isHoveredInMain = [&](const UiRect& r) -> bool {
        if (any_modal_open || state.open_select != HighwayHudState::SelectId::None) return false;
        return r.contains(state.mouse_x, state.mouse_y);
    };
    auto selectOpenT = [&](HighwayHudState::SelectId id) -> float {
        return (anim.animating_select == id) ? anim.dropdown_open_t : 0.0f;
    };

    // ========================================================================
    // ZONE A: Apple-Style Glass Header Toolbar (y: 12..64, zero text clipping)
    // ========================================================================
    cv.fillGlassCard(20.0f, 12.0f, 1400.0f, 52.0f, 12.0f,
                     theme.bg_panel.withAlpha(242), theme.border_subtle, 1.1f, 0.0f, 34);

    // Brand badge pill
    cv.fillGlassCard(30.0f, 20.0f, 106.0f, 36.0f, 9.0f,
                     theme.accent.withAlpha(235), theme.accent.brighten(1.25f), 1.0f, 0.0f, 55);
    cv.drawTextCentered(83, 32, 98, "NOVA RIFF", ColorRGBA{255, 255, 255, 255}, 1, true);

    // Instrument Select Dropdown (replaces static badge -> instant 6-Str Guitar / 4-Str Bass switch!)
    {
        const auto& ir = SelectHitboxes::kInstrument;
        const bool iopen = (state.open_select == HighwayHudState::SelectId::Instrument);
        ColorRGBA inst_col = (n_strings == 4) ? theme.cyan : theme.warm;
        cv.drawSelectControl(ir.x, ir.y, ir.w, ir.h,
                             (n_strings == 4) ? "4-Str Bass" : "6-Str Guitar",
                             inst_col.brighten(1.28f), inst_col, theme,
                             iopen, isHovered(ir), selectOpenT(HighwayHudState::SelectId::Instrument),
                             inst_col);
    }

    // Two-Line Apple Song Title & Live Musical Metadata (Speed % pinned separately -> never clipped!)
    {
        cv.drawTextClipped(322, 19, 440, chart.title, theme.fg_primary, 1, true);
        char meta_buf[160];
        std::string sec_name = chart.sectionNameAtBeat(state.current_beat);
        std::snprintf(meta_buf, sizeof(meta_buf), "KEY %s  |  %.1f BPM  |  %s",
                      chart.key.c_str(), eff_bpm, sec_name.c_str());
        cv.drawTextClipped(322, 39, 374, meta_buf,
                           in_practice ? theme.warn.brighten(1.2f) : theme.fg_muted, 1, false);
        char spd_pill[16];
        std::snprintf(spd_pill, sizeof(spd_pill), "%d%%", eff_spd_pct);
        ColorRGBA scol = in_practice ? theme.warn : theme.accent;
        cv.fillRoundedRect(704.0f, 36.0f, 56.0f, 18.0f, 5.0f,
                           scol.withAlpha(in_practice ? 64 : 38), scol.withAlpha(190), 1.0f);
        cv.drawTextCentered(732, 39, 50, spd_pill, scol.brighten(1.32f), 1, true);
    }

    // Apple-Style Sliding Segmented Mode Control (Highway | Comper | Tuner | Keys)
    {
        const auto& trk = HeaderHitboxes::kModeTrack;
        cv.fillRoundedRect(trk.x, trk.y, trk.w, trk.h, 10.0f,
                           ColorRGBA{9, 13, 24, 240}, theme.border_subtle, 1.0f);

        const int active_mode = state.show_help_overlay ? 3
                                : (state.tuner_focus ? 2
                                : (state.show_comper_overlay ? 1 : 0));
        // Smooth 60fps sliding active indicator pill
        cv.fillGlassCard(anim.mode_pill_x, 23.0f, anim.mode_pill_w, 30.0f, 7.5f,
                         theme.accent.withAlpha(88), theme.accent.brighten(1.2f), 1.2f, 0.0f, 52);

        const std::array<std::pair<UiRect, const char*>, 4> segs = {{
            {HeaderHitboxes::kModeHighway, "Highway"},
            {HeaderHitboxes::kModeComper,  "Comper"},
            {HeaderHitboxes::kModeTuner,   "Tuner"},
            {HeaderHitboxes::kModeKeys,    "Keys"},
        }};
        for (int i = 0; i < 4; ++i) {
            const auto& [sr, lbl] = segs[static_cast<size_t>(i)];
            const bool is_act = (i == active_mode);
            const bool is_hov = isHovered(sr);
            if (!is_act && is_hov) {
                cv.fillRoundedRect(sr.x + 1.0f, sr.y + 1.0f, sr.w - 2.0f, sr.h - 2.0f, 6.5f,
                                   ColorRGBA{255, 255, 255, 18});
            }
            ColorRGBA tc = is_act ? ColorRGBA{255, 255, 255, 255}
                                  : (is_hov ? theme.fg_primary : theme.fg_muted);
            cv.drawTextCentered(static_cast<int>(sr.x + 0.5f * sr.w), static_cast<int>(sr.y + 9.0f),
                                static_cast<int>(sr.w - 8.0f), lbl, tc, 1, is_act);
        }
    }

    // Play / Pause Primary Transport Button
    {
        const auto& pb = HeaderHitboxes::kPlayPauseBtn;
        const bool hov = isHovered(pb);
        ColorRGBA pcol = state.is_playing ? theme.ok : theme.accent;
        cv.fillGlassCard(pb.x, pb.y, pb.w, pb.h, 9.0f,
                         pcol.withAlpha(state.is_playing ? 54 : 38),
                         pcol.withAlpha(hov ? 245 : 195), 1.2f, hov ? 0.8f : 0.0f, 38);
        cv.drawPlayPauseIcon(pb.x + 20.0f, pb.y + 18.0f, 11.0f, pcol.brighten(1.3f), state.is_playing);
        cv.drawTextClipped(static_cast<int>(pb.x + 34.0f), static_cast<int>(pb.y + 12.0f), 58,
                           state.is_playing ? "PAUSE" : "PLAY",
                           ColorRGBA{248, 250, 252, 255}, 1, true);
    }

    // Loop Quick Toggle Pill
    {
        const auto& lb = HeaderHitboxes::kLoopBtn;
        const bool hov = isHovered(lb);
        ColorRGBA lcol = state.is_looping ? theme.cyan : theme.fg_muted;
        cv.fillGlassCard(lb.x, lb.y, lb.w, lb.h, 9.0f,
                         state.is_looping ? theme.cyan.withAlpha(42) : theme.bg_panel_elev,
                         state.is_looping ? theme.cyan.withAlpha(195) : theme.border_subtle,
                         1.1f, hov ? 0.8f : 0.0f, 30);
        cv.fillCircleAA(lb.x + 15.0f, lb.y + 18.0f, 4.0f,
                        state.is_looping ? theme.cyan.brighten(1.25f) : theme.fg_muted.withAlpha(120));
        cv.drawTextClipped(static_cast<int>(lb.x + 26.0f), static_cast<int>(lb.y + 12.0f), 46,
                           "LOOP", state.is_looping ? lcol.brighten(1.28f) : theme.fg_muted, 1, state.is_looping);
    }

    // Top-Right Close Window Button [X] (x: 1370..1410, y: 20..56)
    {
        const auto& xb = HeaderHitboxes::kCloseBtn;
        const bool hov = isHovered(xb);
        cv.fillGlassCard(xb.x, xb.y, xb.w, xb.h, 9.0f,
                         theme.danger.withAlpha(hov ? 130 : 54),
                         theme.danger.withAlpha(hov ? 255 : 195), 1.2f, hov ? 0.9f : 0.0f, 36);
        cv.drawLineAA(1383.0f, 31.0f, 1397.0f, 45.0f, 2.2f, ColorRGBA{248, 250, 252, 250});
        cv.drawLineAA(1397.0f, 31.0f, 1383.0f, 45.0f, 2.2f, ColorRGBA{248, 250, 252, 250});
    }

    // ========================================================================
    // ZONE B: Bar Mastery & Auto-Comp Strip (y: 72..140, x: 20..1420)
    // ========================================================================
    cv.fillGlassCard(20.0f, 72.0f, 1400.0f, 68.0f, 12.0f,
                     theme.bg_panel.withAlpha(240), theme.border_subtle, 1.1f, 0.0f, 28);

    int bpb = std::max(1, chart.beats_per_bar);
    int loop_bar_start = chart.beatToBarNumber(state.loop_start_beat);
    int loop_bar_end = std::max(loop_bar_start, chart.beatToBarNumber(std::max(state.loop_start_beat, state.loop_end_beat - 0.01)));
    int num_loop_bars = std::clamp(loop_bar_end - loop_bar_start + 1, 1, 8);

    // Left Loop & Pass summary (x: 34..238 -> fits 2-digit bars like "BARS 17-24 | PASS #12")
    const int disp_end_bar = loop_bar_start + num_loop_bars - 1;
    char loop_hdr[64];
    if (loop_bar_start >= 100 || disp_end_bar >= 100) {
        std::snprintf(loop_hdr, sizeof(loop_hdr), "B%d-%d | PASS #%d",
                      loop_bar_start, disp_end_bar, std::max(1, state.current_pass));
    } else {
        std::snprintf(loop_hdr, sizeof(loop_hdr), "BARS %d-%d | PASS #%d",
                      loop_bar_start, disp_end_bar, std::max(1, state.current_pass));
    }
    cv.drawTextClipped(34, 85, 204, loop_hdr, theme.fg_primary, 1, true);

    const bool has_comp_data = (state.comp_score_pct > 0.01) || !state.comp_passes.empty() || !state.bar_audits.empty();
    char comp_hdr[64];
    if (has_comp_data) {
        std::snprintf(comp_hdr, sizeof(comp_hdr), "AUTO-COMP: %.1f%%", state.comp_score_pct);
    } else {
        std::snprintf(comp_hdr, sizeof(comp_hdr), "AUTO-COMP: --%%");
    }
    cv.drawTextClipped(34, 107, 204, comp_hdr,
                       has_comp_data ? theme.ok.brighten(1.18f) : theme.fg_muted, 1, has_comp_data);
    cv.fillRoundedRect(34.0f, 124.0f, 192.0f, 5.0f, 2.5f, ColorRGBA{10, 15, 28, 225});
    if (has_comp_data) {
        cv.fillRoundedRect(34.0f, 124.0f,
                           192.0f * static_cast<float>(std::clamp(state.comp_score_pct / 100.0, 0.04, 1.0)),
                           5.0f, 2.5f, theme.ok);
    }

    // Bar Mastery Tiles (x: 244..1132, computed via zoneBBarTileRect)
    int cur_bar_num = chart.beatToBarNumber(state.current_beat);

    auto findAuditForTile = [&](int tile_idx, double bar_beat0) -> const RiffBarAudit* {
        for (const auto& ba : state.bar_audits) {
            if (ba.end_beat > ba.start_beat + 0.1 &&
                bar_beat0 >= ba.start_beat - 0.15 && bar_beat0 < ba.end_beat - 0.15) {
                return &ba;
            }
        }
        for (const auto& ba : state.bar_audits) {
            if (ba.bar_index == tile_idx) {
                return &ba;
            }
        }
        return nullptr;
    };

    auto auditVerdictColor = [&](std::string_view v) -> ColorRGBA {
        if (v == "REDO_PUNCH_IN") return theme.danger;
        if (v == "TIGHTEN") return theme.warn;
        return theme.ok;
    };

    auto auditShortLabel = [&](std::string_view v) -> const char* {
        if (v == "REDO_PUNCH_IN") return "REDO";
        if (v == "TIGHTEN") return "TIGHT";
        return "KEEP";
    };

    for (int i = 0; i < num_loop_bars; ++i) {
        int bnum = loop_bar_start + i;
        UiRect tr = zoneBBarTileRect(i, num_loop_bars);
        float tx = tr.x;
        float tile_w_cur = tr.w;
        double bar_beat0 = state.loop_start_beat + static_cast<double>(i * bpb);
        const RiffBarAudit* ba = findAuditForTile(i, bar_beat0);

        double pct = 0.0;
        bool locked = false;
        auto it = chart.bar_mastery.find(bnum);
        if (it != chart.bar_mastery.end()) {
            pct = it->second.score_pct;
            locked = it->second.locked;
        }
        bool is_cur_bar = (bnum == cur_bar_num);
        bool hov = isHoveredInMain(tr);

        ColorRGBA badge_col = ba ? auditVerdictColor(ba->verdict)
                                 : (locked ? theme.ok : (pct >= 70.0 ? theme.warn : theme.fg_muted));
        ColorRGBA tile_bg = is_cur_bar ? theme.bg_panel_elev.brighten(1.22f) : theme.bg_panel_elev;
        ColorRGBA tile_border = is_cur_bar ? theme.accent : badge_col.withAlpha(185);

        cv.fillGlassCard(tx, 80.0f, tile_w_cur, 52.0f, 9.0f, tile_bg, tile_border,
                         is_cur_bar ? 1.8f : 1.15f, hov ? 0.8f : 0.0f, 28);

        // Progress bar inside bottom of tile
        const bool compact_tile = (tile_w_cur < 138.0f);
        float bar_inner_w = std::max(8.0f, tile_w_cur - 16.0f);
        float bar_y = compact_tile ? 121.0f : 118.0f;
        float bar_h = compact_tile ? 5.0f : 6.0f;
        cv.fillRoundedRect(tx + 8.0f, bar_y, bar_inner_w, bar_h, 2.5f, ColorRGBA{10, 15, 28, 225});
        double bar_pct_val = (pct > 0.01) ? pct : (ba ? static_cast<double>(ba->technique_score) : 0.0);
        if (bar_pct_val > 0.01) {
            float fill_w = bar_inner_w * static_cast<float>(std::clamp(bar_pct_val / 100.0, 0.04, 1.0));
            cv.fillRoundedRect(tx + 8.0f, bar_y, fill_w, bar_h, 2.5f, badge_col);
        }

        if (compact_tile) {
            // 2-row compact layout for 6-8 bar loops (zero "B.." truncation!)
            char b_num_lbl[16];
            std::snprintf(b_num_lbl, sizeof(b_num_lbl), "B%d", bnum);
            cv.drawTextClipped(static_cast<int>(tx + 7.0f), 86, 38,
                               b_num_lbl, locked ? badge_col.brighten(1.22f) : theme.fg_primary, 1, true);

            if (ba) {
                ColorRGBA vcol = auditVerdictColor(ba->verdict);
                float pw = std::min(52.0f, tile_w_cur - 44.0f);
                cv.fillRoundedRect(tx + tile_w_cur - pw - 5.0f, 83.0f, pw, 17.0f, 4.0f,
                                   vcol.withAlpha(64), vcol.brighten(1.18f), 1.0f);
                cv.drawTextCentered(static_cast<int>(tx + tile_w_cur - 0.5f * pw - 5.0f), 86,
                                    static_cast<int>(pw - 2.0f), auditShortLabel(ba->verdict),
                                    vcol.brighten(1.32f), 1, false);
                char sc_lbl[24];
                std::snprintf(sc_lbl, sizeof(sc_lbl), "%.0f%%", static_cast<double>(ba->technique_score));
                cv.drawTextClipped(static_cast<int>(tx + 7.0f), 104, static_cast<int>(tile_w_cur - 14.0f),
                                   sc_lbl, theme.fg_muted.brighten(1.2f), 1, false);
            } else if (pct > 0.01) {
                char st_lbl[16];
                std::snprintf(st_lbl, sizeof(st_lbl), "%s", locked ? "LOCK" : "WORK");
                cv.drawTextClipped(static_cast<int>(tx + tile_w_cur - 41.0f), 86, 38,
                                   st_lbl, locked ? theme.ok.brighten(1.22f) : theme.warn.brighten(1.2f), 1, false);
                char sc_lbl[24];
                std::snprintf(sc_lbl, sizeof(sc_lbl), "%.0f%%", pct);
                cv.drawTextClipped(static_cast<int>(tx + 7.0f), 104, static_cast<int>(tile_w_cur - 14.0f),
                                   sc_lbl, theme.fg_primary, 1, false);
            } else {
                cv.drawTextClipped(static_cast<int>(tx + 7.0f), 104, static_cast<int>(tile_w_cur - 14.0f),
                                   "--%", theme.fg_muted, 1, false);
            }
        } else {
            char b_label[64];
            if (ba) {
                std::snprintf(b_label, sizeof(b_label), "B%d  %.0f", bnum, static_cast<double>(ba->technique_score));
            } else if (pct > 0.01) {
                std::snprintf(b_label, sizeof(b_label), "B%d  %.0f%% %s",
                              bnum, pct, locked ? "LOCK" : "WORK");
            } else {
                std::snprintf(b_label, sizeof(b_label), "B%d  --%%", bnum);
            }
            int label_max_w = ba ? static_cast<int>(tile_w_cur - 70.0f) : static_cast<int>(tile_w_cur - 34.0f);
            cv.drawTextClipped(static_cast<int>(tx + 10.0f), 93, std::max(24, label_max_w),
                               b_label, locked ? badge_col.brighten(1.22f) : theme.fg_primary, 1, true);

            if (ba && tile_w_cur >= 92.0f) {
                ColorRGBA vcol = auditVerdictColor(ba->verdict);
                float pw = 54.0f;
                cv.fillRoundedRect(tx + tile_w_cur - pw - 6.0f, 87.0f, pw, 20.0f, 5.0f,
                                   vcol.withAlpha(62), vcol.brighten(1.18f), 1.1f);
                cv.drawTextCentered(static_cast<int>(tx + tile_w_cur - 0.5f * pw - 6.0f), 91,
                                    static_cast<int>(pw - 4.0f), auditShortLabel(ba->verdict),
                                    vcol.brighten(1.32f), 1, false);
            } else if (locked && tile_w_cur >= 115.0f) {
                cv.drawCheckIcon(tx + tile_w_cur - 18.0f, 100.0f, 11.0f, theme.ok.brighten(1.22f));
            }
        }
    }

    // Right Primary Clickable Drop-Comp Action Button (x: 1146..1406)
    {
        const auto& db = HeaderHitboxes::kDropCompBtn;
        const bool hov = isHovered(db);
        cv.fillGlassCard(db.x, db.y, db.w, db.h, 10.0f,
                         theme.warm.withAlpha(hov ? 92 : 58), theme.warm.brighten(1.1f), 1.4f,
                         hov ? 0.7f : 0.0f, 44);
        cv.drawTextCentered(1276, 92, 244, "DROP COMP TO DAW  [C]", ColorRGBA{255, 245, 236, 255}, 1, true);
        cv.drawTextCentered(1276, 110, 244,
                            state.recomp_replace_mode ? "Mode: Replace Loop Clip" : "Mode: Layer New Clip",
                            theme.warm.brighten(1.35f), 1, false);
    }

    // ========================================================================
    // ZONE C: Left Studio Telemetry & Rig Setup Column (x: 20..268, y: 156..842)
    // ========================================================================
    // Card 1: Live Cents Tuner & Bend Gauge (y: 156..430, h=274)
    cv.fillGlassCard(20.0f, 156.0f, 248.0f, 274.0f, 12.0f,
                     theme.bg_panel.withAlpha(240),
                     state.tuner_focus ? theme.accent : theme.border_subtle,
                     state.tuner_focus ? 1.8f : 1.1f, 0.0f, 30);
    cv.drawTextClipped(34, 169, 154, "LIVE TUNER", theme.fg_muted, 1, false);

    // Clickable [EXPAND] pill to open Full Precision Chromatic Tuner View
    {
        const auto& eb = PracticeHitboxes::kTunerExpandBtn;
        const bool hov = isHoveredInMain(eb);
        cv.fillGlassCard(eb.x, eb.y, eb.w, eb.h, 6.0f,
                         state.tuner_focus ? theme.accent.withAlpha(88) : theme.bg_panel_elev,
                         state.tuner_focus ? theme.accent.brighten(1.2f) : theme.border_subtle,
                         1.0f, hov ? 0.85f : 0.0f, 26);
        cv.drawTextCentered(static_cast<int>(eb.x + 0.5f * eb.w), static_cast<int>(eb.y + 5.0f),
                            static_cast<int>(eb.w - 4.0f), "FOCUS",
                            state.tuner_focus ? ColorRGBA{255, 255, 255, 255} : theme.accent.brighten(1.25f), 1, false);
    }

    // Detected Note Big Readout (honor flat enharmonics for Eb/flat keys & tunings)
    const bool prefer_flats =
        (chart.key.find('b') != std::string::npos) ||
        chart.key == "F" || chart.key == "Dm" || chart.key == "Gm" || chart.key == "Cm" || chart.key == "Fm" ||
        (!chart.tuning.empty() && (chart.tuning[0] == 39 || chart.tuning[0] == 27));
    const double disp_cents = anim.initialized ? static_cast<double>(anim.smooth_tuner_cents) : state.detected_cents;
    std::string note_str = state.pitch_detected
                               ? ((state.detected_midi > 0) ? midiToNoteName(state.detected_midi, prefer_flats)
                                                            : state.detected_note_name)
                               : "--";
    ColorRGBA tune_col = !state.pitch_detected ? theme.fg_muted
                         : ((std::fabs(disp_cents) <= 8.0) ? theme.ok
                         : (std::fabs(disp_cents) <= 22.0 ? theme.warn : theme.danger));
    cv.fillGlassCard(34.0f, 194.0f, 88.0f, 52.0f, 9.0f,
                     ColorRGBA{10, 15, 28, 238}, tune_col.withAlpha(190), 1.3f, 0.0f, 24);
    cv.drawTextCentered(78, 208, 80, note_str, theme.fg_primary, 2, true);

    char cents_str[48];
    if (state.pitch_detected) {
        std::snprintf(cents_str, sizeof(cents_str), "%+.1f ct", disp_cents);
    } else {
        std::snprintf(cents_str, sizeof(cents_str), "NO INPUT");
    }
    cv.drawTextClipped(134, 202, 120, cents_str, tune_col.brighten(1.22f), 1, true);
    cv.drawTextClipped(134, 224, 120,
                       !state.pitch_detected ? "READY"
                       : (std::fabs(disp_cents) <= 8.0 ? "IN TUNE" : (disp_cents < 0.0 ? "TUNE UP" : "TUNE DOWN")),
                       theme.fg_muted, 1, false);

    // Horizontal Precision Cents Scale (-50 .. 0 .. +50 ct) — ZERO label overlap!
    float meter_x = 34.0f;
    float meter_w = 220.0f;
    float meter_cx = meter_x + 0.5f * meter_w;
    cv.fillRoundedRect(meter_x, 260.0f, meter_w, 24.0f, 7.0f,
                       ColorRGBA{9, 13, 24, 242}, theme.border_subtle, 1.0f);
    cv.fillRoundedRect(meter_cx - 18.0f, 263.0f, 36.0f, 18.0f, 4.0f, theme.ok.withAlpha(55));
    cv.drawLineAA(meter_cx, 261.0f, meter_cx, 283.0f, 1.5f, theme.ok.withAlpha(210));

    if (state.pitch_detected) {
        float needle_norm = static_cast<float>(std::clamp(disp_cents / 50.0, -1.0, 1.0));
        float needle_x = meter_cx + needle_norm * (0.5f * meter_w - 10.0f);
        cv.fillRadialGlow(needle_x, 272.0f, 14.0f, 12.0f, tune_col, 0.42f);
        cv.drawLineAA(needle_x, 258.0f, needle_x, 286.0f, 3.2f, tune_col.brighten(1.3f));
    }
    cv.drawTextClipped(34, 292, 54, "-50c", theme.fg_muted, 1, false);
    cv.drawTextCentered(static_cast<int>(meter_cx), 292, 40, "0", theme.ok.brighten(1.15f), 1, false);
    cv.drawTextClipped(214, 292, 44, "+50c", theme.fg_muted, 1, false);

    // Dedicated String Bend Gauge (0 .. +300 ct)
    cv.drawTextClipped(34, 318, 220, "BEND PITCH TRACKER", theme.fg_muted, 1, false);
    cv.fillRoundedRect(34.0f, 336.0f, 220.0f, 22.0f, 6.0f,
                       ColorRGBA{9, 13, 24, 242}, theme.border_subtle, 1.0f);

    double disp_bend = anim.initialized ? static_cast<double>(anim.smooth_bend_cents) : state.active_bend_cents;
    int tgt_bend = state.target_bend_cents;
    if (tgt_bend <= 0) {
        for (const auto& ev : chart.events) {
            if (ev.tech == "bend" && ev.bend_cents > 0 &&
                ev.beat >= state.current_beat - 0.5 && ev.beat <= state.current_beat + 8.0) {
                tgt_bend = ev.bend_cents;
                break;
            }
        }
    }
    if (disp_bend > 1.0) {
        float bw = 216.0f * static_cast<float>(std::clamp(disp_bend / 300.0, 0.0, 1.0));
        cv.fillRoundedRect(36.0f, 338.0f, bw, 18.0f, 5.0f, theme.warm.withAlpha(215));
    }
    if (tgt_bend > 0) {
        float tx = 36.0f + 216.0f * static_cast<float>(std::clamp(tgt_bend / 300.0, 0.0, 1.0));
        cv.drawLineAA(tx, 333.0f, tx, 361.0f, 2.3f, theme.cyan.brighten(1.25f));
    }
    char bend_lbl[64];
    if (tgt_bend > 0) {
        std::snprintf(bend_lbl, sizeof(bend_lbl), "NOW +%dc  |  TGT +%dc",
                      static_cast<int>(std::llround(disp_bend)), tgt_bend);
    } else {
        std::snprintf(bend_lbl, sizeof(bend_lbl), "BEND +%dc  (0..+300c)",
                      static_cast<int>(std::llround(disp_bend)));
    }
    cv.drawTextClipped(34, 366, 220, bend_lbl, theme.warm.brighten(1.22f), 1, false);

    // Active Tuning Chip inside Tuner Card
    cv.fillRoundedRect(34.0f, 392.0f, 220.0f, 26.0f, 6.0f,
                       theme.bg_panel_elev, theme.border_subtle, 1.0f);
    cv.drawTextCentered(144, 399, 208, tuningShortLabel(chart), theme.accent.brighten(1.25f), 1, false);

    // Card 2: Audio Tap, Bitwig Sync & Pocket Timing (y: 440..634, h=194)
    cv.fillGlassCard(20.0f, 440.0f, 248.0f, 194.0f, 12.0f,
                     theme.bg_panel.withAlpha(240), theme.border_subtle, 1.1f, 0.0f, 28);
    cv.drawTextClipped(34, 453, 196, "BITWIG SYNC & DI TAP", theme.fg_muted, 1, false);

    ColorRGBA sync_col = state.shm_tap_active ? theme.ok : (state.pipewire_active ? theme.cyan : theme.warn);
    cv.fillCircleAA(246.0f, 459.0f, 4.5f, sync_col.brighten(1.2f));
    cv.fillRoundedRect(34.0f, 472.0f, 220.0f, 28.0f, 7.0f,
                       sync_col.withAlpha(42), sync_col.withAlpha(180), 1.0f);
    cv.drawTextClipped(44, 480, 200, formatPipeWireSourceLabel(state.audio_source_label),
                       sync_col.brighten(1.25f), 1, false);

    char di_buf[64];
    if (state.input_peak_dbfs <= -90.0) {
        std::snprintf(di_buf, sizeof(di_buf), "DI PEAK: -- dBFS");
    } else {
        std::snprintf(di_buf, sizeof(di_buf), "DI PEAK: %.1f dBFS", state.input_peak_dbfs);
    }
    cv.drawTextClipped(34, 510, 220, di_buf, theme.fg_primary, 1, false);
    float db_norm = (state.input_peak_dbfs <= -90.0)
                        ? 0.0f
                        : std::clamp(anim.initialized ? anim.smooth_di_bar_norm
                                                      : static_cast<float>((state.input_peak_dbfs + 48.0) / 48.0),
                                     0.04f, 1.0f);
    cv.fillRoundedRect(34.0f, 528.0f, 220.0f, 10.0f, 5.0f, ColorRGBA{9, 13, 24, 240});
    if (db_norm > 0.01f) {
        cv.fillRoundedRect(34.0f, 528.0f, 220.0f * db_norm, 10.0f, 5.0f,
                           (state.input_peak_dbfs > -3.0) ? theme.danger
                                                          : ((state.input_peak_dbfs > -6.0) ? theme.warn : theme.ok));
    }

    const bool has_pocket_data = (state.in_pocket_pct > 0.01) || (std::fabs(state.mean_pocket_ms) > 0.01) ||
                                 !state.hit_sparks.empty();
    char pkt_buf[64];
    if (has_pocket_data) {
        std::snprintf(pkt_buf, sizeof(pkt_buf), "POCKET: %.0f%%  (%+.1f ms)",
                      state.in_pocket_pct, state.mean_pocket_ms);
    } else {
        std::snprintf(pkt_buf, sizeof(pkt_buf), "POCKET: --");
    }
    cv.drawTextClipped(34, 550, 220, pkt_buf,
                       has_pocket_data ? theme.cyan.brighten(1.22f) : theme.fg_muted, 1, false);

    char pos_buf[64];
    std::snprintf(pos_buf, sizeof(pos_buf), "BEAT %.2f  |  BAR %d",
                  state.current_beat, cur_bar_num);
    cv.drawTextClipped(34, 574, 220, pos_buf, theme.fg_primary, 1, false);

    char fps_buf[64];
    if (state.fps_estimate > 0.5) {
        std::snprintf(fps_buf, sizeof(fps_buf), "%.0f FPS  |  <11ms DSP", state.fps_estimate);
    } else {
        std::snprintf(fps_buf, sizeof(fps_buf), "-- FPS  |  <11ms DSP");
    }
    cv.drawTextClipped(34, 598, 220, fps_buf, theme.fg_muted, 1, false);

    // Card 3: RIG & VIEW SETUP (y: 644..842, h=198) — Symmetrical bottom-left card with 3 Select Dropdowns!
    {
        cv.fillGlassCard(20.0f, 644.0f, 248.0f, 198.0f, 12.0f,
                         theme.bg_panel.withAlpha(240), theme.border_subtle, 1.1f, 0.0f, 28);
        cv.drawTextClipped(34, 656, 220, "RIG & VIEW SETUP", theme.fg_muted, 1, false);

        // Select 1: Tuning Preset
        cv.drawTextClipped(34, 674, 220, "TUNING", theme.fg_muted.withAlpha(210), 1, false);
        const auto& tr = SelectHitboxes::kTuning;
        cv.drawSelectControl(tr.x, tr.y, tr.w, tr.h, tuningShortLabel(chart),
                             theme.fg_primary, theme.accent, theme,
                             state.open_select == HighwayHudState::SelectId::Tuning,
                             isHoveredInMain(tr), selectOpenT(HighwayHudState::SelectId::Tuning));

        // Select 2: String Orientation
        cv.drawTextClipped(34, 726, 220, "STRING ORDER", theme.fg_muted.withAlpha(210), 1, false);
        const auto& sr = SelectHitboxes::kStringView;
        cv.drawSelectControl(sr.x, sr.y, sr.w, sr.h,
                             state.invert_strings ? "Tablature (E Bot)" : "Rocksmith (E Top)",
                             theme.fg_primary, theme.cyan, theme,
                             state.open_select == HighwayHudState::SelectId::StringView,
                             isHoveredInMain(sr), selectOpenT(HighwayHudState::SelectId::StringView));

        // Select 3: Comp Drop Mode
        cv.drawTextClipped(34, 778, 220, "COMP DROP MODE", theme.fg_muted.withAlpha(210), 1, false);
        const auto& dr = SelectHitboxes::kDropMode;
        cv.drawSelectControl(dr.x, dr.y, dr.w, dr.h,
                             state.recomp_replace_mode ? "Replace Loop Clip" : "Layer New Clip",
                             theme.fg_primary, theme.warm, theme,
                             state.open_select == HighwayHudState::SelectId::DropMode,
                             isHoveredInMain(dr), selectOpenT(HighwayHudState::SelectId::DropMode));
    }

    // ========================================================================
    // ZONE D: Right Column — DI Health + Grip + Comper + Practice (y: 156..842)
    // ========================================================================
    // Right Card 0: DI Health & Amp Rig Coach (y: 156..312, h=156)
    {
        const bool is_bass_inst = (n_strings == 4);
        const double pk_hold = (state.di_peak_hold_dbfs > -119.0) ? state.di_peak_hold_dbfs : state.input_peak_dbfs;
        const bool has_di_signal = (pk_hold > -90.0) || (state.di_clipped_count > 0u) ||
                                   state.di_dull_flag || state.di_hum_flag ||
                                   state.has_take_summary || !state.bar_audits.empty();
        const bool is_clipped = (state.di_clipped_count > 0u) || (pk_hold >= -0.3);
        const bool is_hot = !is_clipped && (pk_hold > -3.0);
        const bool is_amber = !is_clipped && !is_hot && (pk_hold > -6.0);
        const bool is_sweet = !is_clipped && !is_hot && !is_amber && (pk_hold >= -18.0);

        ColorRGBA di_border = is_clipped ? theme.danger
                              : ((state.di_dull_flag || state.di_hum_flag || is_hot) ? theme.warn
                              : (is_sweet ? theme.ok.withAlpha(190) : theme.border_subtle));
        const auto& dp = CoachHitboxes::kDiRigPill;
        cv.fillGlassCard(dp.x, dp.y, dp.w, dp.h, 12.0f,
                         theme.bg_panel.withAlpha(242), di_border,
                         (is_clipped || state.di_dull_flag) ? 1.8f : 1.15f, 0.0f, 30);

        cv.drawTextClipped(1184, 166, 172,
                           is_bass_inst ? "UMC Ch 2 BASS DI" : "UMC Ch 3 GUITAR DI",
                           is_bass_inst ? theme.cyan.brighten(1.22f) : theme.warm.brighten(1.22f), 1, true);

        // Clickable [RST] Peak-Hold Reset Button
        const auto& rst = CoachHitboxes::kDiResetBtn;
        const bool rst_hov = isHoveredInMain(rst);
        cv.fillGlassCard(rst.x, rst.y, rst.w, rst.h, 5.0f,
                         is_clipped ? theme.danger.withAlpha(92) : theme.bg_panel_elev,
                         is_clipped ? theme.danger : theme.border_subtle, 1.0f, rst_hov ? 0.9f : 0.0f, 24);
        cv.drawTextCentered(static_cast<int>(rst.x + 0.5f * rst.w), static_cast<int>(rst.y + 4.0f),
                            static_cast<int>(rst.w - 4.0f), "RST",
                            is_clipped ? ColorRGBA{255, 255, 255, 255} : theme.fg_muted, 1, false);

        // Traffic-Light Headroom Meter (-48 .. -18 .. -6 .. -3 .. 0 dBFS)
        const auto& mb = CoachHitboxes::kDiMeterBar;
        cv.fillRoundedRect(mb.x, mb.y, mb.w, mb.h, 6.0f, ColorRGBA{9, 13, 24, 245}, theme.border_subtle, 1.0f);
        auto dbToX = [&](double db) -> float {
            double norm = std::clamp((db + 48.0) / 48.0, 0.0, 1.0);
            return mb.x + 2.0f + static_cast<float>(norm) * (mb.w - 4.0f);
        };
        const float x_m18 = dbToX(-18.0);
        const float x_m6 = dbToX(-6.0);
        const float x_m3 = dbToX(-3.0);
        const float x_0 = mb.x + mb.w - 2.0f;
        cv.fillRoundedRect(x_m18, mb.y + mb.h - 5.0f, x_m6 - x_m18, 3.0f, 1.0f, theme.ok.withAlpha(115));
        cv.fillRoundedRect(x_m6, mb.y + mb.h - 5.0f, x_m3 - x_m6, 3.0f, 1.0f, theme.warn.withAlpha(140));
        cv.fillRoundedRect(x_m3, mb.y + mb.h - 5.0f, x_0 - x_m3, 3.0f, 1.0f, theme.danger.withAlpha(175));

        ColorRGBA pk_col = (is_clipped || is_hot) ? theme.danger
                           : (is_amber ? theme.warn : (is_sweet ? theme.ok : theme.accent));
        float fill_x = mb.x + 2.0f + db_norm * (mb.w - 4.0f);
        if (fill_x > mb.x + 4.0f) {
            cv.fillRoundedRect(mb.x + 2.0f, mb.y + 3.0f, fill_x - (mb.x + 2.0f), mb.h - 9.0f, 4.0f, pk_col.withAlpha(190));
        }
        if (pk_hold > -90.0) {
            float hold_x = dbToX(pk_hold);
            ColorRGBA needle_col = is_clipped ? theme.danger.brighten(1.3f) : ColorRGBA{248, 250, 252, 245};
            cv.drawLineAA(hold_x, mb.y + 1.0f, hold_x, mb.y + mb.h - 1.0f, 1.4f, needle_col.withAlpha(68));
            cv.drawLineAA(hold_x, mb.y + 1.0f, hold_x, mb.y + 5.0f, 2.4f, needle_col);
            cv.drawLineAA(hold_x, mb.y + mb.h - 5.0f, hold_x, mb.y + mb.h - 1.0f, 2.4f, needle_col);
        }

        char pk_txt[48];
        if (is_clipped) {
            std::snprintf(pk_txt, sizeof(pk_txt), "CLIP x%u (%.1f dB)", state.di_clipped_count, pk_hold);
        } else if (pk_hold <= -90.0) {
            std::snprintf(pk_txt, sizeof(pk_txt), "PK -- dBFS (-18..-6)");
        } else {
            std::snprintf(pk_txt, sizeof(pk_txt), "PK %+.1f dBFS", pk_hold);
        }
        // Subtle dark backing pill keeps meter digits 100% readable clear of the peak-hold marker
        const int pk_pw = std::min(static_cast<int>(mb.w - 10.0f), Canvas::measureText(pk_txt, 1) + 12);
        cv.fillRoundedRect(mb.x + 0.5f * (mb.w - static_cast<float>(pk_pw)), mb.y + 4.0f,
                           static_cast<float>(pk_pw), 14.0f, 3.5f, ColorRGBA{9, 13, 24, 196});
        cv.drawTextCentered(static_cast<int>(mb.x + 0.5f * mb.w), static_cast<int>(mb.y + 5.0f),
                            static_cast<int>(mb.w - 8.0f), pk_txt,
                            is_clipped ? ColorRGBA{255, 240, 240, 255}
                                       : (has_di_signal ? theme.fg_primary : theme.fg_muted),
                            1, true);

        // Live Indicator Chips: muted "--" when waiting for DI (never misleading green OK!)
        if (!has_di_signal) {
            cv.fillRoundedRect(1184.0f, 222.0f, 134.0f, 22.0f, 6.0f,
                               theme.bg_panel_elev, theme.border_subtle, 1.1f);
            cv.drawTextCentered(1251, 227, 128, "INST HI-Z --", theme.fg_muted, 1, false);

            cv.fillRoundedRect(1324.0f, 222.0f, 84.0f, 22.0f, 6.0f,
                               theme.bg_panel_elev, theme.border_subtle, 1.1f);
            cv.drawTextCentered(1366, 227, 78, "HUM --", theme.fg_muted, 1, false);
        } else {
            ColorRGBA inst_c = state.di_dull_flag ? theme.warn : theme.ok;
            cv.fillRoundedRect(1184.0f, 222.0f, 134.0f, 22.0f, 6.0f,
                               inst_c.withAlpha(state.di_dull_flag ? 72 : 34), inst_c.withAlpha(200), 1.1f);
            cv.drawTextCentered(1251, 227, 128,
                                state.di_dull_flag ? "CHECK INST" : "INST HI-Z OK",
                                inst_c.brighten(1.25f), 1, state.di_dull_flag);

            cv.fillRoundedRect(1324.0f, 222.0f, 84.0f, 22.0f, 6.0f,
                               state.di_hum_flag ? theme.danger.withAlpha(72) : theme.bg_panel_elev,
                               state.di_hum_flag ? theme.danger : theme.border_subtle, 1.1f);
            cv.drawTextCentered(1366, 227, 78,
                                state.di_hum_flag ? "60Hz HUM" : "HUM OK",
                                state.di_hum_flag ? theme.danger.brighten(1.3f) : theme.fg_muted, 1, state.di_hum_flag);
        }

        // Clean unclipped TECH & DI score readout row (y: 251)
        char tech_buf[32], di_sc_buf[32];
        if (state.has_take_summary) {
            std::snprintf(tech_buf, sizeof(tech_buf), "TECH %.0f", static_cast<double>(state.latest_tech_score));
            std::snprintf(di_sc_buf, sizeof(di_sc_buf), "DI %.0f", static_cast<double>(state.latest_di_score));
        } else {
            std::snprintf(tech_buf, sizeof(tech_buf), "TECH --");
            std::snprintf(di_sc_buf, sizeof(di_sc_buf), "DI --");
        }
        cv.drawTextClipped(1186, 252, 92, tech_buf, theme.cyan.brighten(1.25f), 1, true);
        cv.drawTextClipped(1284, 252, 74, di_sc_buf, theme.ok.brighten(1.25f), 1, true);
        cv.drawTextClipped(1362, 252, 48,
                           state.selected_amp_rig_override.empty() ? "AUTO" : "LOCK",
                           theme.fg_muted, 1, false);

        // Styled Amp Rig Select Dropdown (shows full unclipped rig name like "Cheerleader Punk"!)
        const auto& rr = SelectHitboxes::kAmpRig;
        std::string rig_disp = friendlyAmpRigName(activeAmpRigSlug(state, is_bass_inst));
        cv.drawSelectControl(rr.x, rr.y, rr.w, rr.h, rig_disp,
                             theme.fg_primary, is_bass_inst ? theme.cyan : theme.warm, theme,
                             state.open_select == HighwayHudState::SelectId::AmpRig,
                             isHoveredInMain(rr), selectOpenT(HighwayHudState::SelectId::AmpRig),
                             is_bass_inst ? theme.cyan : theme.warm);
    }

    // Right Card 1: Active / Next Chord Grip (y: 320..568, height 248)
    cv.fillGlassCard(1172.0f, 320.0f, 248.0f, 248.0f, 12.0f,
                     theme.bg_panel.withAlpha(240), theme.border_subtle, 1.1f, 0.0f, 28);
    cv.drawTextClipped(1186, 331, 108, "ACTIVE GRIP", theme.fg_muted, 1, false);
    {
        char hb_lbl[32];
        std::snprintf(hb_lbl, sizeof(hb_lbl), "FRETS %d-%d",
                      cur_hb.fret, cur_hb.fret + cur_hb.span - 1);
        cv.drawTextClipped(1298, 331, 110, hb_lbl, theme.cyan.brighten(1.22f), 1, false);
    }

    const RiffEvent* focus_ev = nullptr;
    for (const auto& ev : chart.events) {
        if (ev.is_chord && ev.beat + ev.dur >= state.current_beat - 0.1) {
            focus_ev = &ev;
            break;
        }
    }
    if (!focus_ev) {
        for (const auto& ev : chart.events) {
            if (ev.beat + ev.dur >= state.current_beat - 0.1) {
                focus_ev = &ev;
                break;
            }
        }
    }

    std::string grip_title = (focus_ev && !focus_ev->chord_name.empty())
                                 ? focus_ev->chord_name
                                 : (n_strings == 4 ? "POCKET GROOVE" : "LEAD RIFF");
    cv.fillGlassCard(1186.0f, 350.0f, 220.0f, 30.0f, 8.0f,
                     theme.accent.withAlpha(48), theme.accent.withAlpha(190), 1.1f, 0.0f, 34);
    cv.drawTextCentered(1296, 359, 206, grip_title, theme.fg_primary, 1, true);

    // Mini Fretboard Grip Box (x: 1196..1396, y: 390..556) — padded top edge & dynamic span for >4-fret chords!
    float gx0 = 1204.0f;
    float gy0 = 403.0f;
    float gw = 188.0f;
    float gh = 122.0f;
    cv.fillRoundedRect(gx0 - 10.0f, gy0 - 14.0f, gw + 20.0f, gh + 40.0f, 9.0f,
                       ColorRGBA{9, 13, 24, 242}, theme.border_subtle, 1.0f);

    int grip_base_fret = std::max(1, cur_hb.fret);
    int grip_num_frets = 4;
    if (focus_ev) {
        int min_f = 99;
        int max_f = 0;
        for (int f : focus_ev->frets) {
            if (f > 0) {
                min_f = std::min(min_f, f);
                max_f = std::max(max_f, f);
            }
        }
        if (min_f < 99) {
            grip_base_fret = std::max(1, min_f);
            grip_num_frets = std::clamp(max_f - grip_base_fret + 1, 4, 8);
        }
    }

    for (int f = 0; f <= grip_num_frets; ++f) {
        float fx = gx0 + (gw * static_cast<float>(f)) / static_cast<float>(grip_num_frets);
        cv.drawLineAA(fx, gy0, fx, gy0 + gh, (f == 0 && grip_base_fret == 1) ? 3.0f : 1.3f,
                      ColorRGBA{120, 136, 164, 180});
        if (f < grip_num_frets) {
            float cell_w = gw / static_cast<float>(grip_num_frets);
            char fn[16];
            std::snprintf(fn, sizeof(fn), "%d", grip_base_fret + f);
            cv.drawTextCentered(static_cast<int>(fx + 0.5f * cell_w), static_cast<int>(gy0 + gh + 8.0f),
                                std::max(18, static_cast<int>(cell_w)), fn, theme.fg_muted, 1, false);
        }
    }

    for (int s = 0; s < n_strings; ++s) {
        int lane = proj.stringToVisualLane(s);
        float sy = gy0 + (gh * static_cast<float>(lane)) / static_cast<float>(std::max(1, n_strings - 1));
        ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
        cv.drawLineAA(gx0, sy, gx0 + gw, sy, 1.8f, scol.withAlpha(195));

        if (focus_ev && s < static_cast<int>(focus_ev->frets.size())) {
            int fr = focus_ev->frets[static_cast<size_t>(s)];
            int fg = (s < static_cast<int>(focus_ev->fingers.size())) ? focus_ev->fingers[static_cast<size_t>(s)] : 0;
            if (fr == 0) {
                cv.fillCircleAA(gx0, sy, 6.8f, scol, theme.fg_primary, 1.1f);
            } else if (fr > 0) {
                float cell_w = gw / static_cast<float>(grip_num_frets);
                int rel = std::clamp(fr - grip_base_fret, 0, grip_num_frets - 1);
                float dx = gx0 + (static_cast<float>(rel) + 0.5f) * cell_w;
                float dot_r = std::min(9.0f, 0.44f * cell_w);
                cv.fillCircleAA(dx, sy, dot_r, scol, ColorRGBA{255, 255, 255, 235}, 1.3f);
                char fstr[16];
                std::snprintf(fstr, sizeof(fstr), "%d", (fg > 0) ? fg : fr);
                cv.drawTextCentered(static_cast<int>(dx), static_cast<int>(sy - 6.0f),
                                    std::max(14, static_cast<int>(dot_r * 2.0f)), fstr,
                                    ColorRGBA{12, 16, 26, 255}, 1, false);
            }
        }
    }

    // Right Card 2: Loop Comper & 1-Click Punch-In Redo Card (y: 576..674, height 98)
    {
        const RiffBarAudit* worst_bar = nullptr;
        for (const auto& ba : state.bar_audits) {
            if (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN") {
                if (!worst_bar ||
                    (ba.verdict == "REDO_PUNCH_IN" && worst_bar->verdict != "REDO_PUNCH_IN") ||
                    (ba.verdict == worst_bar->verdict && ba.technique_score < worst_bar->technique_score)) {
                    worst_bar = &ba;
                }
            }
        }

        cv.fillGlassCard(1172.0f, 576.0f, 248.0f, 98.0f, 12.0f,
                         theme.bg_panel.withAlpha(240),
                         state.show_comper_overlay ? theme.accent : theme.border_subtle,
                         state.show_comper_overlay ? 1.6f : 1.1f, 0.0f, 28);

        const auto& cb = CoachHitboxes::kComperToggleBtn;
        const bool cb_hov = isHoveredInMain(cb);
        cv.fillGlassCard(cb.x, cb.y, cb.w, cb.h, 8.0f,
                         state.show_comper_overlay ? theme.accent.withAlpha(92) : theme.bg_panel_elev,
                         theme.accent.withAlpha(cb_hov ? 240 : 190), 1.2f, cb_hov ? 0.85f : 0.0f, 34);
        char comp_btn[64];
        if (state.comp_passes.empty()) {
            std::snprintf(comp_btn, sizeof(comp_btn), "LOOP COMPER  [G]");
        } else {
            const char* noun = (state.comp_passes.size() == 1) ? "PASS" : "PASSES";
            std::snprintf(comp_btn, sizeof(comp_btn), "LOOP COMPER (%zu %s)", state.comp_passes.size(), noun);
        }
        cv.drawTextCentered(static_cast<int>(cb.x + 0.5f * cb.w), static_cast<int>(cb.y + 10.0f),
                            static_cast<int>(cb.w - 8.0f), comp_btn,
                            state.show_comper_overlay ? ColorRGBA{255, 255, 255, 255} : theme.accent.brighten(1.28f), 1, true);

        const auto& pb = CoachHitboxes::kQuickPunchInBtn;
        const bool pb_hov = isHoveredInMain(pb);
        if (worst_bar) {
            ColorRGBA pcol = auditVerdictColor(worst_bar->verdict);
            cv.fillGlassCard(pb.x, pb.y, pb.w, pb.h, 8.0f,
                             pcol.withAlpha(pb_hov ? 96 : 68), pcol.brighten(1.2f), 1.3f, pb_hov ? 0.7f : 0.0f, 38);
            char ptxt[64];
            int b_disp = chart.beatToBarNumber(worst_bar->start_beat);
            std::snprintf(ptxt, sizeof(ptxt), "PUNCH-IN REDO B%d", b_disp);
            cv.drawTextCentered(static_cast<int>(pb.x + 0.5f * pb.w), static_cast<int>(pb.y + 10.0f),
                                static_cast<int>(pb.w - 8.0f), ptxt,
                                ColorRGBA{255, 245, 245, 255}, 1, true);
        } else if (state.bar_audits.empty() && !state.has_take_summary) {
            cv.fillGlassCard(pb.x, pb.y, pb.w, pb.h, 8.0f,
                             theme.bg_panel_elev, theme.border_subtle, 1.0f, pb_hov ? 0.6f : 0.0f, 20);
            cv.drawTextCentered(static_cast<int>(pb.x + 0.5f * pb.w), static_cast<int>(pb.y + 10.0f),
                                static_cast<int>(pb.w - 8.0f), "AWAITING TAKE AUDIT",
                                theme.fg_muted, 1, false);
        } else {
            cv.fillGlassCard(pb.x, pb.y, pb.w, pb.h, 8.0f,
                             theme.ok.withAlpha(32), theme.ok.withAlpha(140), 1.0f, pb_hov ? 0.6f : 0.0f, 24);
            cv.drawTextCentered(static_cast<int>(pb.x + 0.5f * pb.w), static_cast<int>(pb.y + 10.0f),
                                static_cast<int>(pb.w - 8.0f), "ALL BARS CLEAN",
                                theme.ok.brighten(1.25f), 1, false);
        }
    }

    // Right Card 3: Riff Repeater, Speed Select & Dynamic Difficulty Select (y: 682..842, height 160)
    {
        cv.fillGlassCard(1172.0f, 682.0f, 248.0f, 160.0f, 12.0f,
                         theme.bg_panel.withAlpha(242),
                         in_practice ? theme.warn : theme.border_subtle,
                         in_practice ? 1.6f : 1.1f, 0.0f, 30);

        char prac_hdr[48];
        std::snprintf(prac_hdr, sizeof(prac_hdr), in_practice ? "PRACTICE %.1f BPM" : "PRACTICE MODE", eff_bpm);
        cv.drawTextClipped(1184, 696, 166, prac_hdr,
                           in_practice ? theme.warn.brighten(1.28f) : theme.fg_muted, 1, true);

        // Apple-style animated sliding Practice toggle switch
        const auto& pt = PracticeHitboxes::kToggleBtn;
        cv.drawToggleSwitch(pt.x, pt.y, pt.w, pt.h, anim.practice_switch_t,
                            theme.warn, ColorRGBA{30, 41, 62, 245}, theme.border_subtle);

        // Styled SPEED Select Dropdown (replaces 50/75/85/100/-5/+5 button soup!)
        const auto& sp = SelectHitboxes::kPracticeSpeed;
        char spd_lbl[48];
        if (in_practice) {
            std::snprintf(spd_lbl, sizeof(spd_lbl), "%d%%  (%.1f BPM)", eff_spd_pct, eff_bpm);
        } else {
            std::snprintf(spd_lbl, sizeof(spd_lbl), "Speed: %d%% Full", eff_spd_pct);
        }
        cv.drawSelectControl(sp.x, sp.y, sp.w, sp.h, spd_lbl,
                             in_practice ? theme.warn.brighten(1.32f) : theme.fg_primary,
                             in_practice ? theme.warn : theme.accent, theme,
                             state.open_select == HighwayHudState::SelectId::PracticeSpeed,
                             isHoveredInMain(sp), selectOpenT(HighwayHudState::SelectId::PracticeSpeed));

        // Styled DIFFICULTY Select Dropdown (replaces keyboard-only 1..5!)
        const auto& df = SelectHitboxes::kDifficulty;
        static const char* kDiffNames[5] = {"Roots", "Essential", "Solid", "Pro", "Master"};
        int d_idx = std::clamp(chart.difficulty, 1, 5) - 1;
        char diff_lbl[48];
        std::snprintf(diff_lbl, sizeof(diff_lbl), "Diff: %d/5 %s", chart.difficulty, kDiffNames[d_idx]);
        cv.drawSelectControl(df.x, df.y, df.w, df.h, diff_lbl,
                             theme.fg_primary, theme.accent, theme,
                             state.open_select == HighwayHudState::SelectId::Difficulty,
                             isHoveredInMain(df), selectOpenT(HighwayHudState::SelectId::Difficulty));

        // Wait-For-Note Apple Toggle Row
        const auto& rw = PracticeHitboxes::kWaitBtn;
        const bool rw_hov = isHoveredInMain(rw);
        cv.fillGlassCard(rw.x, rw.y, rw.w, rw.h, 8.0f,
                         state.wait_for_note ? theme.cyan.withAlpha(36) : theme.bg_panel_elev,
                         state.wait_for_note ? theme.cyan.withAlpha(185) : theme.border_subtle,
                         1.0f, rw_hov ? 0.8f : 0.0f, 22);
        cv.drawTextClipped(static_cast<int>(rw.x + 10.0f), static_cast<int>(rw.y + 8.0f), 146,
                           "Wait For Note",
                           state.wait_for_note ? theme.cyan.brighten(1.3f) : theme.fg_primary, 1, state.wait_for_note);
        cv.drawToggleSwitch(rw.x + rw.w - 48.0f, rw.y + 4.0f, 40.0f, 20.0f, anim.wait_switch_t,
                            theme.cyan, ColorRGBA{30, 41, 62, 245}, theme.border_subtle);
    }

    // ========================================================================
    // ZONE E: Center 3D Perspective Rocksmith Note Highway (x: 274..1156)
    // ========================================================================
    const ColorRGBA kRsTeal{22, 214, 228, 255};
    const ColorRGBA kRsGold{252, 228, 108, 255};
    const ColorRGBA kRsStrum{255, 78, 92, 255};

    // 1. Fretboard Highway Runway Trapezoid (z = 8.0 down to z = 0.0)
    Canvas::Vec2 far_l{proj.fretWireX(0.0f, proj.z_max), proj.floorY(proj.z_max)};
    Canvas::Vec2 far_r{proj.fretWireX(proj.num_frets, proj.z_max), proj.floorY(proj.z_max)};
    Canvas::Vec2 near_r{proj.fretWireX(proj.num_frets, 0.0f), proj.floorY(0.0f)};
    Canvas::Vec2 near_l{proj.fretWireX(0.0f, 0.0f), proj.floorY(0.0f)};

    // Side vertical walls (deep 3D stage trough)
    Canvas::Vec2 far_top_l{far_l.x, proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, proj.z_max) - 10.0f};
    Canvas::Vec2 far_top_r{far_r.x, far_top_l.y};
    Canvas::Vec2 near_top_l{near_l.x, proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, 0.0f) - 18.0f};
    Canvas::Vec2 near_top_r{near_r.x, near_top_l.y};

    cv.fillQuadAA(far_top_l, far_l, near_l, near_top_l, ColorRGBA{14, 21, 36, 175});
    cv.fillQuadAA(far_r, far_top_r, near_top_r, near_r, ColorRGBA{14, 21, 36, 175});

    // Dark ebony fretboard runway floor
    cv.fillQuadAA(far_l, far_r, near_r, near_l, ColorRGBA{12, 17, 28, 246});

    const int f_vis_lo = std::max(1, static_cast<int>(std::floor(proj.fret_start)));
    const int f_vis_hi = static_cast<int>(std::ceil(proj.fret_start + proj.num_frets));
    auto isInlayFret = [](int f) -> bool {
        return (f == 3 || f == 5 || f == 7 || f == 9 || f == 12 || f == 15 || f == 17 || f == 19 || f == 21);
    };

    // Alternating subtle fret lane shading + pearl inlay fret column highlights
    for (int fret_num = f_vis_lo; fret_num <= f_vis_hi; ++fret_num) {
        float sa = std::clamp(proj.slotForFret(static_cast<float>(fret_num)), 0.0f, proj.num_frets);
        float sb = std::clamp(proj.slotForFret(static_cast<float>(fret_num + 1)), 0.0f, proj.num_frets);
        if (sb - sa < 0.05f) continue;

        bool is_inlay = isInlayFret(fret_num);
        if (is_inlay || (fret_num % 2 == 0)) {
            ColorRGBA lane_tint = is_inlay ? ColorRGBA{34, 52, 78, 86} : ColorRGBA{20, 28, 44, 54};
            cv.fillQuadAA(
                {proj.fretWireX(sa, proj.z_max), proj.floorY(proj.z_max)},
                {proj.fretWireX(sb, proj.z_max), proj.floorY(proj.z_max)},
                {proj.fretWireX(sb, 0.0f), proj.floorY(0.0f)},
                {proj.fretWireX(sa, 0.0f), proj.floorY(0.0f)},
                lane_tint);
        }
    }

    // Rocksmith Luminous Cyan/Teal 4-Fret Hand-Position Runway on Highway Floor
    for (const auto& hb : chart.hand_boxes) {
        float z0 = static_cast<float>(std::max(0.0, hb.start_beat - state.current_beat));
        float z1 = static_cast<float>(std::min(static_cast<double>(proj.z_max), hb.end_beat - state.current_beat));
        if (z1 <= 0.0f || z0 >= proj.z_max || z1 <= z0) continue;

        float slot_a = std::clamp(proj.slotForFret(static_cast<float>(hb.fret)), 0.0f, proj.num_frets);
        float slot_b = std::clamp(proj.slotForFret(static_cast<float>(hb.fret + hb.span)), 0.0f, proj.num_frets);
        if (slot_b - slot_a < 0.1f) continue;

        cv.fillQuadAA(
            {proj.fretWireX(slot_a, z1), proj.floorY(z1)},
            {proj.fretWireX(slot_b, z1), proj.floorY(z1)},
            {proj.fretWireX(slot_b, z0), proj.floorY(z0)},
            {proj.fretWireX(slot_a, z0), proj.floorY(z0)},
            kRsTeal.withAlpha(54));

        // Glowing cyan runway side rails
        cv.drawLineAA(proj.fretWireX(slot_a, z1), proj.floorY(z1),
                      proj.fretWireX(slot_a, z0), proj.floorY(z0), 2.4f, kRsTeal.withAlpha(195));
        cv.drawLineAA(proj.fretWireX(slot_b, z1), proj.floorY(z1),
                      proj.fretWireX(slot_b, z0), proj.floorY(z0), 2.4f, kRsTeal.withAlpha(195));
    }

    // Perspective Nickel Fret Wires running from horizon to strike line
    for (int fret_edge = f_vis_lo; fret_edge <= f_vis_hi + 1; ++fret_edge) {
        float sl = proj.slotForFret(static_cast<float>(fret_edge));
        if (sl < -0.02f || sl > proj.num_frets + 0.02f) continue;
        float sc_sl = std::clamp(sl, 0.0f, proj.num_frets);
        bool in_hb_wire = (fret_edge >= cur_hb.fret && fret_edge <= cur_hb.fret + cur_hb.span);
        ColorRGBA wcol = in_hb_wire ? kRsTeal.withAlpha(155) : ColorRGBA{95, 112, 145, 120};
        cv.drawLineAA(proj.fretWireX(sc_sl, proj.z_max), proj.floorY(proj.z_max),
                      proj.fretWireX(sc_sl, 0.0f), proj.floorY(0.0f),
                      in_hb_wire ? 1.8f : 1.15f, wcol);
    }
    // Crisp outer highway borders
    cv.drawLineAA(far_l.x, far_l.y, near_l.x, near_l.y, 2.4f, theme.accent.withAlpha(200));
    cv.drawLineAA(far_r.x, far_r.y, near_r.x, near_r.y, 2.4f, theme.accent.withAlpha(200));

    // Subtle On-Highway Pearloid Fret Anchor Numbers (3, 5, 7, 9, 12, 15, 17)
    for (int fret_num = f_vis_lo; fret_num <= f_vis_hi; ++fret_num) {
        if (!isInlayFret(fret_num)) continue;
        float rel_c = proj.slotForFret(static_cast<float>(fret_num)) + 0.5f;
        if (rel_c < 0.35f || rel_c > proj.num_frets - 0.35f) continue;
        char f_anchor[8];
        std::snprintf(f_anchor, sizeof(f_anchor), "%d", fret_num);
        const float z_markers[2] = {1.8f, 4.8f};
        for (float zm : z_markers) {
            float mx = proj.fretWireX(rel_c, zm);
            float my = proj.floorY(zm);
            cv.drawTextCentered(static_cast<int>(mx), static_cast<int>(my - 6.0f), 28,
                                f_anchor, ColorRGBA{172, 194, 224, 92}, 1, false);
        }
    }

    // Perspective Beat & Barlines across the Highway Floor (with clean right-edge Bar labels)
    // Plus Color-Coded Bar Audit Brackets & Floor Tints (KEEP emerald / TIGHTEN amber / REDO coral)
    for (const auto& ba : state.bar_audits) {
        double bs = ba.start_beat;
        double be = (ba.end_beat > ba.start_beat + 0.1) ? ba.end_beat : (ba.start_beat + static_cast<double>(bpb));
        float z0 = static_cast<float>(std::max(0.0, bs - state.current_beat));
        float z1 = static_cast<float>(std::min(static_cast<double>(proj.z_max), be - state.current_beat));
        if (z1 <= 0.0f || z0 >= proj.z_max || z1 <= z0) continue;

        ColorRGBA vcol = auditVerdictColor(ba.verdict);
        const bool is_flagged = (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN");
        uint8_t floor_a = (ba.verdict == "REDO_PUNCH_IN") ? 38 : (ba.verdict == "TIGHTEN" ? 26 : 14);
        cv.fillQuadAA(
            {proj.fretWireX(0.0f, z1), proj.floorY(z1)},
            {proj.fretWireX(proj.num_frets, z1), proj.floorY(z1)},
            {proj.fretWireX(proj.num_frets, z0), proj.floorY(z0)},
            {proj.fretWireX(0.0f, z0), proj.floorY(z0)},
            vcol.withAlpha(floor_a));

        // Glowing left & right highway edge brackets anchoring the bar audit directly to start_beat..end_beat
        float thick = is_flagged ? 4.2f : 2.6f;
        cv.drawLineAA(proj.fretWireX(0.0f, z1), proj.floorY(z1),
                      proj.fretWireX(0.0f, z0), proj.floorY(z0), thick, vcol.brighten(1.15f).withAlpha(230));
        cv.drawLineAA(proj.fretWireX(proj.num_frets, z1), proj.floorY(z1),
                      proj.fretWireX(proj.num_frets, z0), proj.floorY(z0), thick, vcol.brighten(1.15f).withAlpha(230));

        // Right-edge verdict pill centered on the bar segment
        float zm = 0.5f * (z0 + z1);
        if (zm >= 0.35f && zm <= proj.z_max - 0.35f) {
            float rx = proj.fretWireX(proj.num_frets, zm) + 8.0f;
            float ry = proj.floorY(zm);
            if (rx + 56.0f < 1164.0f) {
                cv.fillRoundedRect(rx, ry - 9.0f, 54.0f, 18.0f, 4.0f,
                                   vcol.withAlpha(62), vcol.brighten(1.2f), 1.1f);
                cv.drawTextCentered(static_cast<int>(rx + 27.0f), static_cast<int>(ry - 6.0f),
                                    50, auditShortLabel(ba.verdict), vcol.brighten(1.35f), 1, false);
            }
        }
    }

    double first_grid_beat = std::ceil(state.current_beat);
    for (double gb = first_grid_beat; gb <= state.current_beat + proj.z_max + 0.01; gb += 1.0) {
        float z = static_cast<float>(gb - state.current_beat);
        if (z < 0.0f || z > proj.z_max) continue;
        int beat_idx = static_cast<int>(std::llround(gb));
        bool is_barline = (beat_idx % bpb) == 0;
        float y_z = proj.floorY(z);
        float xl = proj.fretWireX(0.0f, z);
        float xr = proj.fretWireX(proj.num_frets, z);

        cv.drawLineAA(xl, y_z, xr, y_z,
                      is_barline ? 2.4f : 1.0f,
                      is_barline ? ColorRGBA{176, 198, 232, 195} : ColorRGBA{84, 100, 132, 95});

        if (is_barline && z >= 0.45f && z <= proj.z_max - 0.35f) {
            int bar_no = (beat_idx / bpb) + 1;
            char blbl[24];
            std::snprintf(blbl, sizeof(blbl), "B%d", bar_no);
            cv.drawTextClipped(static_cast<int>(xr + 8.0f), static_cast<int>(y_z - 6.0f),
                               42, blbl, theme.fg_muted, 1, true);
        }
    }

    // ========================================================================
    // Pre-Scan Upcoming Active Strings & Landing Targets (for Rocksmith Front Neck)
    // ========================================================================
    std::array<bool, 6> active_string = {{false, false, false, false, false, false}};
    std::array<int, 6> next_string_fret = {{-1, -1, -1, -1, -1, -1}};
    std::array<int, 6> next_string_finger = {{0, 0, 0, 0, 0, 0}};
    std::array<float, 6> next_string_dz = {{99.0f, 99.0f, 99.0f, 99.0f, 99.0f, 99.0f}};

    for (const auto& ev : chart.events) {
        float dz = static_cast<float>(ev.beat - state.current_beat);
        float dz_tail = static_cast<float>((ev.beat + ev.dur) - state.current_beat);
        if (dz_tail < -0.10f || dz > 2.6f) continue;
        for (int s = 0; s < n_strings; ++s) {
            int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
            if (fr < 0) continue;
            active_string[static_cast<size_t>(s)] = true;
            float eff_dz = std::max(0.0f, dz);
            if (eff_dz < next_string_dz[static_cast<size_t>(s)]) {
                next_string_dz[static_cast<size_t>(s)] = eff_dz;
                next_string_fret[static_cast<size_t>(s)] = fr;
                next_string_finger[static_cast<size_t>(s)] =
                    (s < static_cast<int>(ev.fingers.size())) ? ev.fingers[static_cast<size_t>(s)] : 0;
            }
        }
    }

    // ========================================================================
    // Back-to-Front Painter's Pass: Sustain Ribbons, Chord Panes & 3D Note Gems
    // Clip scrolling highway content strictly below y=206 so far chord panes NEVER collide with Zone E2 banner!
    // ========================================================================
    cv.setClipRect(272, 206, 1166, 899);
    std::vector<const RiffEvent*> visible_events;
    visible_events.reserve(64);
    for (const auto& ev : chart.events) {
        double head_z = ev.beat - state.current_beat;
        double tail_z = (ev.beat + ev.dur) - state.current_beat;
        if (tail_z >= -0.15 && head_z <= proj.z_max) {
            visible_events.push_back(&ev);
        }
    }
    // Sort farthest first (largest beat first) so foreground notes occlude distant ones cleanly
    std::sort(visible_events.begin(), visible_events.end(), [](const RiffEvent* a, const RiffEvent* b) {
        return a->beat > b->beat;
    });

    // Helper: find immediately preceding note on the same string (for HO/PO curved legato arcs)
    auto findPrevSameString = [&](const RiffEvent& cur, int str_idx) -> const RiffEvent* {
        const RiffEvent* best = nullptr;
        for (const auto& cand : chart.events) {
            if (&cand == &cur) continue;
            double gap = cur.beat - cand.beat;
            if (gap <= 0.01 || gap > 2.5) continue;
            int cfr = (str_idx < static_cast<int>(cand.frets.size())) ? cand.frets[static_cast<size_t>(str_idx)] : -1;
            if (cfr < 0) continue;
            if (!best || cand.beat > best->beat) best = &cand;
        }
        return best;
    };

    // Pre-collect all visible note gem screen boxes so technique micro-badges NEVER collide
    // with any note gem (either background or foreground), chord tag, or earlier badge!
    struct RectI { int x0, y0, x1, y1; };
    auto rectsOverlap = [](const RectI& a, const RectI& b, int pad = 2) -> bool {
        return !(a.x1 + pad < b.x0 || a.x0 - pad > b.x1 || a.y1 + pad < b.y0 || a.y0 - pad > b.y1);
    };

    std::vector<RectI> all_gem_boxes;
    all_gem_boxes.reserve(visible_events.size() * 3);
    for (const RiffEvent* ev_ptr : visible_events) {
        const RiffEvent& ev = *ev_ptr;
        float z_head = static_cast<float>(ev.beat - state.current_beat);
        if (z_head < -0.10f) continue;
        float zh = std::max(0.0f, z_head);
        float sc = proj.scaleAt(zh);
        for (int s = 0; s < n_strings; ++s) {
            int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
            if (fr <= 0) continue;
            float nx = proj.fretCenterX(static_cast<float>(fr), zh);
            float sy = proj.stringY(s, zh);
            float gem_w = std::max(18.0f, 38.0f * sc);
            float gem_h = std::max(12.0f, 20.0f * sc);
            all_gem_boxes.push_back(RectI{
                static_cast<int>(std::floor(nx - 0.5f * gem_w)),
                static_cast<int>(std::floor(sy - 0.5f * gem_h)),
                static_cast<int>(std::ceil(nx + 0.5f * gem_w)),
                static_cast<int>(std::ceil(sy + 0.5f * gem_h))
            });
        }
    }

    std::vector<RectI> placed_chord_tags;
    std::vector<RectI> placed_tech_badges;

    for (const RiffEvent* ev_ptr : visible_events) {
        const RiffEvent& ev = *ev_ptr;
        float z_head = static_cast<float>(ev.beat - state.current_beat);
        float z_tail = static_cast<float>(std::min(static_cast<double>(proj.z_max), (ev.beat + ev.dur) - state.current_beat));
        float z_draw_head = std::max(0.0f, z_head);

        // 1. Sustain Ribbons / Slide Glides / Bend Contours (when tail extends behind head)
        if (z_tail > z_draw_head + 0.14f) {
            constexpr int kSegs = 8;
            for (int s = 0; s < n_strings; ++s) {
                int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
                if (fr < 0) continue;
                ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];

                for (int seg = kSegs - 1; seg >= 0; --seg) {
                    float u0 = static_cast<float>(seg) / static_cast<float>(kSegs);
                    float u1 = static_cast<float>(seg + 1) / static_cast<float>(kSegs);
                    float za = z_draw_head + (z_tail - z_draw_head) * u0;
                    float zb = z_draw_head + (z_tail - z_draw_head) * u1;

                    if (fr == 0) {
                        float ox0_a = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret)), 0.0f, proj.num_frets - 4.0f), za);
                        float ox1_a = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret + 4)), 4.0f, proj.num_frets), za);
                        float ox0_b = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret)), 0.0f, proj.num_frets - 4.0f), zb);
                        float ox1_b = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret + 4)), 4.0f, proj.num_frets), zb);
                        float ya = proj.stringY(s, za);
                        float yb = proj.stringY(s, zb);
                        uint8_t oa = static_cast<uint8_t>(46.0f * (1.0f - 0.5f * u1));
                        cv.fillQuadAA({ox0_b, yb}, {ox1_b, yb}, {ox1_a, ya}, {ox0_a, ya}, scol.withAlpha(oa));
                        continue;
                    }

                    float xa = proj.fretCenterX(static_cast<float>(fr), za);
                    float xb = proj.fretCenterX(static_cast<float>(fr), zb);
                    if (ev.tech == "slide" && ev.slide_to_fret > 0 && fr > 0) {
                        float f_a = fr + (ev.slide_to_fret - fr) * u0;
                        float f_b = fr + (ev.slide_to_fret - fr) * u1;
                        xa = proj.fretCenterX(f_a, za);
                        xb = proj.fretCenterX(f_b, zb);
                    }
                    if (ev.tech == "vibrato") {
                        xa += std::sin(u0 * 18.0f) * 4.5f * proj.scaleAt(za);
                        xb += std::sin(u1 * 18.0f) * 4.5f * proj.scaleAt(zb);
                    }

                    float ya = proj.stringY(s, za);
                    float yb = proj.stringY(s, zb);
                    if (ev.tech == "bend" && ev.bend_cents > 0) {
                        float lift_a = std::sin(std::min(1.0f, u0 * 1.6f) * 1.570796f) * (ev.bend_cents / 200.0f) * 22.0f * proj.scaleAt(za);
                        float lift_b = std::sin(std::min(1.0f, u1 * 1.6f) * 1.570796f) * (ev.bend_cents / 200.0f) * 22.0f * proj.scaleAt(zb);
                        ya -= lift_a;
                        yb -= lift_b;
                    }

                    float wa = 11.0f * proj.scaleAt(za);
                    float wb = 11.0f * proj.scaleAt(zb);
                    uint8_t rib_alpha = static_cast<uint8_t>(172.0f * (1.0f - 0.35f * u1));
                    cv.fillQuadAA({xb - wb, yb}, {xb + wb, yb}, {xa + wa, ya}, {xa - wa, ya},
                                  scol.withAlpha(rib_alpha));
                }

                // Crisp bright arrowhead at destination fret of a slide
                if (ev.tech == "slide" && ev.slide_to_fret > 0 && fr > 0) {
                    float end_x = proj.fretCenterX(static_cast<float>(ev.slide_to_fret), z_tail);
                    float end_y = proj.stringY(s, z_tail);
                    float dir = (ev.slide_to_fret >= fr) ? 1.0f : -1.0f;
                    float asz = std::max(5.0f, 9.0f * proj.scaleAt(z_tail));
                    cv.drawLineAA(end_x - dir * asz, end_y - asz * 0.65f, end_x, end_y, 2.2f, ColorRGBA{255, 255, 255, 235});
                    cv.drawLineAA(end_x - dir * asz, end_y + asz * 0.65f, end_x, end_y, 2.2f, ColorRGBA{255, 255, 255, 235});
                }
            }
        }

        // Only draw note head / chord pane if the attack hasn't scrolled past the camera
        if (z_head < -0.10f) continue;
        float zh = std::max(0.0f, z_head);
        float sc = proj.scaleAt(zh);

        const bool is_fingerpick = (ev.tech == "arpeggio" || ev.tech == "fingerpick");
        const bool is_pm_chord = (ev.is_chord && ev.tech == "palm_mute");

        // 2. Rocksmith 3D Teal Chord Glass Pane + Strum Bar vs Hollow Fingerpick Frame
        if (ev.is_chord) {
            int min_f = 99;
            int max_f = 0;
            bool has_open = false;
            int top_lane = n_strings - 1;
            int bot_lane = 0;
            int lowest_str_idx = 0;
            bool found_str = false;
            for (int s = 0; s < n_strings; ++s) {
                int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
                if (fr < 0) continue;
                int ln = proj.stringToVisualLane(s);
                top_lane = std::min(top_lane, ln);
                bot_lane = std::max(bot_lane, ln);
                if (!found_str) {
                    lowest_str_idx = s;
                    found_str = true;
                }
                if (fr == 0) has_open = true;
                else {
                    min_f = std::min(min_f, fr);
                    max_f = std::max(max_f, fr);
                }
            }
            if (min_f == 99) {
                min_f = cur_hb.fret;
                max_f = cur_hb.fret + 3;
            }
            int pane_anchor_fret = has_open ? std::max(1, cur_hb.fret) : min_f;
            int pane_end_fret = std::max(pane_anchor_fret + 2, max_f);

            float sl0 = std::clamp(proj.slotForFret(static_cast<float>(pane_anchor_fret)), 0.0f, proj.num_frets - 1.0f);
            float sl1 = std::clamp(proj.slotForFret(static_cast<float>(pane_end_fret + 1)), sl0 + 1.0f, proj.num_frets);
            float pane_x0 = proj.fretWireX(sl0, zh) - 4.0f * sc;
            float pane_x1 = proj.fretWireX(sl1, zh) + 4.0f * sc;
            float top_sy = proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, zh) - 15.0f * sc;
            float bot_sy = proj.floorY(zh);
            float pane_w = std::max(36.0f, pane_x1 - pane_x0);
            float pane_h = std::max(26.0f, bot_sy - top_sy);

            if (is_fingerpick) {
                // Hollow dashed teal chord frame (NO solid strum bar -> fingerpick / arpeggio!)
                cv.fillRoundedRect(pane_x0, top_sy, pane_w, pane_h, 6.0f * sc,
                                   kRsTeal.withAlpha(18));
                cv.drawDashedRectAA(pane_x0, top_sy, pane_w, pane_h, 1.8f,
                                    kRsTeal.brighten(1.2f).withAlpha(205), 7.0f, 5.0f);
            } else {
                // Vivid Rocksmith translucent teal 3D chord glass pane + glowing base bar
                cv.fillRoundedRect(pane_x0, top_sy, pane_w, pane_h, 7.0f * sc,
                                   kRsTeal.withAlpha(56),
                                   kRsTeal.brighten(1.25f).withAlpha(220),
                                   2.0f);
                cv.drawLineAA(pane_x0 + 4.0f, bot_sy - 2.0f, pane_x1 - 4.0f, bot_sy - 2.0f,
                              3.2f * sc, kRsTeal.brighten(1.3f).withAlpha(225));

                // Prominent Rocksmith Horizontal STRUM BAR across the chord pane!
                float strum_y = top_sy + pane_h * 0.52f;
                ColorRGBA strum_col = found_str
                                          ? theme.string_colors[static_cast<size_t>(lowest_str_idx)]
                                          : kRsStrum;
                if (is_pm_chord) {
                    cv.drawDashedLineAA(pane_x0 + 6.0f, strum_y, pane_x1 - 6.0f, strum_y,
                                        std::max(2.5f, 4.5f * sc), strum_col.withAlpha(225), 8.0f, 5.0f);
                } else {
                    cv.drawLineAA(pane_x0 + 4.0f, strum_y, pane_x1 - 4.0f, strum_y,
                                  std::max(4.5f, 8.0f * sc), strum_col.withAlpha(80));
                    cv.drawLineAA(pane_x0 + 6.0f, strum_y, pane_x1 - 6.0f, strum_y,
                                  std::max(2.5f, 4.2f * sc), strum_col.brighten(1.25f).withAlpha(245));
                    // Down-strum chevron 'v' centered on the strum bar
                    float smx = 0.5f * (pane_x0 + pane_x1);
                    float ch_sz = std::max(4.0f, 7.0f * sc);
                    cv.drawLineAA(smx - ch_sz, strum_y - ch_sz * 0.4f, smx, strum_y + ch_sz * 0.65f,
                                  2.0f, ColorRGBA{255, 255, 255, 235});
                    cv.drawLineAA(smx + ch_sz, strum_y - ch_sz * 0.4f, smx, strum_y + ch_sz * 0.65f,
                                  2.0f, ColorRGBA{255, 255, 255, 235});
                }
            }

            // Bold Rocksmith left-edge Fret Anchor Number beside the chord pane (e.g. "1", "3", "5")
            if (sc >= 0.48f) {
                char anchor_buf[16];
                std::snprintf(anchor_buf, sizeof(anchor_buf), "%d", pane_anchor_fret);
                int anchor_x = static_cast<int>(pane_x0 - 14.0f * sc);
                int anchor_y = static_cast<int>(top_sy + 0.5f * pane_h - 6.0f);
                if (anchor_x >= 286) {
                    cv.drawTextCentered(anchor_x, anchor_y, 26, anchor_buf,
                                        ColorRGBA{240, 250, 255, 240}, 1, true);
                }
            }

            // Floating Non-Overlapping Chord Name Tag (+ PICK / PM indicator)
            std::string chord_tag = ev.chord_name;
            if (is_fingerpick) {
                chord_tag = chord_tag.empty() ? "PICK" : (chord_tag + " PICK");
            } else if (is_pm_chord) {
                chord_tag = chord_tag.empty() ? "PM" : (chord_tag + " PM");
            }
            if (!chord_tag.empty() && sc >= 0.42f) {
                int pill_w = std::max(48, Canvas::measureText(chord_tag, 1) + 18);
                int pill_h = 20;
                int pill_x = static_cast<int>(0.5f * (pane_x0 + pane_x1)) - pill_w / 2;
                int pill_y = static_cast<int>(top_sy) - pill_h - 4;
                pill_x = std::clamp(pill_x, 286, 1146 - pill_w);

                RectI cand{pill_x - 3, pill_y - 2, pill_x + pill_w + 3, pill_y + pill_h + 2};
                bool collides = false;
                for (const auto& r : placed_chord_tags) {
                    if (!(cand.x1 < r.x0 || cand.x0 > r.x1 || cand.y1 < r.y0 || cand.y0 > r.y1)) {
                        collides = true;
                        break;
                    }
                }
                if (!collides && pill_y >= 208) {
                    placed_chord_tags.push_back(cand);
                    ColorRGBA tag_border = is_fingerpick ? kRsGold : kRsTeal;
                    cv.fillRoundedRect(static_cast<float>(pill_x), static_cast<float>(pill_y),
                                       static_cast<float>(pill_w), static_cast<float>(pill_h),
                                       6.0f, theme.bg_panel_elev.withAlpha(244), tag_border, 1.3f);
                    cv.drawTextCentered(pill_x + pill_w / 2, pill_y + 4, pill_w - 6,
                                        chord_tag, theme.fg_primary, 1, true);
                }
            }
        }

        // 3. Individual 3D Note Gems + Legato HO/PO Arcs + Technique Cues + String Clarity Guides
        for (int s = 0; s < n_strings; ++s) {
            int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
            if (fr < 0) continue;

            ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
            float sy = proj.stringY(s, zh);
            float fy = proj.floorY(zh);

            if (fr == 0) {
                // Open-string wide glowing bar spanning active hand box
                float ox0 = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret)), 0.0f, proj.num_frets - 4.0f), zh);
                float ox1 = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret + 4)), 4.0f, proj.num_frets), zh);
                float str_gap = (n_strings > 1) ? std::fabs(proj.stringY(1, zh) - proj.stringY(0, zh)) : 20.0f;
                float bh = std::clamp(13.5f * sc, 7.0f, std::max(7.0f, str_gap - 2.0f));
                cv.fillRoundedRect(ox0, sy - 0.5f * bh, std::max(44.0f, ox1 - ox0), bh, 4.0f,
                                   scol.withAlpha(235), ColorRGBA{255, 255, 255, 235}, 1.4f);
                if (bh >= 13.0f && str_gap >= 15.0f) {
                    cv.drawTextCentered(static_cast<int>(0.5f * (ox0 + ox1)), static_cast<int>(sy - 6.0f),
                                        64, "OPEN", ColorRGBA{10, 14, 24, 255}, 1, false);
                }
                continue;
            }

            float nx = proj.fretCenterX(static_cast<float>(fr), zh);

            // Curved Legato Arc for Hammer-On / Pull-Off connecting from previous note on same string
            const bool is_hopo = (ev.tech == "hammer_on" || ev.tech == "pull_off");
            if (is_hopo && !ev.is_chord) {
                if (const RiffEvent* prev_ev = findPrevSameString(ev, s)) {
                    float pz = static_cast<float>(prev_ev->beat - state.current_beat);
                    if (pz >= -0.05f && pz <= proj.z_max) {
                        float pzh = std::max(0.0f, pz);
                        int pfr = prev_ev->frets[static_cast<size_t>(s)];
                        float px0 = (pfr > 0) ? proj.fretCenterX(static_cast<float>(pfr), pzh) : nx;
                        float py0 = proj.stringY(s, pzh);
                        float mid_x = 0.5f * (px0 + nx);
                        float mid_y = std::min(py0, sy) - 18.0f * sc;
                        // 6-segment quadratic Bezier legato arc
                        constexpr int kArcSegs = 6;
                        for (int k = 0; k < kArcSegs; ++k) {
                            float t0 = static_cast<float>(k) / static_cast<float>(kArcSegs);
                            float t1 = static_cast<float>(k + 1) / static_cast<float>(kArcSegs);
                            auto qpt = [&](float t) -> Canvas::Vec2 {
                                float u = 1.0f - t;
                                return {u * u * px0 + 2.0f * u * t * mid_x + t * t * nx,
                                        u * u * py0 + 2.0f * u * t * mid_y + t * t * sy};
                            };
                            auto a = qpt(t0);
                            auto b = qpt(t1);
                            cv.drawLineAA(a.x, a.y, b.x, b.y, 2.2f * sc + 0.8f, ColorRGBA{255, 255, 255, 210});
                            cv.drawLineAA(a.x, a.y, b.x, b.y, 4.0f * sc, scol.withAlpha(110));
                        }
                    }
                }
            }

            // Vertical laser drop-stem + glowing floor anchor ring
            cv.drawLineAA(nx, sy + 6.0f * sc, nx, fy, std::max(1.2f, 2.2f * sc), scol.withAlpha(155));
            cv.fillRadialGlow(nx, fy, 18.0f * sc, 6.0f * sc, scol, 0.38f);

            // Subtle horizontal string-level guide wings across the fret slot for instant string read
            if (!ev.is_chord) {
                float fl = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(fr)), 0.0f, proj.num_frets), zh);
                float fr_x = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(fr + 1)), 0.0f, proj.num_frets), zh);
                cv.drawLineAA(fl + 2.0f, sy, fr_x - 2.0f, sy, std::max(1.2f, 2.0f * sc), scol.withAlpha(95));
            }

            float gem_w = std::max(18.0f, (ev.is_chord ? 34.0f : 38.0f) * sc);
            float gem_h = std::max(12.0f, (ev.is_chord ? 17.0f : 21.0f) * sc);
            float gx = nx - 0.5f * gem_w;
            float gy = sy - 0.5f * gem_h;

            if (ev.tech == "harmonic") {
                // Luminous diamond outline gem for harmonics
                Canvas::Vec2 d0{nx, gy - 2.0f};
                Canvas::Vec2 d1{nx + 0.55f * gem_w, sy};
                Canvas::Vec2 d2{nx, gy + gem_h + 2.0f};
                Canvas::Vec2 d3{nx - 0.55f * gem_w, sy};
                cv.fillQuadAA(d0, d1, d2, d3, scol.withAlpha(225));
                cv.drawLineAA(d0.x, d0.y, d1.x, d1.y, 1.8f, ColorRGBA{255, 255, 255, 245});
                cv.drawLineAA(d1.x, d1.y, d2.x, d2.y, 1.8f, ColorRGBA{255, 255, 255, 245});
                cv.drawLineAA(d2.x, d2.y, d3.x, d3.y, 1.8f, ColorRGBA{255, 255, 255, 245});
                cv.drawLineAA(d3.x, d3.y, d0.x, d0.y, 1.8f, ColorRGBA{255, 255, 255, 245});
            } else if (is_hopo && !ev.is_chord) {
                // Rocksmith Hammer-On / Pull-Off: distinct bright white-rimmed hollow/ringed gem!
                cv.fillRoundedRect(gx - 1.5f, gy - 1.5f, gem_w + 3.0f, gem_h + 3.0f, 7.0f * sc,
                                   ColorRGBA{255, 255, 255, 240}, scol.brighten(1.25f), 2.0f);
                cv.fillRoundedRect(gx + 2.5f, gy + 2.5f, std::max(6.0f, gem_w - 5.0f), std::max(6.0f, gem_h - 5.0f),
                                   4.0f * sc, scol.withAlpha(185), ColorRGBA{255, 255, 255, 220}, 1.1f);
            } else {
                // Bevelled 3D Rocksmith Note Gem
                cv.fillRoundedRect(gx, gy, gem_w, gem_h, 6.0f * sc,
                                   scol.withAlpha(245), ColorRGBA{255, 255, 255, 240}, 1.5f);
                // Specular top highlight bar
                cv.fillRoundedRect(gx + 3.0f * sc, gy + 2.0f * sc,
                                   std::max(4.0f, gem_w - 6.0f * sc), std::max(2.0f, 4.5f * sc),
                                   2.0f, ColorRGBA{255, 255, 255, 105});
            }

            // Full-face Palm-Mute 'X' cross (unmistakable at 120 fps!)
            if (ev.tech == "palm_mute") {
                cv.drawLineAA(gx + 3.0f, gy + 2.5f, gx + gem_w - 3.0f, gy + gem_h - 2.5f, 2.2f, ColorRGBA{12, 16, 26, 235});
                cv.drawLineAA(gx + gem_w - 3.0f, gy + 2.5f, gx + 3.0f, gy + gem_h - 2.5f, 2.2f, ColorRGBA{12, 16, 26, 235});
            }

            // Stacked glowing upward Bend Chevrons '^' directly above the gem
            if (ev.tech == "bend" && ev.bend_cents > 0 && sc >= 0.45f) {
                int chevrons = std::clamp(static_cast<int>(std::llround(ev.bend_cents / 100.0)), 1, 3);
                for (int c = 0; c < chevrons; ++c) {
                    float cy_b = gy - (5.0f + c * 6.5f) * sc;
                    float cw = 8.5f * sc;
                    float ch = 4.5f * sc;
                    cv.drawLineAA(nx - cw, cy_b + ch, nx, cy_b, 2.2f, kRsGold);
                    cv.drawLineAA(nx + cw, cy_b + ch, nx, cy_b, 2.2f, kRsGold);
                }
            }

            // Crisp Fret Number (or Finger Number on chords) centered inside gem-clamped dark pill
            if (sc >= 0.44f && gem_h >= 14.0f) {
                char fbuf[16];
                int fg = (s < static_cast<int>(ev.fingers.size())) ? ev.fingers[static_cast<size_t>(s)] : 0;
                if (ev.is_chord && fg > 0) {
                    std::snprintf(fbuf, sizeof(fbuf), "%d", fg);
                } else {
                    std::snprintf(fbuf, sizeof(fbuf), "%d", fr);
                }
                int fw = Canvas::measureText(fbuf, 1);
                float pill_h = std::min(13.0f, gem_h - 2.0f);
                cv.fillRoundedRect(nx - 0.5f * (fw + 6.0f), sy - 0.5f * pill_h,
                                   static_cast<float>(fw + 6), pill_h, 3.5f,
                                   ColorRGBA{10, 14, 24, 200});
                cv.drawTextCentered(static_cast<int>(nx), static_cast<int>(sy - 6.0f),
                                    static_cast<int>(gem_w), fbuf, ColorRGBA{255, 255, 255, 255}, 1, false);
            }

            // Technique Micro-Badge (H / P / PM / Bend / Slide) with strict screen-space collision avoidance
            if (sc >= 0.50f && !ev.is_chord) {
                std::string tbadge;
                if (ev.tech == "hammer_on") tbadge = "H";
                else if (ev.tech == "pull_off") tbadge = "P";
                else if (ev.tech == "palm_mute") tbadge = "PM";
                else if (ev.tech == "slide" && ev.slide_to_fret > 0) {
                    tbadge = "/" + std::to_string(ev.slide_to_fret);
                } else if (ev.tech == "bend" && ev.bend_cents > 0) {
                    int steps = std::max(1, static_cast<int>(std::llround(ev.bend_cents / 100.0)));
                    tbadge = "^+" + std::to_string(steps);
                }
                if (!tbadge.empty()) {
                    int bw = Canvas::measureText(tbadge, 1) + 8;
                    int bh = 14;
                    const std::array<std::pair<int, int>, 4> candidates = {{
                        {static_cast<int>(std::ceil(gx + gem_w + 5.0f)), static_cast<int>(std::round(sy - 7.0f))},
                        {static_cast<int>(std::floor(gx - bw - 5.0f)), static_cast<int>(std::round(sy - 7.0f))},
                        {static_cast<int>(std::round(nx - 0.5f * bw)), static_cast<int>(std::floor(gy - bh - 3.0f))},
                        {static_cast<int>(std::ceil(gx + gem_w + 5.0f)), static_cast<int>(std::floor(gy - bh - 2.0f))},
                    }};

                    for (const auto& [bx, by] : candidates) {
                        if (bx < 284 || bx + bw > 1152 || by < 208) continue;
                        RectI b_rect{bx, by, bx + bw, by + bh};
                        bool hit = false;
                        for (const auto& gb : all_gem_boxes) {
                            if (rectsOverlap(b_rect, gb, 2)) { hit = true; break; }
                        }
                        if (!hit) {
                            for (const auto& ct : placed_chord_tags) {
                                if (rectsOverlap(b_rect, ct, 2)) { hit = true; break; }
                            }
                        }
                        if (!hit) {
                            for (const auto& tb : placed_tech_badges) {
                                if (rectsOverlap(b_rect, tb, 2)) { hit = true; break; }
                            }
                        }
                        if (!hit) {
                            placed_tech_badges.push_back(b_rect);
                            ColorRGBA badge_rim = is_hopo ? ColorRGBA{255, 255, 255, 245} : scol.brighten(1.2f);
                            cv.fillRoundedRect(static_cast<float>(bx), static_cast<float>(by),
                                               static_cast<float>(bw), static_cast<float>(bh), 4.0f,
                                               ColorRGBA{12, 18, 32, 240}, badge_rim, 1.2f);
                            cv.drawTextCentered(bx + bw / 2, by + 1, bw, tbadge,
                                                is_hopo ? ColorRGBA{255, 255, 255, 255} : scol.brighten(1.3f), 1, false);
                            break;
                        }
                    }
                }
            }
        }
    }

    // Restore full canvas clip before drawing the front fretboard strike gate & modals
    cv.resetClipRect();

    // ========================================================================
    // Front Fretboard Strike Gate (z = 0): Pearloid Inlays, Gold Hand-Box Posts,
    // Glowing Active Strings, Finger Landing Targets & Smooth Fret Apron
    // ========================================================================
    float gate_x0 = proj.fretWireX(0.0f, 0.0f);
    float gate_x1 = proj.fretWireX(proj.num_frets, 0.0f);
    float gate_top_y = proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, 0.0f) - 18.0f;
    float gate_bot_y = proj.floorY(0.0f);

    // Rich dark rosewood/ebony front fretboard backing behind strings
    cv.fillVerticalGradient(static_cast<int>(gate_x0), static_cast<int>(gate_top_y),
                            static_cast<int>(gate_x1 - gate_x0), static_cast<int>(gate_bot_y - gate_top_y),
                            ColorRGBA{14, 19, 32, 200}, ColorRGBA{10, 14, 24, 228});

    // Translucent cyan wash on the front fretboard inside the active 4-fret HandBox
    {
        float hb_x0 = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret)), 0.0f, proj.num_frets), 0.0f);
        float hb_x1 = proj.fretWireX(std::clamp(proj.slotForFret(static_cast<float>(cur_hb.fret + cur_hb.span)), 0.0f, proj.num_frets), 0.0f);
        if (hb_x1 - hb_x0 > 4.0f) {
            cv.fillRoundedRect(hb_x0, gate_top_y + 2.0f, hb_x1 - hb_x0, (gate_bot_y - gate_top_y) - 4.0f,
                               2.0f, kRsTeal.withAlpha(32));
        }
    }

    // Pearloid Fretboard Inlay Dots (3, 5, 7, 9 single; 12 double; 15, 17, 19 single)
    for (int fret_num = f_vis_lo; fret_num <= f_vis_hi; ++fret_num) {
        if (!isInlayFret(fret_num)) continue;
        float rel_c = proj.slotForFret(static_cast<float>(fret_num)) + 0.5f;
        if (rel_c < 0.25f || rel_c > proj.num_frets - 0.25f) continue;
        float ix = proj.fretWireX(rel_c, 0.0f);
        float mid_y = 0.5f * (gate_top_y + gate_bot_y);
        ColorRGBA pearl{182, 206, 228, 125};
        ColorRGBA pearl_rim{230, 244, 255, 150};
        if (fret_num == 12) {
            cv.fillCircleAA(ix, gate_top_y + 0.30f * (gate_bot_y - gate_top_y), 7.5f, pearl, pearl_rim, 1.0f);
            cv.fillCircleAA(ix, gate_top_y + 0.70f * (gate_bot_y - gate_top_y), 7.5f, pearl, pearl_rim, 1.0f);
        } else {
            cv.fillCircleAA(ix, mid_y, 8.0f, pearl, pearl_rim, 1.0f);
        }
    }

    // Vertical Front Fret Posts: Lit Rocksmith GOLD framing active 4-fret HandBox, metallic steel elsewhere
    for (int fret_edge = f_vis_lo; fret_edge <= f_vis_hi + 1; ++fret_edge) {
        float sl = proj.slotForFret(static_cast<float>(fret_edge));
        if (sl < -0.02f || sl > proj.num_frets + 0.02f) continue;
        float px_wire = proj.fretWireX(std::clamp(sl, 0.0f, proj.num_frets), 0.0f);
        bool is_hb_post = (fret_edge >= cur_hb.fret && fret_edge <= cur_hb.fret + cur_hb.span);
        if (is_hb_post) {
            // Soft golden halo + crisp bright yellow/gold fret post (Rocksmith signature!)
            cv.drawLineAA(px_wire, gate_top_y - 2.0f, px_wire, gate_bot_y + 4.0f, 8.5f, kRsGold.withAlpha(46));
            cv.drawLineAA(px_wire, gate_top_y - 2.0f, px_wire, gate_bot_y + 4.0f, 4.0f, kRsGold.withAlpha(246));
        } else {
            cv.drawLineAA(px_wire, gate_top_y + 2.0f, px_wire, gate_bot_y + 2.0f, 2.2f, ColorRGBA{112, 126, 152, 160});
        }
    }

    // Metallic Strike Gate Outer Rails & Nut/Bridge Floor Bar
    cv.drawLineAA(gate_x0, gate_top_y, gate_x0, gate_bot_y + 28.0f, 3.0f, theme.accent.withAlpha(220));
    cv.drawLineAA(gate_x1, gate_top_y, gate_x1, gate_bot_y + 28.0f, 3.0f, theme.accent.withAlpha(220));
    cv.drawLineAA(gate_x0, gate_bot_y, gate_x1, gate_bot_y, 3.2f, theme.fg_primary.withAlpha(225));

    static const char* kPcSharps[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    static const char* kPcFlats[12]  = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
    auto stringPegLabel = [&](int s) -> std::string {
        int midi = 40;
        if (s < static_cast<int>(chart.tuning.size())) {
            midi = chart.tuning[static_cast<size_t>(s)];
        } else {
            static const int kFallback[6] = {40, 45, 50, 55, 59, 64};
            midi = kFallback[std::clamp(s, 0, 5)];
        }
        int pc = ((midi % 12) + 12) % 12;
        std::string lbl = prefer_flats ? kPcFlats[pc] : kPcSharps[pc];
        if (n_strings == 6 && s == 5 && lbl == "E") lbl = "e";
        return lbl;
    };

    // Check if ANY string is upcoming (fallback: keep all strings moderately visible if resting)
    bool any_active_str = false;
    for (int s = 0; s < n_strings; ++s) {
        if (active_string[static_cast<size_t>(s)]) any_active_str = true;
    }

    // Glowing Active Strings vs Subtle Inactive Strings + Left Pegs + Front-Neck Landing Cues
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(state.wall_time_sec) * 8.0f);
    for (int s = 0; s < n_strings; ++s) {
        float sy = proj.stringY(s, 0.0f);
        ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
        bool is_act = active_string[static_cast<size_t>(s)];
        float base_gauge = (n_strings == 4) ? (3.4f - 0.35f * s) : (2.9f - 0.24f * s);

        if (is_act) {
            // 3-layer Rocksmith neon active string beam!
            cv.drawLineAA(gate_x0, sy, gate_x1, sy, base_gauge + 8.5f, scol.withAlpha(44));
            cv.drawLineAA(gate_x0, sy, gate_x1, sy, base_gauge + 3.4f, scol.withAlpha(128));
            cv.drawLineAA(gate_x0, sy, gate_x1, sy, base_gauge + 0.6f, scol.brighten(1.32f).withAlpha(255));
        } else {
            uint8_t dim_a = any_active_str ? 96 : 180;
            cv.drawLineAA(gate_x0, sy, gate_x1, sy, std::max(1.3f, base_gauge * 0.72f), scol.withAlpha(dim_a));
        }

        // Left Nut String Peg Pill (aligned flush at x=280 so pegs NEVER peek outside modals at x=280!)
        std::string peg = stringPegLabel(s);
        if (is_act) {
            cv.fillRadialGlow(gate_x0 - 16.0f, sy, 18.0f, 12.0f, scol, 0.42f);
            cv.fillRoundedRect(gate_x0 - 28.0f, sy - 9.5f, 24.0f, 19.0f, 5.0f,
                               scol.brighten(1.15f).withAlpha(250), ColorRGBA{255, 255, 255, 245}, 1.5f);
            cv.drawTextCentered(static_cast<int>(gate_x0 - 16.0f), static_cast<int>(sy - 6.0f),
                                22, peg, ColorRGBA{8, 12, 20, 255}, 1, false);
        } else {
            cv.fillRoundedRect(gate_x0 - 28.0f, sy - 8.5f, 24.0f, 17.0f, 5.0f,
                               scol.withAlpha(any_active_str ? 82 : 175),
                               scol.withAlpha(any_active_str ? 130 : 210), 1.0f);
            cv.drawTextCentered(static_cast<int>(gate_x0 - 16.0f), static_cast<int>(sy - 6.0f),
                                22, peg, ColorRGBA{225, 234, 246, static_cast<uint8_t>(any_active_str ? 170 : 245)}, 1, false);
        }

        // Front-Neck Target Landing Box & Finger Dot right on (next_fret, string_y) at z = 0!
        int nf = next_string_fret[static_cast<size_t>(s)];
        if (is_act && nf >= 0 && next_string_dz[static_cast<size_t>(s)] <= 1.85f) {
            float urgency = std::clamp(1.0f - next_string_dz[static_cast<size_t>(s)] / 1.85f, 0.30f, 1.0f);
            if (nf == 0) {
                // Glowing open-string landing ring at the nut
                cv.fillRadialGlow(gate_x0 + 10.0f, sy, 22.0f, 14.0f, scol.brighten(1.25f), 0.55f * urgency);
                cv.fillCircleAA(gate_x0 + 4.0f, sy, 8.5f, ColorRGBA{255, 255, 255, 235}, scol, 2.2f);
            } else {
                float tx = proj.fretCenterX(static_cast<float>(nf), 0.0f);
                float slot_w = (gate_x1 - gate_x0) / std::max(1.0f, proj.num_frets);
                float box_w = std::clamp(slot_w * 0.78f, 26.0f, 44.0f);
                float box_h = 16.0f + 2.0f * pulse * urgency;

                // Pulsing Rocksmith colored landing frame on the front string
                cv.fillRadialGlow(tx, sy, box_w * 0.85f, 18.0f, scol.brighten(1.2f), 0.45f * urgency);
                cv.fillRoundedRect(tx - 0.5f * box_w, sy - 0.5f * box_h, box_w, box_h, 4.5f,
                                   scol.withAlpha(static_cast<uint8_t>(55.0f * urgency)),
                                   scol.brighten(1.3f).withAlpha(245), 2.2f);

                // Crisp circular white finger badge ('1'..'4' or fret numeral if finger==0)
                int fg = next_string_finger[static_cast<size_t>(s)];
                char fdot[16];
                if (fg > 0) {
                    std::snprintf(fdot, sizeof(fdot), "%d", fg);
                } else {
                    std::snprintf(fdot, sizeof(fdot), "%d", nf);
                }
                cv.fillCircleAA(tx, sy, 9.5f, ColorRGBA{248, 252, 255, 245}, scol, 2.0f);
                cv.drawTextCentered(static_cast<int>(tx), static_cast<int>(sy - 6.0f), 18,
                                    fdot, ColorRGBA{12, 16, 26, 255}, 1, false);
            }
        }
    }

    // Bottom Fret Number Apron (y: 800..842) with Continuous Smooth Float Clipping & Gold/Cyan HandBox
    cv.fillRoundedRect(gate_x0, gate_bot_y + 2.0f, gate_x1 - gate_x0, 38.0f, 6.0f,
                       ColorRGBA{12, 18, 32, 245}, theme.border_subtle, 1.0f);

    for (int fret_no = f_vis_lo; fret_no <= f_vis_hi; ++fret_no) {
        float sa = std::clamp(proj.slotForFret(static_cast<float>(fret_no)), 0.0f, proj.num_frets);
        float sb = std::clamp(proj.slotForFret(static_cast<float>(fret_no + 1)), 0.0f, proj.num_frets);
        if (sb - sa < 0.15f) continue;

        float fx0 = proj.fretWireX(sa, 0.0f);
        float fx1 = proj.fretWireX(sb, 0.0f);
        float fw_px = fx1 - fx0;
        bool in_hand_box = (fret_no >= cur_hb.fret && fret_no < cur_hb.fret + cur_hb.span);

        if (in_hand_box) {
            cv.fillRoundedRect(fx0 + 2.0f, gate_bot_y + 5.0f, std::max(4.0f, fw_px - 4.0f), 32.0f, 5.0f,
                               kRsTeal.withAlpha(78), kRsGold.withAlpha(230), 1.6f);
        } else if (sa > 0.05f) {
            cv.drawLineAA(fx0, gate_bot_y + 4.0f, fx0, gate_bot_y + 38.0f, 1.0f, theme.border_subtle);
        }

        if (fw_px >= 18.0f) {
            char fn_buf[16];
            std::snprintf(fn_buf, sizeof(fn_buf), "%d", fret_no);
            cv.drawTextCentered(static_cast<int>(0.5f * (fx0 + fx1)), static_cast<int>(gate_bot_y + 15.0f),
                                static_cast<int>(fw_px - 4.0f), fn_buf,
                                in_hand_box ? ColorRGBA{255, 255, 255, 255}
                                            : (isInlayFret(fret_no) ? theme.fg_primary.withAlpha(200) : theme.fg_muted),
                                1, true);
        }
    }

    // ========================================================================
    // Hit Sparks & Timing Judgment Callout Pill (PERFECT / GREAT / EARLY / LATE)
    // ========================================================================
    const HitSpark* newest_spark = nullptr;
    for (const auto& sp : state.hit_sparks) {
        double age = state.wall_time_sec - sp.spawned_sec;
        if (age < 0.0 || age > 0.65) continue;
        newest_spark = &sp;
        int s = std::clamp(sp.string_idx, 0, n_strings - 1);
        float sx = (sp.fret <= 0) ? proj.cx : proj.fretCenterX(sp.fret, 0.0f);
        float sy = proj.stringY(s, 0.0f);
        float fade = static_cast<float>(1.0 - age / 0.65);
        ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
        cv.fillRadialGlow(sx, sy, 42.0f * (1.2f - 0.4f * fade), 26.0f, scol.brighten(1.3f), 0.65f * fade);
    }

    if (newest_spark) {
        const char* g_txt = (newest_spark->grade == 3) ? "PERFECT"
                            : (newest_spark->grade == 2 ? "GREAT"
                            : (newest_spark->grade == 1 ? "OK" : "MISS"));
        ColorRGBA g_col = (newest_spark->grade == 3) ? theme.ok
                          : (newest_spark->grade == 2 ? theme.cyan
                          : (newest_spark->grade == 1 ? theme.warn : theme.danger));
        char j_buf[64];
        if (newest_spark->grade == 0) {
            std::snprintf(j_buf, sizeof(j_buf), "MISS");
        } else if (newest_spark->timing == 1) {
            std::snprintf(j_buf, sizeof(j_buf), "%s  |  EARLY %dms", g_txt, newest_spark->offset_ms);
        } else if (newest_spark->timing == 2) {
            std::snprintf(j_buf, sizeof(j_buf), "%s  |  LATE +%dms", g_txt, std::abs(newest_spark->offset_ms));
        } else {
            std::snprintf(j_buf, sizeof(j_buf), "%s  |  IN POCKET %+dms", g_txt, newest_spark->offset_ms);
        }

        int jw = Canvas::measureText(j_buf, 1) + 28;
        cv.fillRoundedRect(720.0f - 0.5f * jw, 852.0f, static_cast<float>(jw), 30.0f, 8.0f,
                           theme.bg_panel_elev.withAlpha(242), g_col, 1.5f);
        cv.drawTextCentered(720, 861, jw - 10, j_buf, g_col.brighten(1.25f), 1, true);
    } else if (!state.status_toast.empty() && state.wall_time_sec < state.status_toast_until_sec) {
        int tw = std::min(880, Canvas::measureText(state.status_toast, 1) + 28);
        cv.fillRoundedRect(720.0f - 0.5f * tw, 852.0f, static_cast<float>(tw), 30.0f, 8.0f,
                           theme.bg_panel_elev.withAlpha(245), theme.accent, 1.4f);
        cv.drawTextCentered(720, 861, tw - 12, state.status_toast, theme.fg_primary, 1, true);
    }

    // ========================================================================
    // ZONE E2: Upper-Highway In-Take Technique Banner & Punch-In Countdown
    // (y: 148..204, strictly clear of horizon y_far=216 and side panels!)
    // ========================================================================
    {
        const RiffBarAudit* active_flagged = nullptr;
        const RiffBarAudit* approaching_flagged = nullptr;
        double approach_beats = 99.0;

        for (const auto& ba : state.bar_audits) {
            if (ba.verdict != "REDO_PUNCH_IN" && ba.verdict != "TIGHTEN") continue;
            double bs = ba.start_beat;
            double be = (ba.end_beat > bs + 0.1) ? ba.end_beat : (bs + static_cast<double>(bpb));
            if (state.current_beat >= bs - 0.05 && state.current_beat < be) {
                active_flagged = &ba;
                break;
            }
            double dist = bs - state.current_beat;
            if (dist >= 0.1 && dist <= 4.0 && dist < approach_beats) {
                approach_beats = dist;
                approaching_flagged = &ba;
            }
        }

        const RiffBarAudit* banner_bar = active_flagged ? active_flagged : approaching_flagged;
        const bool use_pinned = (!banner_bar && state.pinned_redo_bar >= 0 && !state.pinned_redo_cue.empty());

        if (banner_bar || use_pinned) {
            ColorRGBA bcol = theme.warn;
            std::string headline;
            std::string countdown_txt;

            if (banner_bar) {
                bcol = auditVerdictColor(banner_bar->verdict);
                int bnum = chart.beatToBarNumber(banner_bar->start_beat);
                const char* vtag = (banner_bar->verdict == "REDO_PUNCH_IN") ? "REDO" : "TIGHTEN";
                headline = "B" + std::to_string(bnum) + " " + vtag + ": " +
                           (banner_bar->short_cue.empty() ? "Clean up attack & muting" : banner_bar->short_cue);
                if (!active_flagged && approaching_flagged) {
                    char cbuf[48];
                    const char* pfx = (approaching_flagged->verdict == "REDO_PUNCH_IN")
                                          ? "PUNCH-IN IN %.1f BEATS"
                                          : "FOCUS BAR IN %.1f BEATS";
                    std::snprintf(cbuf, sizeof(cbuf), pfx, approach_beats);
                    countdown_txt = cbuf;
                } else {
                    countdown_txt = (banner_bar->verdict == "REDO_PUNCH_IN") ? "PUNCH-IN NOW" : "FOCUS BAR";
                }
            } else {
                bcol = theme.danger;
                int bnum = chart.beatToBarNumber(state.pinned_redo_start_beat);
                headline = "B" + std::to_string(bnum) + " PUNCH-IN: " + state.pinned_redo_cue;
                double dist = state.pinned_redo_start_beat - state.current_beat;
                if (dist >= 0.1 && dist <= 4.5) {
                    char cbuf[48];
                    std::snprintf(cbuf, sizeof(cbuf), "PUNCH-IN IN %.1f BEATS", dist);
                    countdown_txt = cbuf;
                } else {
                    countdown_txt = "LOOP REDO ACTIVE";
                }
            }

            cv.fillRoundedRect(292.0f, 150.0f, 856.0f, 52.0f, 10.0f,
                               ColorRGBA{14, 20, 36, 242}, bcol.brighten(1.15f), 1.8f);
            // Left countdown / status badge (widened to 228px so "FOCUS BAR IN 4.0 BEATS" never clips!)
            cv.fillRoundedRect(302.0f, 160.0f, 228.0f, 32.0f, 7.0f,
                               bcol.withAlpha(78), bcol.brighten(1.25f), 1.2f);
            cv.drawTextCentered(416, 170, 218, countdown_txt, ColorRGBA{255, 255, 255, 255}, 1, true);
            // Right coaching cue text
            cv.drawTextClipped(542, 170, 594, headline, bcol.brighten(1.35f), 1, true);
        } else if (!any_modal_open &&
                   (chart.events.empty() ||
                    (!state.shm_tap_active && !state.pitch_detected &&
                     state.di_peak_hold_dbfs <= -90.0 && state.input_peak_dbfs <= -90.0 &&
                     !state.has_take_summary && state.bar_audits.empty() && !state.is_playing))) {
            // Clean Waiting-for-DI empty state banner (never fakes live telemetry!)
            const char* empty_title = chart.events.empty()
                                          ? "EMPTY CHART  |  LOAD A RIFF OR CONNECT BITWIG"
                                          : "WAITING FOR DI INPUT";
            const char* empty_sub = chart.events.empty()
                                        ? "Chart pushes automatically from NOVA Riff CLAP"
                                        : "Arm Live Guitar/Bass in Bitwig or plug into UMC404HD";
            cv.fillRoundedRect(292.0f, 150.0f, 856.0f, 52.0f, 10.0f,
                               ColorRGBA{14, 20, 36, 232}, theme.accent.withAlpha(165), 1.4f);
            cv.fillCircleAA(318.0f, 176.0f, 5.5f, theme.cyan.withAlpha(220));
            cv.drawTextClipped(334, 162, 796, empty_title, theme.fg_primary, 1, true);
            cv.drawTextClipped(334, 180, 796, empty_sub, theme.fg_muted, 1, false);
        }
    }

    // ========================================================================
    // ZONE E3: Multi-Pass Loop Comper & Technique Auditor Overlay
    // ========================================================================
    if (state.show_comper_overlay) {
        const float mt = std::clamp(anim.comper_modal_t > 0.01f ? anim.comper_modal_t : 1.0f, 0.0f, 1.0f);
        cv.fillScrim(5, 8, 16, static_cast<uint8_t>(188.0f * mt));
        cv.fillSoftShadow(280.0f, 152.0f, 880.0f, 682.0f, 16.0f, mt);
        cv.fillGlassCard(280.0f, 152.0f, 880.0f, 682.0f, 16.0f,
                         ColorRGBA{12, 18, 32, 252}, theme.accent.withAlpha(220), 1.6f, 0.0f, 44);
        cv.drawTextClipped(304, 174, 330, "LOOP COMPER & AUDITOR",
                           theme.accent.brighten(1.3f), 1, true);

        // Styled Comper Filter Select Dropdown
        {
            static const char* kFilterNames[4] = {"All Passes", "Starred Only", "Clean (KEEP)", "Needs Redo"};
            int fi = std::clamp(state.comper_filter_mode, 0, 3);
            const auto& fr = SelectHitboxes::kComperFilter;
            cv.drawSelectControl(fr.x, fr.y, fr.w, fr.h,
                                 std::string("View: ") + kFilterNames[fi],
                                 theme.fg_primary, theme.accent, theme,
                                 state.open_select == HighwayHudState::SelectId::ComperFilter,
                                 isHovered(fr), selectOpenT(HighwayHudState::SelectId::ComperFilter));
        }

        // Styled Comper Sort Select Dropdown
        {
            static const char* kSortNames[3] = {"Pass Order", "Top Tech", "Top DI"};
            int si = std::clamp(state.comper_sort_mode, 0, 2);
            const auto& sr = SelectHitboxes::kComperSort;
            cv.drawSelectControl(sr.x, sr.y, sr.w, sr.h,
                                 std::string("Sort: ") + kSortNames[si],
                                 theme.fg_primary, theme.cyan, theme,
                                 state.open_select == HighwayHudState::SelectId::ComperSort,
                                 isHovered(sr), selectOpenT(HighwayHudState::SelectId::ComperSort));
        }

        // Close Button
        const auto& cl = CoachHitboxes::kComperCloseBtn;
        const bool cl_hov = isHovered(cl);
        cv.fillGlassCard(cl.x, cl.y, cl.w, cl.h, 8.0f,
                         theme.bg_panel_elev, theme.border_subtle, 1.1f, cl_hov ? 0.9f : 0.0f, 30);
        cv.drawTextCentered(static_cast<int>(cl.x + 0.5f * cl.w), static_cast<int>(cl.y + 10.0f),
                            static_cast<int>(cl.w - 6.0f), "Done  [G]", theme.fg_primary, 1, false);

        const int grid_bars = std::clamp(num_loop_bars, 1, 8);
        cv.drawTextClipped(304, 214, 78, "PASS", theme.fg_muted, 1, false);
        cv.drawTextClipped(384, 214, 78, "RATE", theme.fg_muted, 1, false);
        for (int b = 0; b < grid_bars; ++b) {
            UiRect cr = comperCellRect(0, b, grid_bars);
            char bh[24];
            std::snprintf(bh, sizeof(bh), "BAR %d", loop_bar_start + b);
            cv.drawTextCentered(static_cast<int>(cr.x + 0.5f * cr.w), 214, static_cast<int>(cr.w),
                                bh, theme.fg_primary, 1, true);
        }

        // Filter & sort passes cleanly for display
        std::vector<const CompPassSummary*> visible_passes;
        visible_passes.reserve(state.comp_passes.size());
        for (const auto& ps : state.comp_passes) {
            bool keep = true;
            if (state.comper_filter_mode == 1) {
                keep = ps.starred;
            } else if (state.comper_filter_mode == 2) {
                keep = !ps.trashed && ps.technique_score >= 82.0f;
            } else if (state.comper_filter_mode == 3) {
                keep = false;
                for (const auto& ba : ps.bar_audits) {
                    if (ba.verdict == "REDO_PUNCH_IN" || ba.verdict == "TIGHTEN") {
                        keep = true;
                        break;
                    }
                }
            }
            if (keep) visible_passes.push_back(&ps);
        }
        if (state.comper_sort_mode == 1) {
            std::stable_sort(visible_passes.begin(), visible_passes.end(),
                             [](const CompPassSummary* a, const CompPassSummary* b) {
                                 return a->technique_score > b->technique_score;
                             });
        } else if (state.comper_sort_mode == 2) {
            std::stable_sort(visible_passes.begin(), visible_passes.end(),
                             [](const CompPassSummary* a, const CompPassSummary* b) {
                                 return a->di_score > b->di_score;
                             });
        }

        const int n_rows = std::min<int>(6, static_cast<int>(visible_passes.size()));
        const RiffBarAudit* inspected_bar = nullptr;
        const CompPassSummary* inspected_pass = nullptr;

        if (n_rows == 0) {
            cv.fillGlassCard(302.0f, 254.0f, 836.0f, 124.0f, 12.0f,
                             theme.bg_panel_elev, theme.border_subtle, 1.0f, 0.0f, 24);
            cv.drawTextCentered(720, 296, 780,
                                state.comp_passes.empty()
                                    ? "RECORD A LOOP PASS TO AUTO-AUDIT & COMP TAKES"
                                    : "NO PASSES MATCH THE SELECTED FILTER",
                                theme.fg_primary, 1, true);
            cv.drawTextCentered(720, 324, 780,
                                state.comp_passes.empty()
                                    ? "External NOVA audits pushed via CLI also appear here automatically"
                                    : "Switch View filter above to All Passes to see every recorded take",
                                theme.fg_muted, 1, false);
        }

        for (int r = 0; r < n_rows; ++r) {
            const auto& ps = *visible_passes[static_cast<size_t>(r)];
            const float ry = 242.0f + static_cast<float>(r) * 66.0f;
            const bool is_sel_pass = (ps.pass_index == state.selected_comp_pass);
            if (is_sel_pass) inspected_pass = &ps;

            ColorRGBA row_bg = ps.trashed ? ColorRGBA{26, 15, 20, 224}
                                          : (is_sel_pass ? theme.bg_panel_elev.brighten(1.16f) : theme.bg_panel_elev);
            cv.fillGlassCard(296.0f, ry, 848.0f, 60.0f, 10.0f,
                             row_bg, ps.starred ? theme.warn : theme.border_subtle,
                             ps.starred ? 1.5f : 1.0f, 0.0f, 24);

            char plbl[48];
            std::snprintf(plbl, sizeof(plbl), "PASS %d", ps.pass_index + 1);
            cv.drawTextClipped(306, static_cast<int>(ry + 11.0f), 74, plbl,
                               ps.trashed ? theme.fg_muted : theme.fg_primary, 1, true);
            if (ps.audit_ready) {
                char scbuf[48];
                std::snprintf(scbuf, sizeof(scbuf), "T%.0f D%.0f",
                              static_cast<double>(ps.technique_score), static_cast<double>(ps.di_score));
                cv.drawTextClipped(306, static_cast<int>(ry + 35.0f), 76, scbuf, theme.cyan.brighten(1.2f), 1, false);
            }

            // Clickable Vector Star button
            UiRect sr = comperStarBtnRect(r);
            const bool sr_hov = isHovered(sr);
            cv.fillGlassCard(sr.x, sr.y, sr.w, sr.h, 7.0f,
                             ps.starred ? theme.warn.withAlpha(88) : ColorRGBA{14, 20, 34, 235},
                             ps.starred ? theme.warn.brighten(1.3f) : theme.border_subtle,
                             1.1f, sr_hov ? 0.85f : 0.0f, 22);
            cv.drawStarIcon(sr.x + 0.5f * sr.w, sr.y + 0.5f * sr.h, 8.5f,
                            ps.starred ? theme.warn.brighten(1.35f) : theme.fg_muted, ps.starred);

            // Clickable Vector Trash button
            UiRect tr = comperTrashBtnRect(r);
            const bool tr_hov = isHovered(tr);
            cv.fillGlassCard(tr.x, tr.y, tr.w, tr.h, 7.0f,
                             ps.trashed ? theme.danger.withAlpha(92) : ColorRGBA{14, 20, 34, 235},
                             ps.trashed ? theme.danger.brighten(1.25f) : theme.border_subtle,
                             1.1f, tr_hov ? 0.85f : 0.0f, 22);
            cv.drawTrashIcon(tr.x + 0.5f * tr.w, tr.y + 0.5f * tr.h, 14.0f,
                             ps.trashed ? theme.danger.brighten(1.35f) : theme.fg_muted);

            // Per-bar audit cells
            for (int b = 0; b < grid_bars; ++b) {
                UiRect cr = comperCellRect(r, b, grid_bars);
                const bool cr_hov = isHovered(cr);
                const RiffBarAudit* ba = nullptr;
                for (const auto& item : ps.bar_audits) {
                    if (item.bar_index == b) {
                        ba = &item;
                        break;
                    }
                }
                const bool is_winner = (!ps.trashed && static_cast<int>(state.comp_winning_pass[static_cast<size_t>(b)]) == ps.pass_index);
                const bool is_sel_cell = (is_sel_pass && b == state.selected_comp_bar);
                if (is_sel_cell && ba) inspected_bar = ba;

                ColorRGBA vcol = ba ? auditVerdictColor(ba->verdict) : theme.fg_muted;
                ColorRGBA cbg = ps.trashed ? ColorRGBA{22, 16, 20, 190} : vcol.withAlpha(is_sel_cell ? 78 : 34);
                ColorRGBA cbd = is_sel_cell ? ColorRGBA{255, 255, 255, 245}
                                            : (is_winner ? theme.warn.brighten(1.25f) : vcol.withAlpha(185));
                cv.fillGlassCard(cr.x, cr.y, cr.w, cr.h, 8.0f, cbg, cbd,
                                 (is_sel_cell || is_winner) ? 1.8f : 1.1f, cr_hov ? 0.65f : 0.0f, 24);

                const char* vtxt = ba ? auditShortLabel(ba->verdict) : "--";
                cv.drawTextCentered(static_cast<int>(cr.x + 0.5f * cr.w), static_cast<int>(cr.y + 6.0f),
                                    static_cast<int>(cr.w - 8.0f), vtxt,
                                    ps.trashed ? theme.fg_muted : vcol.brighten(1.35f), 1, true);
                if (ba) {
                    char bsc[32];
                    std::snprintf(bsc, sizeof(bsc), "%.0f", static_cast<double>(ba->technique_score));
                    cv.drawTextCentered(static_cast<int>(cr.x + 0.5f * cr.w),
                                        static_cast<int>(cr.y + 23.0f),
                                        static_cast<int>(cr.w - 8.0f), bsc,
                                        is_winner ? theme.warn.brighten(1.35f) : theme.fg_primary, 1, false);
                    if (is_winner) {
                        // Place winner star on the score row corner so it NEVER collides with TIGHT/KEEP/REDO!
                        cv.drawStarIcon(cr.x + cr.w - 11.0f, cr.y + 29.0f, 4.8f, theme.warn.brighten(1.35f), true);
                    }
                    // Subtle animated score bar along bottom of cell
                    float bw_max = std::max(8.0f, cr.w - 16.0f);
                    cv.fillRoundedRect(cr.x + 8.0f, cr.y + cr.h - 7.0f, bw_max, 3.5f, 1.5f, ColorRGBA{8, 12, 22, 220});
                    cv.fillRoundedRect(cr.x + 8.0f, cr.y + cr.h - 7.0f,
                                       bw_max * std::clamp(ba->technique_score / 100.0f, 0.05f, 1.0f),
                                       3.5f, 1.5f, ps.trashed ? theme.fg_muted : vcol);
                }
            }
        }

        // Clear overflow hint when more than 6 passes match the active filter
        if (visible_passes.size() > 6u) {
            char ov_buf[128];
            std::snprintf(ov_buf, sizeof(ov_buf),
                          "SHOWING 6 OF %zu PASSES  -  USE VIEW / SORT FILTERS ABOVE TO INSPECT MORE",
                          visible_passes.size());
            cv.drawTextCentered(720, 640, 820, ov_buf, theme.warn.brighten(1.22f), 1, false);
        }

        if (!inspected_bar && !state.bar_audits.empty()) {
            for (const auto& ba : state.bar_audits) {
                if (ba.bar_index == state.selected_comp_bar) {
                    inspected_bar = &ba;
                    break;
                }
            }
            if (!inspected_bar) inspected_bar = &state.bar_audits.front();
        }

        // Inspector Footer (y: 658..818)
        cv.fillGlassCard(296.0f, 658.0f, 848.0f, 160.0f, 12.0f,
                         theme.bg_panel_elev, theme.border_subtle, 1.15f, 0.0f, 28);
        if (inspected_bar) {
            ColorRGBA icol = auditVerdictColor(inspected_bar->verdict);
            int b_disp = chart.beatToBarNumber(inspected_bar->start_beat);
            const char* pretty_verdict = (inspected_bar->verdict == "REDO_PUNCH_IN") ? "REDO PUNCH-IN"
                                         : ((inspected_bar->verdict == "TIGHTEN") ? "TIGHTEN" : "KEEP");

            // Human-readable bar + verdict pill
            char bar_pill[32];
            std::snprintf(bar_pill, sizeof(bar_pill), "BAR %d", b_disp);
            cv.fillRoundedRect(314.0f, 672.0f, 68.0f, 24.0f, 6.0f, theme.accent.withAlpha(54), theme.accent, 1.0f);
            cv.drawTextCentered(348, 678, 60, bar_pill, ColorRGBA{255, 255, 255, 255}, 1, true);

            cv.fillRoundedRect(390.0f, 672.0f, 138.0f, 24.0f, 6.0f, icol.withAlpha(64), icol.brighten(1.2f), 1.1f);
            cv.drawTextCentered(459, 678, 130, pretty_verdict, icol.brighten(1.35f), 1, true);

            // Tech & DI mini progress gauges
            char t_lbl[32], d_lbl[32];
            std::snprintf(t_lbl, sizeof(t_lbl), "TECH %.0f", static_cast<double>(inspected_bar->technique_score));
            std::snprintf(d_lbl, sizeof(d_lbl), "DI %.0f", static_cast<double>(inspected_bar->di_score));
            cv.drawTextClipped(544, 678, 84, t_lbl, theme.cyan.brighten(1.25f), 1, true);
            cv.fillRoundedRect(628.0f, 681.0f, 88.0f, 7.0f, 3.5f, ColorRGBA{10, 15, 28, 230});
            cv.fillRoundedRect(628.0f, 681.0f, 88.0f * std::clamp(inspected_bar->technique_score / 100.0f, 0.04f, 1.0f),
                               7.0f, 3.5f, theme.cyan);

            cv.drawTextClipped(732, 678, 68, d_lbl, theme.ok.brighten(1.25f), 1, true);
            cv.fillRoundedRect(800.0f, 681.0f, 88.0f, 7.0f, 3.5f, ColorRGBA{10, 15, 28, 230});
            cv.fillRoundedRect(800.0f, 681.0f, 88.0f * std::clamp(inspected_bar->di_score / 100.0f, 0.04f, 1.0f),
                               7.0f, 3.5f, (inspected_bar->di_flag == "CLIPPED") ? theme.danger : theme.ok);

            if (!inspected_bar->di_flag.empty() && inspected_bar->di_flag != "OK") {
                cv.fillRoundedRect(904.0f, 672.0f, 118.0f, 24.0f, 6.0f, theme.danger.withAlpha(68), theme.danger, 1.0f);
                cv.drawTextCentered(963, 678, 110, "DI: " + inspected_bar->di_flag, theme.danger.brighten(1.35f), 1, true);
            }

            cv.drawTextWrapped(314, 708, 812, 16, 2,
                               "COACH: " + (inspected_bar->short_cue.empty() ? std::string("Clean take") : inspected_bar->short_cue),
                               theme.fg_primary, 1, true);

            std::string rig_str = "AMP RIG FIT: " + friendlyAmpRigName(
                !inspected_bar->amp_rig_hint.empty()
                    ? inspected_bar->amp_rig_hint
                    : (inspected_pass ? inspected_pass->best_amp_rig : state.latest_amp_rig));
            cv.drawTextClipped(314, 750, 560, rig_str, theme.cyan.brighten(1.25f), 1, false);
            cv.drawTextClipped(314, 778, 560,
                               "Star boosts pass (+8%)  |  Trash excludes pass from auto-comp",
                               theme.fg_muted, 1, false);

            // Prominent 1-Click PUNCH-IN REDO Button
            const auto& pb = CoachHitboxes::kComperPunchInBtn;
            const bool pb_hov = isHovered(pb);
            ColorRGBA pcol = (inspected_bar->verdict == "KEEP") ? theme.accent : icol;
            cv.fillGlassCard(pb.x, pb.y, pb.w, pb.h, 9.0f,
                             pcol.withAlpha(pb_hov ? 112 : 84), pcol.brighten(1.3f), 1.5f, pb_hov ? 0.8f : 0.0f, 44);
            char pbtn[48];
            std::snprintf(pbtn, sizeof(pbtn), "PUNCH-IN REDO BAR %d", b_disp);
            cv.drawTextCentered(static_cast<int>(pb.x + 0.5f * pb.w), static_cast<int>(pb.y + 16.0f),
                                static_cast<int>(pb.w - 12.0f), pbtn, ColorRGBA{255, 255, 255, 255}, 1, true);
        } else {
            cv.drawTextClipped(314, 718, 812, "No bar technique audits yet - record a loop pass to populate take scores.",
                               theme.fg_muted, 1, false);
        }
    }

    // ========================================================================
    // ZONE E4: Precision Chromatic Tuner & String Reference Focus View (tuner_focus)
    // ========================================================================
    if (state.tuner_focus && !state.show_comper_overlay && !state.show_help_overlay) {
        const float mt = std::clamp(anim.tuner_modal_t > 0.01f ? anim.tuner_modal_t : 1.0f, 0.0f, 1.0f);
        cv.fillScrim(5, 8, 16, static_cast<uint8_t>(188.0f * mt));
        cv.fillSoftShadow(280.0f, 152.0f, 880.0f, 682.0f, 16.0f, mt);
        cv.fillGlassCard(280.0f, 152.0f, 880.0f, 682.0f, 16.0f,
                         ColorRGBA{12, 18, 32, 252}, theme.accent.withAlpha(220), 1.6f, 0.0f, 44);
        cv.drawTextClipped(304, 174, 440, "PRECISION CHROMATIC TUNER", theme.accent.brighten(1.3f), 1, true);

        // Tuning Select Dropdown right inside the Tuner Header
        {
            const auto& tr = SelectHitboxes::kTunerTuning;
            cv.drawSelectControl(tr.x, tr.y, tr.w, tr.h, tuningShortLabel(chart),
                                 theme.fg_primary, theme.accent, theme,
                                 state.open_select == HighwayHudState::SelectId::TunerTuning,
                                 isHovered(tr), selectOpenT(HighwayHudState::SelectId::TunerTuning));
        }

        // Close Button
        const auto& cl = CoachHitboxes::kModalCloseBtn;
        const bool cl_hov = isHovered(cl);
        cv.fillGlassCard(cl.x, cl.y, cl.w, cl.h, 8.0f,
                         theme.bg_panel_elev, theme.border_subtle, 1.1f, cl_hov ? 0.9f : 0.0f, 30);
        cv.drawTextCentered(static_cast<int>(cl.x + 0.5f * cl.w), static_cast<int>(cl.y + 10.0f),
                            static_cast<int>(cl.w - 6.0f), "Done  [T]", theme.fg_primary, 1, false);

        // Hero Note Readout + Radial Glow + Hz & Cents Pill
        if (state.pitch_detected) {
            cv.fillRadialGlow(720.0f, 296.0f, 190.0f, 92.0f, tune_col, 0.28f);
        }
        cv.fillGlassCard(570.0f, 224.0f, 300.0f, 136.0f, 18.0f,
                         ColorRGBA{9, 14, 26, 245}, tune_col.withAlpha(220), 1.8f, 0.0f, 36);
        cv.drawTextCentered(720, 246, 260, note_str, theme.fg_primary, 4, true);

        char hero_sub[96];
        if (state.pitch_detected) {
            double hz = 440.0 * std::pow(2.0, ((static_cast<double>(state.detected_midi) + disp_cents / 100.0) - 69.0) / 12.0);
            std::snprintf(hero_sub, sizeof(hero_sub), "%+.1f cents  |  %.1f Hz", disp_cents, hz);
        } else {
            std::snprintf(hero_sub, sizeof(hero_sub), "Pluck a string to lock pitch");
        }
        cv.drawTextCentered(720, 326, 280, hero_sub, tune_col.brighten(1.28f), 1, true);

        // Wide Precision Cents Meter (-50 .. 0 .. +50 ct)
        const float tm_x = 340.0f;
        const float tm_w = 760.0f;
        const float tm_cx = tm_x + 0.5f * tm_w;
        const float tm_y = 392.0f;
        cv.fillRoundedRect(tm_x, tm_y, tm_w, 44.0f, 11.0f, ColorRGBA{8, 12, 22, 246}, theme.border_subtle, 1.1f);
        // Sweet spot (+-5c)
        float sweet_hw = tm_w * 0.05f;
        cv.fillRoundedRect(tm_cx - sweet_hw, tm_y + 4.0f, sweet_hw * 2.0f, 36.0f, 6.0f, theme.ok.withAlpha(56));
        for (int c = -50; c <= 50; c += 10) {
            float tx = tm_cx + (static_cast<float>(c) / 50.0f) * (0.5f * tm_w - 22.0f);
            bool is_zero = (c == 0);
            cv.drawLineAA(tx, is_zero ? (tm_y + 3.0f) : (tm_y + 12.0f),
                          tx, is_zero ? (tm_y + 41.0f) : (tm_y + 32.0f),
                          is_zero ? 2.2f : 1.2f,
                          is_zero ? theme.ok.brighten(1.2f) : theme.border_subtle);
            if (c == -50 || c == -20 || c == 0 || c == 20 || c == 50) {
                char tc[16];
                if (c == 0) std::snprintf(tc, sizeof(tc), "0c");
                else std::snprintf(tc, sizeof(tc), "%+dc", c);
                cv.drawTextCentered(static_cast<int>(tx), static_cast<int>(tm_y + 52.0f), 46, tc,
                                    is_zero ? theme.ok.brighten(1.2f) : theme.fg_muted, 1, false);
            }
        }
        if (state.pitch_detected) {
            float nx = tm_cx + static_cast<float>(std::clamp(disp_cents / 50.0, -1.0, 1.0)) * (0.5f * tm_w - 22.0f);
            cv.fillRadialGlow(nx, tm_y + 22.0f, 26.0f, 20.0f, tune_col, 0.55f);
            cv.drawLineAA(nx, tm_y - 3.0f, nx, tm_y + 47.0f, 4.4f, tune_col.brighten(1.35f));
        }

        // Active Tuning String Reference Cards (highlights nearest target string automatically!)
        cv.drawTextClipped(340, 486, 760, "ACTIVE TUNING STRINGS (CLOSEST TARGET HIGHLIGHTED)", theme.fg_muted, 1, false);
        int nearest_s = -1;
        double nearest_semi = 999.0;
        if (state.pitch_detected) {
            double det_cont = static_cast<double>(state.detected_midi) + disp_cents / 100.0;
            for (int s = 0; s < n_strings; ++s) {
                int tgt_m = (s < static_cast<int>(chart.tuning.size())) ? chart.tuning[static_cast<size_t>(s)] : (40 + s * 5);
                if (n_strings == 4 && tgt_m >= 38) tgt_m -= 12; // Sounding bass octave E1=28..G2=43
                double d = std::fabs(det_cont - static_cast<double>(tgt_m));
                if (d < nearest_semi) {
                    nearest_semi = d;
                    nearest_s = s;
                }
            }
            if (nearest_semi > 4.5) nearest_s = -1;
        }

        const float card_gap = 12.0f;
        const float card_w = (760.0f - card_gap * static_cast<float>(n_strings - 1)) / static_cast<float>(n_strings);
        for (int s = 0; s < n_strings; ++s) {
            float sx = 340.0f + static_cast<float>(s) * (card_w + card_gap);
            ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
            bool is_near = (s == nearest_s);
            int tgt_m = (s < static_cast<int>(chart.tuning.size())) ? chart.tuning[static_cast<size_t>(s)] : (40 + s * 5);
            if (n_strings == 4 && tgt_m >= 38) tgt_m -= 12;
            double tgt_hz = 440.0 * std::pow(2.0, (static_cast<double>(tgt_m) - 69.0) / 12.0);

            cv.fillGlassCard(sx, 512.0f, card_w, 128.0f, 11.0f,
                             is_near ? scol.withAlpha(56) : theme.bg_panel_elev,
                             is_near ? scol.brighten(1.3f) : scol.withAlpha(140),
                             is_near ? 2.0f : 1.1f, 0.0f, 32);
            char str_no[24];
            std::snprintf(str_no, sizeof(str_no), "STR %d", n_strings - s);
            cv.drawTextCentered(static_cast<int>(sx + 0.5f * card_w), 526, static_cast<int>(card_w - 8.0f),
                                str_no, theme.fg_muted, 1, false);
            cv.drawTextCentered(static_cast<int>(sx + 0.5f * card_w), 554, static_cast<int>(card_w - 8.0f),
                                midiToNoteName(tgt_m, prefer_flats),
                                is_near ? ColorRGBA{255, 255, 255, 255} : scol.brighten(1.25f), 2, true);
            char hz_s[32];
            std::snprintf(hz_s, sizeof(hz_s), "%.1f Hz", tgt_hz);
            cv.drawTextCentered(static_cast<int>(sx + 0.5f * card_w), 604, static_cast<int>(card_w - 8.0f),
                                hz_s, theme.fg_muted, 1, false);
        }

        // Wide Live Bend Pitch Meter (y: 676..800)
        cv.fillGlassCard(340.0f, 672.0f, 760.0f, 122.0f, 12.0f,
                         theme.bg_panel_elev, theme.border_subtle, 1.1f, 0.0f, 26);
        cv.drawTextClipped(362, 688, 300, "LIVE STRING BEND MONITOR", theme.fg_muted, 1, false);
        cv.drawTextClipped(860, 688, 220, bend_lbl, theme.warm.brighten(1.25f), 1, true);
        // Wide Live Bend Pitch Meter (centered ticks aligned directly under each step!)
        const float bm_x = 398.0f;
        const float bm_w = 644.0f;
        cv.fillRoundedRect(bm_x - 2.0f, 718.0f, bm_w + 4.0f, 30.0f, 8.0f, ColorRGBA{8, 12, 22, 245}, theme.border_subtle, 1.0f);
        if (disp_bend > 1.0) {
            float bw = bm_w * static_cast<float>(std::clamp(disp_bend / 300.0, 0.0, 1.0));
            cv.fillRoundedRect(bm_x, 720.0f, bw, 26.0f, 6.0f, theme.warm.withAlpha(215));
        }
        static const char* kBLbls[4] = {"0c", "+100c (Half)", "+200c (Whole)", "+300c (1.5)"};
        for (int b_step = 0; b_step <= 3; ++b_step) {
            float bx = bm_x + bm_w * (static_cast<float>(b_step) / 3.0f);
            cv.drawLineAA(bx, 714.0f, bx, 752.0f, 1.5f, b_step == 0 ? theme.fg_muted : theme.border_subtle);
            cv.drawTextCentered(static_cast<int>(std::lround(bx)), 760, 124,
                                kBLbls[b_step], theme.fg_muted, 1, false);
        }
    }

    // ========================================================================
    // ZONE F: Keyboard Shortcuts Modal Overlay (100% Unclipped + Scrim + Close)
    // ========================================================================
    if (state.show_help_overlay) {
        const float mt = std::clamp(anim.help_modal_t > 0.01f ? anim.help_modal_t : 1.0f, 0.0f, 1.0f);
        cv.fillScrim(5, 8, 16, static_cast<uint8_t>(188.0f * mt));
        cv.fillSoftShadow(280.0f, 152.0f, 880.0f, 682.0f, 16.0f, mt);
        cv.fillGlassCard(280.0f, 152.0f, 880.0f, 682.0f, 16.0f,
                         ColorRGBA{12, 18, 32, 252}, theme.accent.withAlpha(220), 1.6f, 0.0f, 44);
        cv.drawTextClipped(308, 174, 620, "NOVA RIFF  -  KEYBOARD SHORTCUTS", theme.accent.brighten(1.3f), 1, true);

        const auto& cl = CoachHitboxes::kModalCloseBtn;
        const bool cl_hov = isHovered(cl);
        cv.fillGlassCard(cl.x, cl.y, cl.w, cl.h, 8.0f,
                         theme.bg_panel_elev, theme.border_subtle, 1.1f, cl_hov ? 0.9f : 0.0f, 30);
        cv.drawTextCentered(static_cast<int>(cl.x + 0.5f * cl.w), static_cast<int>(cl.y + 10.0f),
                            static_cast<int>(cl.w - 6.0f), "Done  [?]", theme.fg_primary, 1, false);

        // Two spacious Apple-style grouped cards (each 408px wide -> zero truncation!)
        cv.fillGlassCard(304.0f, 222.0f, 408.0f, 488.0f, 12.0f, theme.bg_panel_elev, theme.border_subtle, 1.0f, 0.0f, 24);
        cv.fillGlassCard(728.0f, 222.0f, 408.0f, 488.0f, 12.0f, theme.bg_panel_elev, theme.border_subtle, 1.0f, 0.0f, 24);

        cv.drawTextClipped(324, 240, 368, "PLAYBACK & PRACTICE", theme.cyan.brighten(1.25f), 1, true);
        cv.drawTextClipped(748, 240, 368, "COMPER, TUNER & VIEW", theme.warm.brighten(1.25f), 1, true);

        const std::pair<const char*, const char*> kLeftKeys[] = {
            {"SPACE",  "Play or pause Bitwig & highway"},
            {"P",      "Toggle Practice slow-down mode"},
            {"R",      "Toggle Riff Repeater loop mode"},
            {"[ / ]",  "Nudge speed -5% or +5%"},
            {"- / =",  "Shift loop range -4 / +4 bars"},
            {"W",      "Toggle Wait-For-Note freeze"},
            {"1 .. 5", "Set Dynamic Difficulty 1 to 5"},
        };
        const std::pair<const char*, const char*> kRightKeys[] = {
            {"C",       "Drop stitched comp clip to DAW"},
            {"G",       "Open or close Loop Comper view"},
            {"M",       "Switch Replace vs Layer mode"},
            {"I",       "Flip Rocksmith vs Tab strings"},
            {"T",       "Open Precision Chromatic Tuner"},
            {"? / F1",  "Toggle keyboard shortcuts modal"},
            {"ESC / Q", "Close menu/modal  |  Quit"},
        };

        for (int i = 0; i < 7; ++i) {
            int ry = 274 + i * 58;
            cv.fillGlassCard(324.0f, static_cast<float>(ry), 84.0f, 34.0f, 7.0f,
                             ColorRGBA{10, 15, 28, 242}, theme.accent.withAlpha(175), 1.1f, 0.0f, 24);
            cv.drawTextCentered(366, ry + 11, 76, kLeftKeys[i].first, theme.warm.brighten(1.28f), 1, true);
            cv.drawTextClipped(420, ry + 11, 284, kLeftKeys[i].second, theme.fg_primary, 1, false);

            cv.fillGlassCard(748.0f, static_cast<float>(ry), 84.0f, 34.0f, 7.0f,
                             ColorRGBA{10, 15, 28, 242}, theme.accent.withAlpha(175), 1.1f, 0.0f, 24);
            cv.drawTextCentered(790, ry + 11, 76, kRightKeys[i].first, theme.warm.brighten(1.28f), 1, true);
            cv.drawTextClipped(844, ry + 11, 284, kRightKeys[i].second, theme.fg_primary, 1, false);
        }

        // Helpful tip footer banner
        cv.fillGlassCard(304.0f, 728.0f, 832.0f, 84.0f, 12.0f,
                         theme.accent.withAlpha(24), theme.accent.withAlpha(140), 1.1f, 0.0f, 22);
        cv.drawTextCentered(720, 748, 800,
                            "All settings (Instrument, Tuning, Speed, Difficulty, String Order, Amp Rig & Drop Mode)",
                            theme.fg_primary, 1, true);
        cv.drawTextCentered(720, 774, 800,
                            "are also clickable via the styled Select dropdowns in the header and side panels.",
                            theme.fg_muted, 1, false);
    }

    // ========================================================================
    // TOP-MOST LAYER: Floating Animated Select Dropdown Popover Menu
    // ========================================================================
    {
        const auto active_sel = (state.open_select != HighwayHudState::SelectId::None)
                                    ? state.open_select
                                    : anim.animating_select;
        const float raw_t = (state.open_select != HighwayHudState::SelectId::None && !state.ui_anim.initialized)
                                ? 1.0f
                                : anim.dropdown_open_t;
        if (active_sel != HighwayHudState::SelectId::None && raw_t > 0.02f) {
            const auto opts = selectOptions(active_sel, chart, state);
            if (!opts.empty()) {
                bool opens_up = false;
                UiRect full_menu = selectMenuRect(active_sel, opts.size(), &opens_up);
                // Smooth ease-out cubic reveal
                const float inv_t = 1.0f - std::clamp(raw_t, 0.0f, 1.0f);
                const float ease_t = 1.0f - inv_t * inv_t * inv_t;
                const float anim_h = std::max(24.0f, full_menu.h * (0.25f + 0.75f * ease_t));
                const float anim_y = opens_up ? (full_menu.y + full_menu.h - anim_h) : full_menu.y;
                const uint8_t pop_a = static_cast<uint8_t>(std::clamp(250.0f * ease_t, 0.0f, 250.0f));

                cv.fillSoftShadow(full_menu.x, anim_y, full_menu.w, anim_h, 11.0f, ease_t);
                cv.fillGlassCard(full_menu.x, anim_y, full_menu.w, anim_h, 11.0f,
                                 ColorRGBA{14, 21, 38, pop_a},
                                 theme.accent.withAlpha(static_cast<uint8_t>(225.0f * ease_t)),
                                 1.4f, 0.0f, static_cast<uint8_t>(48.0f * ease_t));

                if (ease_t > 0.35f) {
                    const float text_a_f = std::clamp((ease_t - 0.35f) / 0.65f, 0.0f, 1.0f);
                    const uint8_t ta = static_cast<uint8_t>(255.0f * text_a_f);
                    for (size_t i = 0; i < opts.size(); ++i) {
                        UiRect orct = selectOptionRect(active_sel, opts.size(), i);
                        if (orct.y < anim_y + 2.0f || orct.y + orct.h > anim_y + anim_h - 2.0f) continue;

                        const bool is_hov = (static_cast<int>(i) == state.hovered_select_option) ||
                                            orct.contains(state.mouse_x, state.mouse_y);
                        const bool is_sel = opts[i].selected;

                        if (is_hov) {
                            cv.fillRoundedRect(orct.x, orct.y, orct.w, orct.h, 7.0f,
                                               theme.accent.withAlpha(static_cast<uint8_t>(96.0f * text_a_f)),
                                               theme.accent.withAlpha(static_cast<uint8_t>(185.0f * text_a_f)), 1.0f);
                        } else if (is_sel) {
                            cv.fillRoundedRect(orct.x, orct.y, orct.w, orct.h, 7.0f,
                                               theme.accent.withAlpha(static_cast<uint8_t>(44.0f * text_a_f)));
                        }

                        ColorRGBA lcol = (is_hov || is_sel) ? ColorRGBA{255, 255, 255, ta}
                                                            : theme.fg_primary.withAlpha(ta);
                        cv.drawTextClipped(static_cast<int>(orct.x + 10.0f),
                                           static_cast<int>(orct.y + 8.0f),
                                           static_cast<int>(orct.w - 32.0f),
                                           opts[i].label, lcol, 1, is_sel || is_hov);

                        if (is_sel) {
                            cv.drawCheckIcon(orct.x + orct.w - 15.0f, orct.y + 0.5f * orct.h,
                                             10.0f, theme.accent.brighten(1.35f).withAlpha(ta));
                        }
                    }
                }
            }
        }
    }

    // Aspect-preserving letterbox resize with gamma-correct area-box downsampling (crisp at 800x500!)
    // and sharp-bilinear upsampling (crisp on HiDPI / ultrawide, zero anisotropic stretch!)
    if (!direct_1440) {
        const LetterboxRect lb = computeLetterboxRect(width, height);
        const ColorRGBA matte = ColorRGBA::lerp(theme.bg_deep, ColorRGBA{3, 5, 10, 255}, 0.60f);
        const size_t total_px = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0; i < total_px; ++i) {
            out_rgba[i * 4u + 0] = matte.r;
            out_rgba[i * 4u + 1] = matte.g;
            out_rgba[i * 4u + 2] = matte.b;
            out_rgba[i * 4u + 3] = 255;
        }

        const float inv_sx = static_cast<float>(kDesignWidth) / static_cast<float>(lb.w);
        const float inv_sy = static_cast<float>(kDesignHeight) / static_cast<float>(lb.h);
        const bool downscale = (lb.w < kDesignWidth || lb.h < kDesignHeight);

        if (downscale) {
            // Gamma-2.0 area-box average preserves 1px strokes cleanly at 800x500 / 860x1400!
            for (int dy = 0; dy < lb.h; ++dy) {
                const float sy0 = static_cast<float>(dy) * inv_sy;
                const float sy1 = static_cast<float>(dy + 1) * inv_sy;
                const int iy0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, kDesignHeight - 1);
                const int iy1 = std::clamp(static_cast<int>(std::ceil(sy1)) - 1, iy0, kDesignHeight - 1);
                const int out_y = lb.y + dy;

                for (int dx = 0; dx < lb.w; ++dx) {
                    const float sx0 = static_cast<float>(dx) * inv_sx;
                    const float sx1 = static_cast<float>(dx + 1) * inv_sx;
                    const int ix0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, kDesignWidth - 1);
                    const int ix1 = std::clamp(static_cast<int>(std::ceil(sx1)) - 1, ix0, kDesignWidth - 1);

                    float ar = 0.0f, ag = 0.0f, ab = 0.0f, wsum = 0.0f;
                    for (int sy = iy0; sy <= iy1; ++sy) {
                        const float wy = std::min(sy1, static_cast<float>(sy + 1)) -
                                         std::max(sy0, static_cast<float>(sy));
                        if (wy <= 0.0f) continue;
                        const uint8_t* row = design_buf.data() + static_cast<size_t>(sy) * kDesignWidth * 4u;
                        for (int sx = ix0; sx <= ix1; ++sx) {
                            const float wx = std::min(sx1, static_cast<float>(sx + 1)) -
                                             std::max(sx0, static_cast<float>(sx));
                            if (wx <= 0.0f) continue;
                            const float wt = wx * wy;
                            const uint8_t* sp = row + static_cast<size_t>(sx) * 4u;
                            const float fr = static_cast<float>(sp[0]);
                            const float fg = static_cast<float>(sp[1]);
                            const float fb = static_cast<float>(sp[2]);
                            ar += fr * fr * wt;
                            ag += fg * fg * wt;
                            ab += fb * fb * wt;
                            wsum += wt;
                        }
                    }
                    const float inv_w = (wsum > 1e-6f) ? (1.0f / wsum) : 0.0f;
                    uint8_t* dst = out_rgba.data() +
                                   (static_cast<size_t>(out_y) * static_cast<size_t>(width) +
                                    static_cast<size_t>(lb.x + dx)) * 4u;
                    dst[0] = static_cast<uint8_t>(std::clamp(std::sqrt(ar * inv_w), 0.0f, 255.0f));
                    dst[1] = static_cast<uint8_t>(std::clamp(std::sqrt(ag * inv_w), 0.0f, 255.0f));
                    dst[2] = static_cast<uint8_t>(std::clamp(std::sqrt(ab * inv_w), 0.0f, 255.0f));
                    dst[3] = 255;
                }
            }
        } else {
            // Sharp-bilinear upscale (keeps 1px glyph edges crisp on HiDPI/ultrawide!)
            const float sharp_w = std::clamp(0.5f * inv_sx, 0.08f, 0.5f);
            auto smoothCoord = [sharp_w](float p) -> float {
                const float fl = std::floor(p);
                const float fr = p - fl;
                const float t = std::clamp((fr - (0.5f - sharp_w)) / (2.0f * sharp_w), 0.0f, 1.0f);
                return fl + t * t * (3.0f - 2.0f * t);
            };
            for (int dy = 0; dy < lb.h; ++dy) {
                const float fy = smoothCoord((static_cast<float>(dy) + 0.5f) * inv_sy - 0.5f);
                const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, kDesignHeight - 1);
                const int y1 = std::min(kDesignHeight - 1, y0 + 1);
                const float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
                const int out_y = lb.y + dy;

                for (int dx = 0; dx < lb.w; ++dx) {
                    const float fx = smoothCoord((static_cast<float>(dx) + 0.5f) * inv_sx - 0.5f);
                    const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, kDesignWidth - 1);
                    const int x1 = std::min(kDesignWidth - 1, x0 + 1);
                    const float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

                    const uint8_t* p00 = design_buf.data() + (static_cast<size_t>(y0) * kDesignWidth + x0) * 4u;
                    const uint8_t* p10 = design_buf.data() + (static_cast<size_t>(y0) * kDesignWidth + x1) * 4u;
                    const uint8_t* p01 = design_buf.data() + (static_cast<size_t>(y1) * kDesignWidth + x0) * 4u;
                    const uint8_t* p11 = design_buf.data() + (static_cast<size_t>(y1) * kDesignWidth + x1) * 4u;

                    uint8_t* dst = out_rgba.data() +
                                   (static_cast<size_t>(out_y) * static_cast<size_t>(width) +
                                    static_cast<size_t>(lb.x + dx)) * 4u;
                    for (int c = 0; c < 3; ++c) {
                        const float top_v = p00[c] + (p10[c] - p00[c]) * wx;
                        const float bot_v = p01[c] + (p11[c] - p01[c]) * wx;
                        dst[c] = static_cast<uint8_t>(std::clamp(top_v + (bot_v - top_v) * wy, 0.0f, 255.0f));
                    }
                    dst[3] = 255;
                }
            }
        }

        // Subtle 1px matte-edge seam separating fitted 16:10 canvas from dark bars
        if (lb.x > 0 || lb.y > 0) {
            const ColorRGBA edge = theme.border_subtle.withAlpha(110);
            auto putEdge = [&](int px_i, int py_i) {
                if (px_i < 0 || px_i >= width || py_i < 0 || py_i >= height) return;
                uint8_t* d = out_rgba.data() + (static_cast<size_t>(py_i) * width + px_i) * 4u;
                d[0] = static_cast<uint8_t>((edge.r * edge.a + d[0] * (255u - edge.a) + 127u) / 255u);
                d[1] = static_cast<uint8_t>((edge.g * edge.a + d[1] * (255u - edge.a) + 127u) / 255u);
                d[2] = static_cast<uint8_t>((edge.b * edge.a + d[2] * (255u - edge.a) + 127u) / 255u);
            };
            if (lb.y > 0) {
                for (int x = lb.x; x < lb.x + lb.w; ++x) {
                    putEdge(x, lb.y - 1);
                    putEdge(x, lb.y + lb.h);
                }
            }
            if (lb.x > 0) {
                for (int y = lb.y; y < lb.y + lb.h; ++y) {
                    putEdge(lb.x - 1, y);
                    putEdge(lb.x + lb.w, y);
                }
            }
        }
    }
}

bool HighwayRenderer::renderPreviewPng(const std::string& out_png_path,
                                       int width,
                                       int height,
                                       const RiffChart& chart,
                                       const HighwayHudState& state,
                                       const OmarchyTheme& theme,
                                       std::string* err) {
    width = (width > 0) ? width : 1440;
    height = (height > 0) ? height : 900;

    std::vector<uint8_t> rgba;
    renderToRgbaBuffer(width, height, chart, state, theme, rgba);

    // Pack PNG scanlines (filter byte 0 = None per row + width * 4 RGBA bytes)
    const size_t row_bytes = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> raw_scanlines(static_cast<size_t>(height) * (1u + row_bytes));
    for (int y = 0; y < height; ++y) {
        uint8_t* dst = raw_scanlines.data() + static_cast<size_t>(y) * (1u + row_bytes);
        dst[0] = 0; // Filter type 0 (None)
        std::memcpy(dst + 1, rgba.data() + static_cast<size_t>(y) * row_bytes, row_bytes);
    }

    uLongf comp_cap = compressBound(static_cast<uLong>(raw_scanlines.size()));
    std::vector<uint8_t> idat_data(comp_cap);
    if (compress2(idat_data.data(), &comp_cap,
                  raw_scanlines.data(), static_cast<uLong>(raw_scanlines.size()),
                  Z_BEST_SPEED) != Z_OK) {
        if (err) *err = "zlib compress2 failed while encoding PNG";
        return false;
    }
    idat_data.resize(comp_cap);

    FILE* fp = std::fopen(out_png_path.c_str(), "wb");
    if (!fp) {
        if (err) *err = "failed to open output PNG file: " + out_png_path;
        return false;
    }

    auto writeBE32 = [](uint8_t* dst, uint32_t v) {
        dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        dst[3] = static_cast<uint8_t>(v & 0xFFu);
    };

    auto writeChunk = [&](const char type[4], const uint8_t* payload, size_t len) -> bool {
        uint8_t len_be[4];
        writeBE32(len_be, static_cast<uint32_t>(len));
        if (std::fwrite(len_be, 1, 4, fp) != 4) return false;
        if (std::fwrite(type, 1, 4, fp) != 4) return false;
        if (len > 0 && std::fwrite(payload, 1, len, fp) != len) return false;

        uLong crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, reinterpret_cast<const Bytef*>(type), 4);
        if (len > 0) crc = crc32(crc, payload, static_cast<uInt>(len));
        uint8_t crc_be[4];
        writeBE32(crc_be, static_cast<uint32_t>(crc));
        return std::fwrite(crc_be, 1, 4, fp) == 4;
    };

    static const uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    bool ok = (std::fwrite(kPngSig, 1, 8, fp) == 8);

    uint8_t ihdr[13] = {};
    writeBE32(ihdr + 0, static_cast<uint32_t>(width));
    writeBE32(ihdr + 4, static_cast<uint32_t>(height));
    ihdr[8] = 8;  // 8-bit depth
    ihdr[9] = 6;  // Color type 6 = RGBA
    ihdr[10] = 0; // Deflate
    ihdr[11] = 0; // Standard filtering
    ihdr[12] = 0; // No interlace

    ok = ok && writeChunk("IHDR", ihdr, sizeof(ihdr));
    ok = ok && writeChunk("IDAT", idat_data.data(), idat_data.size());
    ok = ok && writeChunk("IEND", nullptr, 0);
    std::fclose(fp);

    if (!ok && err) *err = "failed writing PNG chunks to disk";
    return ok;
}

// ============================================================================
// OpenGL 3.3 Core Live Wayland Presenter (120-240+ fps)
// ============================================================================
bool HighwayRenderer::initOpenGL(std::string* err) {
    if (gl_initialized_) return true;

    const char* vs_src = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

    const char* fs_src = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uTex;
uniform vec2 uTexSize;
uniform int uUseSharp;
void main() {
    if (uUseSharp == 1) {
        vec2 texel = vUV * uTexSize - 0.5;
        vec2 fl = floor(texel);
        vec2 fr = texel - fl;
        vec2 fw = clamp(fwidth(texel) * 0.5, vec2(0.08), vec2(0.5));
        vec2 t = clamp((fr - (0.5 - fw)) / (2.0 * fw), 0.0, 1.0);
        t = t * t * (3.0 - 2.0 * t);
        vec2 sharp_uv = (fl + t + 0.5) / uTexSize;
        FragColor = texture(uTex, sharp_uv);
    } else {
        FragColor = texture(uTex, vUV);
    }
}
)";

    auto compileShader = [&](GLenum stype, const char* src) -> GLuint {
        GLuint sh = glCreateShader(stype);
        glShaderSource(sh, 1, &src, nullptr);
        glCompileShader(sh);
        GLint ok = 0;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512] = {0};
            glGetShaderInfoLog(sh, sizeof(log) - 1, nullptr, log);
            if (err) *err = std::string("GL shader compile error: ") + log;
            glDeleteShader(sh);
            return 0;
        }
        return sh;
    };

    GLuint vs = compileShader(GL_VERTEX_SHADER, vs_src);
    if (!vs) return false;
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fs_src);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512] = {0};
        glGetProgramInfoLog(prog, sizeof(log) - 1, nullptr, log);
        if (err) *err = std::string("GL program link error: ") + log;
        glDeleteProgram(prog);
        return false;
    }

    const float quad_verts[] = {
        // pos        // uv (top-down RGBA row 0 at top)
        -1.0f, -1.0f, 0.0f, 1.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
        -1.0f, -1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 0.0f,
    };

    GLuint vao = 0, vbo = 0, tex = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad_verts), quad_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    gl_program_ = prog;
    gl_vao_ = vao;
    gl_vbo_ = vbo;
    gl_tex_ = tex;
    gl_u_tex_size_ = glGetUniformLocation(prog, "uTexSize");
    gl_u_use_sharp_ = glGetUniformLocation(prog, "uUseSharp");
    gl_initialized_ = true;
    return true;
}

void HighwayRenderer::shutdownOpenGL() {
    if (!gl_initialized_) return;
    if (gl_tex_) glDeleteTextures(1, &gl_tex_);
    if (gl_vbo_) glDeleteBuffers(1, &gl_vbo_);
    if (gl_vao_) glDeleteVertexArrays(1, &gl_vao_);
    if (gl_program_) glDeleteProgram(gl_program_);
    gl_tex_ = 0;
    gl_vbo_ = 0;
    gl_vao_ = 0;
    gl_program_ = 0;
    gl_tex_w_ = 0;
    gl_tex_h_ = 0;
    gl_initialized_ = false;
}

void HighwayRenderer::renderOpenGLFrame(int viewport_w,
                                        int viewport_h,
                                        const RiffChart& chart,
                                        const HighwayHudState& state,
                                        const OmarchyTheme& theme) {
    if (!gl_initialized_ && !initOpenGL(nullptr)) return;

    // Aspect-preserving letterbox blit with clean dark matte bars + mipmap downscale / sharp-bilinear upscale!
    constexpr int kTexW = kDesignWidth;
    constexpr int kTexH = kDesignHeight;
    renderToRgbaBuffer(kTexW, kTexH, chart, state, theme, frame_rgba_);

    const int vw = std::max(1, viewport_w);
    const int vh = std::max(1, viewport_h);
    const LetterboxRect lb = computeLetterboxRect(vw, vh);
    const ColorRGBA matte = ColorRGBA::lerp(theme.bg_deep, ColorRGBA{3, 5, 10, 255}, 0.60f);

    glViewport(0, 0, vw, vh);
    glClearColor(matte.r / 255.0f, matte.g / 255.0f, matte.b / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // OpenGL viewport origin is bottom-left; top-down letterbox y maps to vh - (lb.y + lb.h)
    glViewport(lb.x, vh - (lb.y + lb.h), lb.w, lb.h);
    glBindTexture(GL_TEXTURE_2D, gl_tex_);
    if (gl_tex_w_ != kTexW || gl_tex_h_ != kTexH) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kTexW, kTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, frame_rgba_.data());
        gl_tex_w_ = kTexW;
        gl_tex_h_ = kTexH;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, frame_rgba_.data());
    }

    const bool minify = (lb.w < kTexW || lb.h < kTexH);
    const bool magnify = (lb.w > kTexW || lb.h > kTexH);
    if (minify) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glGenerateMipmap(GL_TEXTURE_2D);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glUseProgram(gl_program_);
    if (gl_u_tex_size_ >= 0) glUniform2f(gl_u_tex_size_, static_cast<float>(kTexW), static_cast<float>(kTexH));
    if (gl_u_use_sharp_ >= 0) glUniform1i(gl_u_use_sharp_, magnify ? 1 : 0);
    glBindVertexArray(gl_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
}

} // namespace nova_riff
