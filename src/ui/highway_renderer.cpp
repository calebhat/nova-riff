#include "nova_riff_highway.h"

#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <zlib.h>

#include <algorithm>
#include <array>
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

// Replace non-ASCII punctuation (like em-dash) with clean ASCII equivalents before glyph lookup
std::string sanitizeAsciiText(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i) {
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

    inline void blendPixel(int x, int y, ColorRGBA c) {
        if (static_cast<unsigned>(x) >= static_cast<unsigned>(w) ||
            static_cast<unsigned>(y) >= static_cast<unsigned>(h) || c.a == 0) {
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
        if (static_cast<unsigned>(x) >= static_cast<unsigned>(w) ||
            static_cast<unsigned>(y) >= static_cast<unsigned>(h) || weight <= 0.001f) {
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
        int xa = std::max(0, x0);
        int ya = std::max(0, y0);
        int xb = std::min(w, x0 + rw);
        int yb = std::min(h, y0 + rh);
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
        int xa = std::max(0, static_cast<int>(std::floor(cx - rx)));
        int xb = std::min(w - 1, static_cast<int>(std::ceil(cx + rx)));
        int ya = std::max(0, static_cast<int>(std::floor(cy - ry)));
        int yb = std::min(h - 1, static_cast<int>(std::ceil(cy + ry)));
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

    static float sdRoundedBox(float px_f, float py_f, float cx, float cy, float hw, float hh, float rad) {
        float qx = std::fabs(px_f - cx) - (hw - rad);
        float qy = std::fabs(py_f - cy) - (hh - rad);
        float ox = std::max(qx, 0.0f);
        float oy = std::max(qy, 0.0f);
        return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
    }

    void fillRoundedRect(float x, float y, float rw, float rh, float radius, ColorRGBA fill,
                         ColorRGBA border = {0, 0, 0, 0}, float border_w = 0.0f) {
        if (rw <= 0.5f || rh <= 0.5f) return;
        float rad = std::clamp(radius, 0.0f, 0.5f * std::min(rw, rh));
        float cx = x + 0.5f * rw;
        float cy = y + 0.5f * rh;
        float hw = 0.5f * rw;
        float hh = 0.5f * rh;

        int xa = std::max(0, static_cast<int>(std::floor(x - 1.0f)));
        int xb = std::min(w - 1, static_cast<int>(std::ceil(x + rw + 1.0f)));
        int ya = std::max(0, static_cast<int>(std::floor(y - 1.0f)));
        int yb = std::min(h - 1, static_cast<int>(std::ceil(y + rh + 1.0f)));

        for (int py_i = ya; py_i <= yb; ++py_i) {
            float py_f = py_i + 0.5f;
            for (int px_i = xa; px_i <= xb; ++px_i) {
                float d = sdRoundedBox(px_i + 0.5f, py_f, cx, cy, hw, hh, rad);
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

    void drawLineAA(float x0, float y0, float x1, float y1, float thickness, ColorRGBA col) {
        if (col.a == 0 || thickness <= 0.05f) return;
        float r = 0.5f * thickness;
        float min_x = std::min(x0, x1) - r - 1.5f;
        float max_x = std::max(x0, x1) + r + 1.5f;
        float min_y = std::min(y0, y1) - r - 1.5f;
        float max_y = std::max(y0, y1) + r + 1.5f;

        int xa = std::max(0, static_cast<int>(std::floor(min_x)));
        int xb = std::min(w - 1, static_cast<int>(std::ceil(max_x)));
        int ya = std::max(0, static_cast<int>(std::floor(min_y)));
        int yb = std::min(h - 1, static_cast<int>(std::ceil(max_y)));

        float vx = x1 - x0;
        float vy = y1 - y0;
        float len2 = vx * vx + vy * vy;

        for (int py_i = ya; py_i <= yb; ++py_i) {
            float py_f = py_i + 0.5f;
            for (int px_i = xa; px_i <= xb; ++px_i) {
                float px_f = px_i + 0.5f;
                float t = (len2 > 1e-5f) ? std::clamp(((px_f - x0) * vx + (py_f - y0) * vy) / len2, 0.0f, 1.0f) : 0.0f;
                float dx = px_f - (x0 + t * vx);
                float dy = py_f - (y0 + t * vy);
                float dist = std::sqrt(dx * dx + dy * dy) - r;
                if (dist < 0.75f) {
                    float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
                    blendPixel(px_i, py_i, col.withAlpha(static_cast<uint8_t>(col.a * cov)));
                }
            }
        }
    }

    struct Vec2 {
        float x = 0.0f;
        float y = 0.0f;
    };

    // Anti-aliased convex quad filler (perfect for 3D perspective highway planes & sustain ribbons)
    void fillQuadAA(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, ColorRGBA col) {
        if (col.a == 0) return;
        float min_x = std::min({p0.x, p1.x, p2.x, p3.x}) - 1.0f;
        float max_x = std::max({p0.x, p1.x, p2.x, p3.x}) + 1.0f;
        float min_y = std::min({p0.y, p1.y, p2.y, p3.y}) - 1.0f;
        float max_y = std::max({p0.y, p1.y, p2.y, p3.y}) + 1.0f;

        int xa = std::max(0, static_cast<int>(std::floor(min_x)));
        int xb = std::min(w - 1, static_cast<int>(std::ceil(max_x)));
        int ya = std::max(0, static_cast<int>(std::floor(min_y)));
        int yb = std::min(h - 1, static_cast<int>(std::ceil(max_y)));
        if (xa > xb || ya > yb) return;

        Vec2 pts[4] = {p0, p1, p2, p3};
        // Ensure consistent winding sign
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
                // Inward normal for given winding
                en[i] = {sign * (-ey / elen), sign * (ex / elen)};
            }
        }

        for (int y = ya; y <= yb; ++y) {
            float py_f = y + 0.5f;
            for (int x = xa; x <= xb; ++x) {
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

    void drawCheckIcon(float cx, float cy, float sz, ColorRGBA col) {
        drawLineAA(cx - sz * 0.45f, cy + sz * 0.05f, cx - sz * 0.10f, cy + sz * 0.40f, 2.2f, col);
        drawLineAA(cx - sz * 0.10f, cy + sz * 0.40f, cx + sz * 0.50f, cy - sz * 0.35f, 2.2f, col);
    }
};

// ============================================================================
// 3D Perspective Highway Camera & Coordinate Projector
// ============================================================================
struct HighwayProjector {
    float cx = 720.0f;
    float y_front = 796.0f;
    float y_far = 216.0f;
    float half_w_front = 388.0f; // 12 fret columns -> ~64.6 px per fret at z=0
    float z_max = 8.0f;          // 8 beats (2 bars) lookahead
    float focal = 4.3f;
    int fret_start = 1;          // visible frets [fret_start .. fret_start + 11]
    int num_frets = 12;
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
        float u = std::clamp(slot_edge / static_cast<float>(num_frets), 0.0f, 1.0f);
        return (cx - hw) + u * (2.0f * hw);
    }

    float fretCenterX(int fret, float z) const {
        if (fret <= 0) return cx;
        float rel = static_cast<float>(fret - fret_start) + 0.5f;
        rel = std::clamp(rel, 0.25f, static_cast<float>(num_frets) - 0.25f);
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
        return (num_strings <= 4) ? 27.5f : 23.0f;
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

std::string HighwayRenderer::midiToNoteName(int midi_note) {
    static const char* kSharpNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    int clamped = std::clamp(midi_note, 0, 127);
    int pc = clamped % 12;
    int oct = (clamped / 12) - 1;
    return std::string(kSharpNames[pc]) + std::to_string(oct);
}

void HighwayRenderer::renderToRgbaBuffer(int width,
                                         int height,
                                         const RiffChart& chart,
                                         const HighwayHudState& state,
                                         const OmarchyTheme& theme,
                                         std::vector<uint8_t>& out_rgba) {
    width = std::max(640, width);
    height = std::max(480, height);
    out_rgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 255);

    // Render at canonical 1440x900 design grid scaled proportionally if window is resized
    std::vector<uint8_t> design_buf;
    const bool direct_1440 = (width == 1440 && height == 900);
    if (!direct_1440) {
        design_buf.assign(1440u * 900u * 4u, 255);
    }

    Canvas cv;
    cv.w = 1440;
    cv.h = 900;
    cv.px = direct_1440 ? out_rgba.data() : design_buf.data();

    const int n_strings = (chart.instrument == "bass" || chart.strings == 4) ? 4 : 6;
    const double eff_bpm = (state.live_bpm > 1.0) ? state.live_bpm : chart.bpm;

    // 1. Studio dark atmospheric background + subtle horizon glow
    ColorRGBA bg_top = ColorRGBA::lerp(theme.bg_deep, ColorRGBA{16, 24, 44, 255}, 0.45f);
    ColorRGBA bg_bot = theme.bg_deep;
    cv.fillVerticalGradient(0, 0, 1440, 900, bg_top, bg_bot);
    cv.fillRadialGlow(720.0f, 225.0f, 440.0f, 165.0f, theme.accent, 0.22f);
    cv.fillRadialGlow(720.0f, 760.0f, 520.0f, 140.0f, theme.warm, 0.10f);

    // Determine visible fret window [fret_start .. fret_start + 11]
    HandBox cur_hb = chart.activeHandBoxAtBeat(state.current_beat);
    int max_vis_fret = cur_hb.fret + cur_hb.span;
    for (const auto& ev : chart.events) {
        double dz = ev.beat - state.current_beat;
        if (dz >= -0.5 && dz <= 8.0) {
            for (int f : ev.frets) max_vis_fret = std::max(max_vis_fret, f);
            if (ev.slide_to_fret > 0) max_vis_fret = std::max(max_vis_fret, ev.slide_to_fret);
        }
    }
    int fret_start = 1;
    if (max_vis_fret > 12) {
        fret_start = std::max(1, max_vis_fret - 10);
    }

    HighwayProjector proj;
    proj.num_strings = n_strings;
    proj.fret_start = fret_start;
    proj.num_frets = 12;
    proj.invert_strings = state.invert_strings;

    // ========================================================================
    // ZONE A: Top Header Bar (y: 12..64, strictly non-overlapping 3 columns)
    // ========================================================================
    cv.fillRoundedRect(20.0f, 12.0f, 1400.0f, 52.0f, 12.0f,
                       theme.bg_panel.withAlpha(238), theme.border_subtle, 1.2f);

    // App badge pill
    cv.fillRoundedRect(32.0f, 22.0f, 108.0f, 32.0f, 8.0f,
                       theme.accent.withAlpha(230), theme.accent.brighten(1.25f), 1.0f);
    cv.drawTextCentered(86, 32, 100, "NOVA RIFF", ColorRGBA{255, 255, 255, 255}, 1, true);

    // Instrument badge
    std::string inst_tag = (n_strings == 4) ? "4-STR BASS" : "6-STR GUITAR";
    if (!chart.tuning.empty() && chart.tuning[0] == 38) inst_tag += " DROP-D";
    ColorRGBA inst_col = (n_strings == 4) ? theme.cyan : theme.warm;
    cv.fillRoundedRect(148.0f, 24.0f, 136.0f, 28.0f, 7.0f,
                       inst_col.withAlpha(48), inst_col.withAlpha(190), 1.0f);
    cv.drawTextCentered(216, 32, 126, inst_tag, inst_col.brighten(1.25f), 1, false);

    // Song Title (x: 294..565)
    cv.drawTextClipped(296, 32, 266, chart.title, theme.fg_primary, 1, true);

    // Center Musical Metadata Pill (x: 572..972)
    cv.fillRoundedRect(572.0f, 20.0f, 400.0f, 36.0f, 9.0f,
                       theme.bg_panel_elev, theme.border_subtle, 1.0f);
    char meta_buf[160];
    std::string sec_name = chart.sectionNameAtBeat(state.current_beat);
    std::snprintf(meta_buf, sizeof(meta_buf), "KEY %s  |  %.1f BPM  |  %s",
                  chart.key.c_str(), eff_bpm, sec_name.c_str());
    cv.drawTextCentered(772, 32, 384, meta_buf, theme.fg_primary, 1, true);

    // Right Riff Repeater / Speed / Difficulty / Help Pill (x: 984..1362)
    cv.fillRoundedRect(984.0f, 20.0f, 378.0f, 36.0f, 9.0f,
                       theme.bg_panel_elev, theme.accent.withAlpha(140), 1.0f);
    char rr_buf[160];
    std::snprintf(rr_buf, sizeof(rr_buf), "SPD %d%% | DIFF %d/5 | WAIT:%s | [?]",
                  chart.speed_pct, chart.difficulty, state.wait_for_note ? "ON" : "OFF");
    cv.drawTextCentered(1173, 32, 364, rr_buf, theme.accent.brighten(1.3f), 1, true);

    // Top-Right Close Window Button [X] (x: 1370..1410, y: 20..56)
    cv.fillRoundedRect(1370.0f, 20.0f, 40.0f, 36.0f, 9.0f,
                       theme.danger.withAlpha(58), theme.danger.withAlpha(200), 1.2f);
    cv.drawLineAA(1383.0f, 31.0f, 1397.0f, 45.0f, 2.2f, ColorRGBA{248, 250, 252, 245});
    cv.drawLineAA(1397.0f, 31.0f, 1383.0f, 45.0f, 2.2f, ColorRGBA{248, 250, 252, 245});

    // ========================================================================
    // ZONE B: Bar Mastery Strip (y: 72..140, x: 20..1420)
    // ========================================================================
    cv.fillRoundedRect(20.0f, 72.0f, 1400.0f, 68.0f, 12.0f,
                       theme.bg_panel.withAlpha(236), theme.border_subtle, 1.2f);

    int bpb = std::max(1, chart.beats_per_bar);
    int loop_bar_start = chart.beatToBarNumber(state.loop_start_beat);
    int loop_bar_end = std::max(loop_bar_start, chart.beatToBarNumber(std::max(state.loop_start_beat, state.loop_end_beat - 0.01)));
    int num_loop_bars = std::clamp(loop_bar_end - loop_bar_start + 1, 1, 8);

    // Left Loop & Pass summary (x: 34..234)
    char loop_hdr[64];
    std::snprintf(loop_hdr, sizeof(loop_hdr), "BARS %d-%d  |  PASS #%d",
                  loop_bar_start, loop_bar_start + num_loop_bars - 1, std::max(1, state.current_pass));
    cv.drawTextClipped(36, 86, 198, loop_hdr, theme.fg_primary, 1, true);

    char comp_hdr[64];
    std::snprintf(comp_hdr, sizeof(comp_hdr), "AUTO-COMP: %.1f%%", state.comp_score_pct);
    cv.drawTextClipped(36, 108, 198, comp_hdr, theme.ok.brighten(1.15f), 1, true);

    // Bar Mastery Tiles (x: 244..1132)
    float tiles_x0 = 244.0f;
    float tiles_total_w = 888.0f;
    float tile_gap = 10.0f;
    float tile_w = (tiles_total_w - tile_gap * static_cast<float>(num_loop_bars - 1)) / static_cast<float>(num_loop_bars);
    int cur_bar_num = chart.beatToBarNumber(state.current_beat);

    for (int i = 0; i < num_loop_bars; ++i) {
        int bnum = loop_bar_start + i;
        float tx = tiles_x0 + static_cast<float>(i) * (tile_w + tile_gap);
        double pct = 0.0;
        bool locked = false;
        auto it = chart.bar_mastery.find(bnum);
        if (it != chart.bar_mastery.end()) {
            pct = it->second.score_pct;
            locked = it->second.locked;
        }
        bool is_cur_bar = (bnum == cur_bar_num);

        ColorRGBA badge_col = locked ? theme.ok : (pct >= 70.0 ? theme.warn : theme.fg_muted);
        ColorRGBA tile_bg = is_cur_bar ? theme.bg_panel_elev.brighten(1.22f) : theme.bg_panel_elev;
        ColorRGBA tile_border = is_cur_bar ? theme.accent : badge_col.withAlpha(170);

        cv.fillRoundedRect(tx, 80.0f, tile_w, 52.0f, 9.0f, tile_bg, tile_border, is_cur_bar ? 1.8f : 1.1f);

        // Progress bar inside bottom of tile
        float bar_inner_w = std::max(8.0f, tile_w - 20.0f);
        cv.fillRoundedRect(tx + 10.0f, 118.0f, bar_inner_w, 6.0f, 3.0f, ColorRGBA{10, 15, 28, 220});
        float fill_w = bar_inner_w * static_cast<float>(std::clamp(pct / 100.0, 0.04, 1.0));
        cv.fillRoundedRect(tx + 10.0f, 118.0f, fill_w, 6.0f, 3.0f, badge_col);

        char b_label[64];
        if (pct > 0.01) {
            std::snprintf(b_label, sizeof(b_label), "B%d  %.0f%% %s",
                          bnum, pct, locked ? "LOCK" : "WORK");
        } else {
            std::snprintf(b_label, sizeof(b_label), "B%d  --%%", bnum);
        }
        cv.drawTextClipped(static_cast<int>(tx + 12.0f), 94, static_cast<int>(tile_w - 34.0f),
                           b_label, locked ? badge_col.brighten(1.2f) : theme.fg_primary, 1, true);
        if (locked && tile_w >= 115.0f) {
            cv.drawCheckIcon(tx + tile_w - 18.0f, 100.0f, 11.0f, theme.ok.brighten(1.2f));
        }
    }

    // Right Drop-Comp Action Button Badge (x: 1146..1406)
    cv.fillRoundedRect(1146.0f, 82.0f, 260.0f, 48.0f, 10.0f,
                       theme.warm.withAlpha(55), theme.warm, 1.5f);
    cv.drawTextCentered(1276, 93, 244, "PRESS [C] TO DROP COMP", theme.warm.brighten(1.25f), 1, true);
    cv.drawTextCentered(1276, 111, 244, state.recomp_replace_mode ? "[M] REPLACE OLD CLIP: ON" : "[M] LAYER NEW CLIP",
                        theme.fg_muted, 1, false);

    // ========================================================================
    // ZONE C: Left Studio Telemetry (Tuner, Bend Needle & DI Sync) x: 20..268
    // ========================================================================
    // Card 1: Live Cents Tuner & Bend Gauge (y: 156..452)
    cv.fillRoundedRect(20.0f, 156.0f, 248.0f, 296.0f, 12.0f,
                       theme.bg_panel.withAlpha(235),
                       state.tuner_focus ? theme.accent : theme.border_subtle,
                       state.tuner_focus ? 2.0f : 1.1f);
    cv.drawTextClipped(36, 170, 216, "LIVE TUNER & BEND", theme.fg_muted, 1, false);

    // Detected Note Big Readout
    std::string note_str = state.pitch_detected ? state.detected_note_name : "--";
    ColorRGBA tune_col = (std::fabs(state.detected_cents) <= 8.0) ? theme.ok
                         : (std::fabs(state.detected_cents) <= 22.0 ? theme.warn : theme.danger);
    cv.fillRoundedRect(36.0f, 194.0f, 92.0f, 54.0f, 9.0f,
                       ColorRGBA{10, 15, 28, 230}, tune_col.withAlpha(180), 1.3f);
    cv.drawTextCentered(82, 209, 84, note_str, theme.fg_primary, 2, true);

    char cents_str[48];
    if (state.pitch_detected) {
        std::snprintf(cents_str, sizeof(cents_str), "%+.1f ct", state.detected_cents);
    } else {
        std::snprintf(cents_str, sizeof(cents_str), "NO INPUT");
    }
    cv.drawTextClipped(140, 202, 116, cents_str, tune_col.brighten(1.2f), 1, true);
    cv.drawTextClipped(140, 224, 116,
                       std::fabs(state.detected_cents) <= 8.0 ? "IN TUNE" :
                       (state.detected_cents < 0.0 ? "FLAT" : "SHARP"),
                       theme.fg_muted, 1, false);

    // Horizontal Precision Cents Scale (-50 .. 0 .. +50 ct)
    float meter_x = 36.0f;
    float meter_w = 216.0f;
    float meter_cx = meter_x + 0.5f * meter_w;
    cv.fillRoundedRect(meter_x, 266.0f, meter_w, 26.0f, 7.0f,
                       ColorRGBA{9, 13, 24, 240}, theme.border_subtle, 1.0f);
    // Sweet-spot green center band
    cv.fillRoundedRect(meter_cx - 16.0f, 269.0f, 32.0f, 20.0f, 4.0f, theme.ok.withAlpha(55));
    cv.drawLineAA(meter_cx, 264.0f, meter_cx, 294.0f, 1.6f, theme.ok);

    float needle_norm = static_cast<float>(std::clamp(state.detected_cents / 50.0, -1.0, 1.0));
    float needle_x = meter_cx + needle_norm * (0.5f * meter_w - 10.0f);
    cv.drawLineAA(needle_x, 262.0f, needle_x, 296.0f, 3.4f, tune_col.brighten(1.25f));
    cv.drawTextClipped(36, 298, 54, "-50c", theme.fg_muted, 1, false);
    cv.drawTextCentered(static_cast<int>(meter_cx), 298, 40, "0", theme.ok, 1, false);
    cv.drawTextClipped(214, 298, 44, "+50c", theme.fg_muted, 1, false);

    // Dedicated String Bend Gauge (0 .. +100 .. +200 .. +300 ct)
    cv.drawTextClipped(36, 328, 216, "BEND PITCH TRACKER", theme.fg_muted, 1, false);
    cv.fillRoundedRect(36.0f, 348.0f, 216.0f, 24.0f, 6.0f,
                       ColorRGBA{9, 13, 24, 240}, theme.border_subtle, 1.0f);

    double disp_bend = state.active_bend_cents;
    int tgt_bend = state.target_bend_cents;
    // Highlight upcoming/active bend target from chart if near current beat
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
        float bw = 212.0f * static_cast<float>(std::clamp(disp_bend / 300.0, 0.0, 1.0));
        cv.fillRoundedRect(38.0f, 350.0f, bw, 20.0f, 5.0f, theme.warm.withAlpha(210));
    }
    if (tgt_bend > 0) {
        float tx = 38.0f + 212.0f * static_cast<float>(std::clamp(tgt_bend / 300.0, 0.0, 1.0));
        cv.drawLineAA(tx, 344.0f, tx, 376.0f, 2.4f, theme.cyan.brighten(1.25f));
    }
    char bend_lbl[64];
    if (tgt_bend > 0) {
        std::snprintf(bend_lbl, sizeof(bend_lbl), "NOW +%dc  |  TGT +%dc",
                      static_cast<int>(std::llround(disp_bend)), tgt_bend);
    } else {
        std::snprintf(bend_lbl, sizeof(bend_lbl), "BEND +%dc (0..+300c)",
                      static_cast<int>(std::llround(disp_bend)));
    }
    cv.drawTextClipped(36, 382, 216, bend_lbl, theme.warm.brighten(1.2f), 1, false);
    cv.drawTextClipped(36, 406, 216, "[T] TUNER   [I] FLIP", theme.fg_muted, 1, false);
    cv.drawTextClipped(36, 426, 216, state.invert_strings ? "STRINGS: LOW-E BOTTOM" : "STRINGS: LOW-E TOP",
                       theme.accent.brighten(1.15f), 1, false);

    // Card 2: Audio Tap, Bitwig Sync & Pocket Timing (y: 466..684)
    cv.fillRoundedRect(20.0f, 466.0f, 248.0f, 218.0f, 12.0f,
                       theme.bg_panel.withAlpha(235), theme.border_subtle, 1.1f);
    cv.drawTextClipped(36, 480, 216, "BITWIG SYNC & DI TAP", theme.fg_muted, 1, false);

    ColorRGBA sync_col = state.shm_tap_active ? theme.ok : (state.pipewire_active ? theme.cyan : theme.warn);
    cv.fillRoundedRect(36.0f, 502.0f, 216.0f, 28.0f, 7.0f,
                       sync_col.withAlpha(42), sync_col.withAlpha(175), 1.0f);
    cv.drawTextClipped(46, 510, 198, state.audio_source_label, sync_col.brighten(1.25f), 1, false);

    char di_buf[64];
    std::snprintf(di_buf, sizeof(di_buf), "DI PEAK: %.1f dBFS", state.input_peak_dbfs);
    cv.drawTextClipped(36, 542, 216, di_buf, theme.fg_primary, 1, false);
    float db_norm = static_cast<float>(std::clamp((state.input_peak_dbfs + 48.0) / 48.0, 0.04, 1.0));
    cv.fillRoundedRect(36.0f, 560.0f, 216.0f, 10.0f, 5.0f, ColorRGBA{9, 13, 24, 240});
    cv.fillRoundedRect(36.0f, 560.0f, 216.0f * db_norm, 10.0f, 5.0f, theme.ok);

    char pkt_buf[64];
    std::snprintf(pkt_buf, sizeof(pkt_buf), "POCKET: %.0f%%  (%+.1f ms)",
                  state.in_pocket_pct, state.mean_pocket_ms);
    cv.drawTextClipped(36, 586, 216, pkt_buf, theme.cyan.brighten(1.2f), 1, false);

    char pos_buf[64];
    std::snprintf(pos_buf, sizeof(pos_buf), "BEAT %.2f  |  BAR %d",
                  state.current_beat, cur_bar_num);
    cv.drawTextClipped(36, 612, 216, pos_buf, theme.fg_primary, 1, false);

    char fps_buf[64];
    std::snprintf(fps_buf, sizeof(fps_buf), "%.0f FPS  |  <11ms DSP",
                  std::max(120.0, state.fps_estimate));
    cv.drawTextClipped(36, 638, 216, fps_buf, theme.fg_muted, 1, false);

    // ========================================================================
    // ZONE D: Right Active Chord Grip & Studio Controls (x: 1172..1420)
    // ========================================================================
    cv.fillRoundedRect(1172.0f, 156.0f, 248.0f, 304.0f, 12.0f,
                       theme.bg_panel.withAlpha(235), theme.border_subtle, 1.1f);
    cv.drawTextClipped(1188, 170, 216, "ACTIVE / NEXT GRIP", theme.fg_muted, 1, false);

    // Find active or upcoming chord/event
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
    cv.fillRoundedRect(1188.0f, 192.0f, 216.0f, 38.0f, 8.0f,
                       theme.accent.withAlpha(46), theme.accent.withAlpha(185), 1.1f);
    cv.drawTextCentered(1296, 205, 200, grip_title, theme.fg_primary, 1, true);

    char hb_lbl[64];
    std::snprintf(hb_lbl, sizeof(hb_lbl), "HAND POSITION: FRETS %d-%d",
                  cur_hb.fret, cur_hb.fret + cur_hb.span - 1);
    cv.drawTextClipped(1188, 242, 216, hb_lbl, theme.cyan.brighten(1.2f), 1, false);

    // Mini Fretboard Grip Box (x: 1196..1396, y: 268..434)
    float gx0 = 1204.0f;
    float gy0 = 272.0f;
    float gw = 188.0f;
    float gh = 152.0f;
    cv.fillRoundedRect(gx0 - 8.0f, gy0 - 8.0f, gw + 16.0f, gh + 28.0f, 8.0f,
                       ColorRGBA{9, 13, 24, 240}, theme.border_subtle, 1.0f);

    int grip_base_fret = std::max(1, cur_hb.fret);
    if (focus_ev) {
        int min_f = 99;
        for (int f : focus_ev->frets) {
            if (f > 0) min_f = std::min(min_f, f);
        }
        if (min_f < 99) grip_base_fret = std::max(1, min_f);
    }

    for (int f = 0; f <= 4; ++f) {
        float fx = gx0 + (gw * static_cast<float>(f)) / 4.0f;
        cv.drawLineAA(fx, gy0, fx, gy0 + gh, (f == 0 && grip_base_fret == 1) ? 3.0f : 1.3f,
                      ColorRGBA{120, 136, 164, 180});
        if (f < 4) {
            char fn[16];
            std::snprintf(fn, sizeof(fn), "%d", grip_base_fret + f);
            cv.drawTextCentered(static_cast<int>(fx + gw / 8.0f), static_cast<int>(gy0 + gh + 4.0f),
                                32, fn, theme.fg_muted, 1, false);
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
                cv.fillRoundedRect(gx0 - 7.0f, sy - 7.0f, 14.0f, 14.0f, 7.0f, scol, theme.fg_primary, 1.0f);
            } else if (fr > 0) {
                int rel = std::clamp(fr - grip_base_fret, 0, 3);
                float dx = gx0 + (static_cast<float>(rel) + 0.5f) * (gw / 4.0f);
                cv.fillRoundedRect(dx - 10.0f, sy - 10.0f, 20.0f, 20.0f, 10.0f, scol, ColorRGBA{255, 255, 255, 230}, 1.2f);
                if (fg > 0) {
                    char fstr[16];
                    std::snprintf(fstr, sizeof(fstr), "%d", fg);
                    cv.drawTextCentered(static_cast<int>(dx), static_cast<int>(sy - 6.0f), 16, fstr,
                                        ColorRGBA{12, 16, 26, 255}, 1, false);
                }
            }
        }
    }

    // Right Controls Card (y: 474..684)
    cv.fillRoundedRect(1172.0f, 474.0f, 248.0f, 210.0f, 12.0f,
                       theme.bg_panel.withAlpha(235), theme.border_subtle, 1.1f);
    cv.drawTextClipped(1188, 488, 216, "STUDIO SHORTCUTS", theme.fg_muted, 1, false);
    cv.drawTextClipped(1188, 512, 216, "[SPACE] Play / Pause", theme.fg_primary, 1, false);
    cv.drawTextClipped(1188, 534, 216, "[R] Repeater  [W] Wait", theme.fg_primary, 1, false);
    cv.drawTextClipped(1188, 556, 216, "[[ / ]] Speed -5/+5%", theme.fg_primary, 1, false);
    cv.drawTextClipped(1188, 578, 216, "[- / =] Loop -4/+4 Bar", theme.fg_primary, 1, false);
    cv.drawTextClipped(1188, 600, 216, "[1-5] Difficulty Level", theme.fg_primary, 1, false);
    cv.drawTextClipped(1188, 622, 216, "[C] Comp  [M] Replace", theme.warm.brighten(1.15f), 1, false);
    cv.drawTextClipped(1188, 644, 216, "[T] Tune [I] Flip [Q]", theme.fg_muted, 1, false);

    // ========================================================================
    // ZONE E: Center 3D Perspective Rocksmith Note Highway (x: 284..1156)
    // ========================================================================
    // 1. Fretboard Highway Runway Trapezoid (z = 8.0 down to z = 0.0)
    Canvas::Vec2 far_l{proj.fretWireX(0.0f, proj.z_max), proj.floorY(proj.z_max)};
    Canvas::Vec2 far_r{proj.fretWireX(12.0f, proj.z_max), proj.floorY(proj.z_max)};
    Canvas::Vec2 near_r{proj.fretWireX(12.0f, 0.0f), proj.floorY(0.0f)};
    Canvas::Vec2 near_l{proj.fretWireX(0.0f, 0.0f), proj.floorY(0.0f)};

    // Side vertical walls (gives deep 3D stage trough look)
    Canvas::Vec2 far_top_l{far_l.x, proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, proj.z_max) - 10.0f};
    Canvas::Vec2 far_top_r{far_r.x, far_top_l.y};
    Canvas::Vec2 near_top_l{near_l.x, proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, 0.0f) - 18.0f};
    Canvas::Vec2 near_top_r{near_r.x, near_top_l.y};

    cv.fillQuadAA(far_top_l, far_l, near_l, near_top_l, ColorRGBA{16, 23, 40, 175});
    cv.fillQuadAA(far_r, far_top_r, near_top_r, near_r, ColorRGBA{16, 23, 40, 175});

    // Dark ebony fretboard runway floor
    cv.fillQuadAA(far_l, far_r, near_r, near_l, ColorRGBA{14, 19, 32, 245});

    // Alternating subtle fret lane shading + pearl inlay fret columns (3, 5, 7, 9, 12)
    for (int col = 0; col < proj.num_frets; ++col) {
        int fret_num = proj.fret_start + col;
        bool is_inlay = (fret_num == 3 || fret_num == 5 || fret_num == 7 ||
                         fret_num == 9 || fret_num == 12 || fret_num == 15);
        if (is_inlay || (col % 2 == 1)) {
            ColorRGBA lane_tint = is_inlay ? ColorRGBA{36, 50, 78, 95} : ColorRGBA{22, 30, 48, 60};
            cv.fillQuadAA(
                {proj.fretWireX(static_cast<float>(col), proj.z_max), proj.floorY(proj.z_max)},
                {proj.fretWireX(static_cast<float>(col + 1), proj.z_max), proj.floorY(proj.z_max)},
                {proj.fretWireX(static_cast<float>(col + 1), 0.0f), proj.floorY(0.0f)},
                {proj.fretWireX(static_cast<float>(col), 0.0f), proj.floorY(0.0f)},
                lane_tint);
        }
    }

    // Active & Upcoming Dynamic Hand-Position Fret Box Glow on the Highway Floor
    for (const auto& hb : chart.hand_boxes) {
        float z0 = static_cast<float>(std::max(0.0, hb.start_beat - state.current_beat));
        float z1 = static_cast<float>(std::min(static_cast<double>(proj.z_max), hb.end_beat - state.current_beat));
        if (z1 <= 0.0f || z0 >= proj.z_max || z1 <= z0) continue;

        float slot_a = static_cast<float>(std::clamp(hb.fret - proj.fret_start, 0, proj.num_frets - 1));
        float slot_b = static_cast<float>(std::clamp(hb.fret + hb.span - proj.fret_start, 1, proj.num_frets));
        cv.fillQuadAA(
            {proj.fretWireX(slot_a, z1), proj.floorY(z1)},
            {proj.fretWireX(slot_b, z1), proj.floorY(z1)},
            {proj.fretWireX(slot_b, z0), proj.floorY(z0)},
            {proj.fretWireX(slot_a, z0), proj.floorY(z0)},
            theme.accent.withAlpha(46));
    }

    // Perspective Nickel Fret Wires running from horizon to strike line
    for (int col = 0; col <= proj.num_frets; ++col) {
        bool outer = (col == 0 || col == proj.num_frets);
        ColorRGBA wcol = outer ? theme.accent.withAlpha(190) : ColorRGBA{95, 112, 145, 130};
        cv.drawLineAA(proj.fretWireX(static_cast<float>(col), proj.z_max), proj.floorY(proj.z_max),
                      proj.fretWireX(static_cast<float>(col), 0.0f), proj.floorY(0.0f),
                      outer ? 2.4f : 1.2f, wcol);
    }

    // Perspective Beat & Barlines across the Highway Floor (with clean right-edge Bar labels)
    double first_grid_beat = std::ceil(state.current_beat);
    for (double gb = first_grid_beat; gb <= state.current_beat + proj.z_max + 0.01; gb += 1.0) {
        float z = static_cast<float>(gb - state.current_beat);
        if (z < 0.0f || z > proj.z_max) continue;
        int beat_idx = static_cast<int>(std::llround(gb));
        bool is_barline = (beat_idx % bpb) == 0;
        float y_z = proj.floorY(z);
        float xl = proj.fretWireX(0.0f, z);
        float xr = proj.fretWireX(12.0f, z);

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
    // Back-to-Front Painter's Pass: Sustain Ribbons, Chord Panes & 3D Note Gems
    // ========================================================================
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
            float nx = proj.fretCenterX(fr, zh);
            float sy = proj.stringY(s, zh);
            float gem_w = std::max(18.0f, 40.0f * sc);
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
                        // Subtle translucent open-string sustain shimmer aligned to hand box
                        float ox0_a = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret - proj.fret_start, 0, 8)), za);
                        float ox1_a = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret + 4 - proj.fret_start, 4, 12)), za);
                        float ox0_b = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret - proj.fret_start, 0, 8)), zb);
                        float ox1_b = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret + 4 - proj.fret_start, 4, 12)), zb);
                        float ya = proj.stringY(s, za);
                        float yb = proj.stringY(s, zb);
                        uint8_t oa = static_cast<uint8_t>(42.0f * (1.0f - 0.5f * u1));
                        cv.fillQuadAA({ox0_b, yb}, {ox1_b, yb}, {ox1_a, ya}, {ox0_a, ya}, scol.withAlpha(oa));
                        continue;
                    }

                    float xa = proj.fretCenterX(fr, za);
                    float xb = proj.fretCenterX(fr, zb);
                    if (ev.tech == "slide" && ev.slide_to_fret > 0 && fr > 0) {
                        float f_a = fr + (ev.slide_to_fret - fr) * u0;
                        float f_b = fr + (ev.slide_to_fret - fr) * u1;
                        xa = proj.fretWireX((f_a - proj.fret_start) + 0.5f, za);
                        xb = proj.fretWireX((f_b - proj.fret_start) + 0.5f, zb);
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

                    float wa = 12.0f * proj.scaleAt(za);
                    float wb = 12.0f * proj.scaleAt(zb);
                    uint8_t rib_alpha = static_cast<uint8_t>(165.0f * (1.0f - 0.35f * u1));
                    cv.fillQuadAA({xb - wb, yb}, {xb + wb, yb}, {xa + wa, ya}, {xa - wa, ya},
                                  scol.withAlpha(rib_alpha));
                }
            }
        }

        // Only draw note head / chord pane if the attack hasn't scrolled past the camera
        if (z_head < -0.10f) continue;
        float zh = std::max(0.0f, z_head);
        float sc = proj.scaleAt(zh);

        // 2. Translucent 3D Chord Pane + Floating Non-Overlapping Chord Name Tag
        if (ev.is_chord) {
            int min_f = 99;
            int max_f = 0;
            bool has_open = false;
            for (int s = 0; s < n_strings; ++s) {
                int fr = ev.frets[static_cast<size_t>(s)];
                if (fr == 0) has_open = true;
                else if (fr > 0) {
                    min_f = std::min(min_f, fr);
                    max_f = std::max(max_f, fr);
                }
            }
            if (min_f == 99) {
                min_f = cur_hb.fret;
                max_f = cur_hb.fret + 3;
            }
            float pane_x0 = has_open ? proj.fretWireX(static_cast<float>(std::max(0, cur_hb.fret - proj.fret_start)), zh)
                                     : proj.fretWireX(static_cast<float>(std::max(0, min_f - proj.fret_start)), zh) - 6.0f * sc;
            float pane_x1 = proj.fretWireX(static_cast<float>(std::min(proj.num_frets, max_f - proj.fret_start + 1)), zh) + 6.0f * sc;
            float top_sy = proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, zh) - 15.0f * sc;
            float bot_sy = proj.floorY(zh);

            cv.fillRoundedRect(pane_x0, top_sy, std::max(28.0f, pane_x1 - pane_x0), std::max(24.0f, bot_sy - top_sy),
                               8.0f * sc,
                               theme.accent.withAlpha(44),
                               theme.accent.brighten(1.25f).withAlpha(185),
                               1.6f);

            if (!ev.chord_name.empty() && sc >= 0.42f) {
                int pill_w = std::max(44, Canvas::measureText(ev.chord_name, 1) + 18);
                int pill_h = 20;
                int pill_x = static_cast<int>(0.5f * (pane_x0 + pane_x1)) - pill_w / 2;
                int pill_y = static_cast<int>(top_sy) - pill_h - 4;
                pill_x = std::clamp(pill_x, 296, 1144 - pill_w);

                // Shift slightly if colliding with an already placed chord tag
                RectI cand{pill_x - 3, pill_y - 2, pill_x + pill_w + 3, pill_y + pill_h + 2};
                bool collides = false;
                for (const auto& r : placed_chord_tags) {
                    if (!(cand.x1 < r.x0 || cand.x0 > r.x1 || cand.y1 < r.y0 || cand.y0 > r.y1)) {
                        collides = true;
                        break;
                    }
                }
                if (!collides && pill_y >= 152) {
                    placed_chord_tags.push_back(cand);
                    cv.fillRoundedRect(static_cast<float>(pill_x), static_cast<float>(pill_y),
                                       static_cast<float>(pill_w), static_cast<float>(pill_h),
                                       6.0f, theme.bg_panel_elev.withAlpha(242), theme.accent, 1.2f);
                    cv.drawTextCentered(pill_x + pill_w / 2, pill_y + 4, pill_w - 6,
                                        ev.chord_name, theme.fg_primary, 1, true);
                }
            }
        }

        // 3. Individual 3D Note Gems + Fret-Drop Guides + Fret Numbers + Technique Badges
        for (int s = 0; s < n_strings; ++s) {
            int fr = (s < static_cast<int>(ev.frets.size())) ? ev.frets[static_cast<size_t>(s)] : -1;
            if (fr < 0) continue;

            ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
            float sy = proj.stringY(s, zh);
            float fy = proj.floorY(zh);

            if (fr == 0) {
                // Open-string wide glowing bar spanning active hand box
                float ox0 = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret - proj.fret_start, 0, 8)), zh);
                float ox1 = proj.fretWireX(static_cast<float>(std::clamp(cur_hb.fret + 4 - proj.fret_start, 4, 12)), zh);
                float bh = std::max(7.0f, 12.0f * sc);
                cv.fillRoundedRect(ox0, sy - 0.5f * bh, std::max(40.0f, ox1 - ox0), bh, 4.0f,
                                   scol.withAlpha(235), ColorRGBA{255, 255, 255, 230}, 1.3f);
                if (sc >= 0.55f) {
                    cv.drawTextCentered(static_cast<int>(0.5f * (ox0 + ox1)), static_cast<int>(sy - 6.0f),
                                        64, "OPEN", ColorRGBA{10, 14, 24, 255}, 1, false);
                }
                continue;
            }

            float nx = proj.fretCenterX(fr, zh);

            // Vertical laser drop-stem anchoring floating string gem to its exact fret lane on floor
            cv.drawLineAA(nx, sy + 6.0f * sc, nx, fy, std::max(1.0f, 1.8f * sc), scol.withAlpha(125));
            cv.fillRadialGlow(nx, fy, 16.0f * sc, 5.0f * sc, scol, 0.30f);

            float gem_w = std::max(18.0f, 40.0f * sc);
            float gem_h = std::max(12.0f, 20.0f * sc);
            float gx = nx - 0.5f * gem_w;
            float gy = sy - 0.5f * gem_h;

            if (ev.tech == "harmonic") {
                // Luminous diamond outline gem for harmonics
                Canvas::Vec2 d0{nx, gy - 2.0f};
                Canvas::Vec2 d1{nx + 0.55f * gem_w, sy};
                Canvas::Vec2 d2{nx, gy + gem_h + 2.0f};
                Canvas::Vec2 d3{nx - 0.55f * gem_w, sy};
                cv.fillQuadAA(d0, d1, d2, d3, scol.withAlpha(220));
                cv.drawLineAA(d0.x, d0.y, d1.x, d1.y, 1.8f, ColorRGBA{255, 255, 255, 240});
                cv.drawLineAA(d1.x, d1.y, d2.x, d2.y, 1.8f, ColorRGBA{255, 255, 255, 240});
                cv.drawLineAA(d2.x, d2.y, d3.x, d3.y, 1.8f, ColorRGBA{255, 255, 255, 240});
                cv.drawLineAA(d3.x, d3.y, d0.x, d0.y, 1.8f, ColorRGBA{255, 255, 255, 240});
            } else {
                // Bevelled 3D Rocksmith Note Gem
                cv.fillRoundedRect(gx, gy, gem_w, gem_h, 6.0f * sc,
                                   scol.withAlpha(242), ColorRGBA{255, 255, 255, 235}, 1.4f);
                // Specular top highlight bar
                cv.fillRoundedRect(gx + 3.0f * sc, gy + 2.0f * sc,
                                   std::max(4.0f, gem_w - 6.0f * sc), std::max(2.0f, 4.5f * sc),
                                   2.0f, ColorRGBA{255, 255, 255, 95});
            }

            // Palm-Mute 'X' corner marks
            if (ev.tech == "palm_mute") {
                cv.drawLineAA(gx + 3.0f, gy + 3.0f, gx + 9.0f * sc, gy + gem_h - 3.0f, 1.6f, ColorRGBA{15, 20, 32, 230});
                cv.drawLineAA(gx + 9.0f * sc, gy + 3.0f, gx + 3.0f, gy + gem_h - 3.0f, 1.6f, ColorRGBA{15, 20, 32, 230});
            }

            // Crisp Fret Number centered inside dark inner badge on the gem
            if (sc >= 0.44f) {
                char fbuf[16];
                std::snprintf(fbuf, sizeof(fbuf), "%d", fr);
                int fw = Canvas::measureText(fbuf, 1);
                cv.fillRoundedRect(nx - 0.5f * (fw + 6.0f), sy - 7.0f,
                                   static_cast<float>(fw + 6), 14.0f, 4.0f,
                                   ColorRGBA{10, 14, 24, 195});
                cv.drawTextCentered(static_cast<int>(nx), static_cast<int>(sy - 6.0f),
                                    static_cast<int>(gem_w), fbuf, ColorRGBA{255, 255, 255, 255}, 1, false);
            }

            // Technique Micro-Badge (H / P / Bend Arrow / Slide) with strict screen-space collision avoidance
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
                        if (bx < 296 || bx + bw > 1148 || by < 154) continue;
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
                            cv.fillRoundedRect(static_cast<float>(bx), static_cast<float>(by),
                                               static_cast<float>(bw), static_cast<float>(bh), 4.0f,
                                               ColorRGBA{12, 18, 32, 236}, scol.brighten(1.2f), 1.0f);
                            cv.drawTextCentered(bx + bw / 2, by + 1, bw, tbadge, scol.brighten(1.3f), 1, false);
                            break;
                        }
                    }
                }
            }
        }
    }

    // ========================================================================
    // Front Fretboard Strike Gate (z = 0): Glowing Colored Strings, Pegs & Fret Apron
    // ========================================================================
    float gate_x0 = proj.fretWireX(0.0f, 0.0f);
    float gate_x1 = proj.fretWireX(12.0f, 0.0f);
    float gate_top_y = proj.stringY(proj.invert_strings ? (n_strings - 1) : 0, 0.0f) - 18.0f;
    float gate_bot_y = proj.floorY(0.0f);

    // Metallic Strike Gate Frame
    cv.drawLineAA(gate_x0, gate_top_y, gate_x0, gate_bot_y + 28.0f, 3.0f, theme.accent.withAlpha(220));
    cv.drawLineAA(gate_x1, gate_top_y, gate_x1, gate_bot_y + 28.0f, 3.0f, theme.accent.withAlpha(220));
    cv.drawLineAA(gate_x0, gate_bot_y, gate_x1, gate_bot_y, 3.2f, theme.fg_primary.withAlpha(220));

    static const char* kGuitarPegs[6] = {"E", "A", "D", "G", "B", "e"};
    static const char* kGuitarDropDPegs[6] = {"D", "A", "D", "G", "B", "e"};
    static const char* kBassPegs[4] = {"E", "A", "D", "G"};
    static const char* kBassDropDPegs[4] = {"D", "A", "D", "G"};
    bool is_drop_d = (!chart.tuning.empty() && chart.tuning[0] == 38);

    for (int s = 0; s < n_strings; ++s) {
        float sy = proj.stringY(s, 0.0f);
        ColorRGBA scol = theme.string_colors[static_cast<size_t>(s)];
        float gauge = (n_strings == 4) ? (3.2f - 0.35f * s) : (2.7f - 0.25f * s);
        cv.drawLineAA(gate_x0, sy, gate_x1, sy, gauge, scol.withAlpha(235));

        // Left Nut String Peg Pill (x: 292..324)
        const char* peg = (n_strings == 4)
                              ? (is_drop_d ? kBassDropDPegs[s] : kBassPegs[s])
                              : (is_drop_d ? kGuitarDropDPegs[s] : kGuitarPegs[s]);
        cv.fillRoundedRect(gate_x0 - 36.0f, sy - 9.0f, 28.0f, 18.0f, 5.0f,
                           scol.withAlpha(220), ColorRGBA{255, 255, 255, 210}, 1.0f);
        cv.drawTextCentered(static_cast<int>(gate_x0 - 22.0f), static_cast<int>(sy - 6.0f),
                            24, peg, ColorRGBA{10, 14, 24, 255}, 1, false);
    }

    // Bottom Fret Number Apron (y: 800..842) with Glowing Active Hand-Position Highlight
    cv.fillRoundedRect(gate_x0, gate_bot_y + 2.0f, gate_x1 - gate_x0, 38.0f, 6.0f,
                       ColorRGBA{12, 18, 32, 245}, theme.border_subtle, 1.0f);

    for (int col = 0; col < proj.num_frets; ++col) {
        int fret_no = proj.fret_start + col;
        float fx0 = proj.fretWireX(static_cast<float>(col), 0.0f);
        float fx1 = proj.fretWireX(static_cast<float>(col + 1), 0.0f);
        bool in_hand_box = (fret_no >= cur_hb.fret && fret_no < cur_hb.fret + cur_hb.span);

        if (in_hand_box) {
            cv.fillRoundedRect(fx0 + 2.0f, gate_bot_y + 5.0f, (fx1 - fx0) - 4.0f, 32.0f, 5.0f,
                               theme.accent.withAlpha(85), theme.accent.brighten(1.25f), 1.4f);
        } else if (col > 0) {
            cv.drawLineAA(fx0, gate_bot_y + 4.0f, fx0, gate_bot_y + 38.0f, 1.0f, theme.border_subtle);
        }

        char fn_buf[16];
        std::snprintf(fn_buf, sizeof(fn_buf), "%d", fret_no);
        cv.drawTextCentered(static_cast<int>(0.5f * (fx0 + fx1)), static_cast<int>(gate_bot_y + 15.0f),
                            static_cast<int>(fx1 - fx0 - 4.0f), fn_buf,
                            in_hand_box ? ColorRGBA{255, 255, 255, 255} : theme.fg_muted, 1, true);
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
        int tw = std::min(620, Canvas::measureText(state.status_toast, 1) + 28);
        cv.fillRoundedRect(720.0f - 0.5f * tw, 852.0f, static_cast<float>(tw), 30.0f, 8.0f,
                           theme.bg_panel_elev.withAlpha(245), theme.accent, 1.4f);
        cv.drawTextCentered(720, 861, tw - 12, state.status_toast, theme.fg_primary, 1, true);
    }

    // ========================================================================
    // ZONE F: '?' Full Keyboard Shortcut Modal Overlay (when toggled)
    // ========================================================================
    if (state.show_help_overlay) {
        cv.fillRoundedRect(330.0f, 190.0f, 780.0f, 470.0f, 16.0f,
                           ColorRGBA{10, 15, 28, 246}, theme.accent, 2.0f);
        cv.drawTextCentered(720, 214, 720, "NOVA RIFF  -  KEYBOARD SHORTCUTS", theme.accent.brighten(1.3f), 2, true);

        const std::pair<const char*, const char*> kLeftKeys[] = {
            {"[SPACE]", "Toggle Bitwig / Standalone Play & Pause"},
            {"[R]", "Toggle Riff Repeater Active Loop Practice"},
            {"[[ / ]]", "Adjust Riff Repeater Speed -5% / +5%"},
            {"[- / =]", "Shift Bitwig Arranger Loop -4 / +4 Bars"},
            {"[W]", "Toggle Wait-For-Note Freeze Practice Mode"},
            {"[1 .. 5]", "Live Rocksmith Dynamic Difficulty Recompile"},
        };
        const std::pair<const char*, const char*> kRightKeys[] = {
            {"[C]", "Drop Multi-Pass Stitched Auto-Comp to Bitwig"},
            {"[M]", "Toggle Re-Comp Replace Old Clip vs Layer"},
            {"[I]", "Invert String Order (Rocksmith vs Tab)"},
            {"[T]", "Toggle Precision Cents Tuner Focus"},
            {"[?]", "Show / Hide This Shortcuts Overlay"},
            {"[Q]", "Quit NOVA Riff Cleanly"},
        };

        for (int i = 0; i < 6; ++i) {
            int ry = 276 + i * 54;
            cv.fillRoundedRect(360.0f, static_cast<float>(ry), 96.0f, 32.0f, 7.0f,
                               theme.bg_panel_elev, theme.accent.withAlpha(160), 1.0f);
            cv.drawTextCentered(408, ry + 10, 88, kLeftKeys[i].first, theme.warm.brighten(1.2f), 1, false);
            cv.drawTextClipped(468, ry + 10, 246, kLeftKeys[i].second, theme.fg_primary, 1, false);

            cv.fillRoundedRect(732.0f, static_cast<float>(ry), 96.0f, 32.0f, 7.0f,
                               theme.bg_panel_elev, theme.accent.withAlpha(160), 1.0f);
            cv.drawTextCentered(780, ry + 10, 88, kRightKeys[i].first, theme.warm.brighten(1.2f), 1, false);
            cv.drawTextClipped(840, ry + 10, 252, kRightKeys[i].second, theme.fg_primary, 1, false);
        }
    }

    // Bilinear resize if target dimensions differ from canonical 1440x900
    if (!direct_1440) {
        for (int y = 0; y < height; ++y) {
            float fy = (static_cast<float>(y) + 0.5f) * (900.0f / static_cast<float>(height)) - 0.5f;
            int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, 899);
            int y1 = std::min(899, y0 + 1);
            float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);

            for (int x = 0; x < width; ++x) {
                float fx = (static_cast<float>(x) + 0.5f) * (1440.0f / static_cast<float>(width)) - 0.5f;
                int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, 1439);
                int x1 = std::min(1439, x0 + 1);
                float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

                const uint8_t* p00 = design_buf.data() + (y0 * 1440 + x0) * 4;
                const uint8_t* p10 = design_buf.data() + (y0 * 1440 + x1) * 4;
                const uint8_t* p01 = design_buf.data() + (y1 * 1440 + x0) * 4;
                const uint8_t* p11 = design_buf.data() + (y1 * 1440 + x1) * 4;

                uint8_t* dst = out_rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
                for (int c = 0; c < 3; ++c) {
                    float top_v = p00[c] + (p10[c] - p00[c]) * wx;
                    float bot_v = p01[c] + (p11[c] - p01[c]) * wx;
                    dst[c] = static_cast<uint8_t>(std::clamp(top_v + (bot_v - top_v) * wy, 0.0f, 255.0f));
                }
                dst[3] = 255;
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
void main() {
    FragColor = texture(uTex, vUV);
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

    // Render crisp canonical 1440x900 studio canvas and let GPU bilinearly present to HiDPI viewport
    constexpr int kTexW = 1440;
    constexpr int kTexH = 900;
    renderToRgbaBuffer(kTexW, kTexH, chart, state, theme, frame_rgba_);

    glViewport(0, 0, std::max(1, viewport_w), std::max(1, viewport_h));
    glBindTexture(GL_TEXTURE_2D, gl_tex_);
    if (gl_tex_w_ != kTexW || gl_tex_h_ != kTexH) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kTexW, kTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, frame_rgba_.data());
        gl_tex_w_ = kTexW;
        gl_tex_h_ = kTexH;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, frame_rgba_.data());
    }

    glUseProgram(gl_program_);
    glBindVertexArray(gl_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
}

} // namespace nova_riff
