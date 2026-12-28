#include "ui/BitmapFont.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>

namespace horror {

namespace {

constexpr int kAtlasCols = 16;
constexpr int kAtlasRows = 8;
constexpr int kCellPad = 1;
constexpr int kCellW = UiBatchRenderer::GLYPH_W + kCellPad * 2; // 10
constexpr int kCellH = UiBatchRenderer::GLYPH_H + kCellPad * 2; // 14
constexpr int kAtlasW = kAtlasCols * kCellW;                    // 160
constexpr int kAtlasH = kAtlasRows * kCellH;                    // 112
constexpr int kWhiteCellIdx = 127;

constexpr const char* kUiVertSrc = R"GLSL(
#version 330 core

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;

uniform vec2 uViewport;

out vec2 vUv;
out vec4 vColor;

void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0,
                    1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = aUv;
    vColor = aColor;
}
)GLSL";

constexpr const char* kUiFragSrc = R"GLSL(
#version 330 core

in vec2 vUv;
in vec4 vColor;

uniform sampler2D uAtlas;

out vec4 FragColor;

void main() {
    vec4 tex = texture(uAtlas, vUv);
    vec4 outColor = tex * vColor;
    if (outColor.a <= 0.001) {
        discard;
    }
    FragColor = outColor;
}
)GLSL";

using GlyphBitmap = std::array<uint8_t, 12>;

// Crisp 8x12 VCR pixel bitmap glyphs.
// Bit 7 (0x80) = leftmost pixel (col 0), Bit 0 (0x01) = rightmost pixel (col 7, kept clear for spacing).
// Row 0 = top (umlaut dots), Rows 1..9 = uppercase cap height, Rows 4..9 = lowercase x-height, Rows 10..11 = descenders.
constexpr int kGlyphCount = 108;

constexpr std::array<GlyphBitmap, kGlyphCount> kGlyphs = {{
    // 0x20 ' ' (0)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x21 '!' (1)
    {0x00, 0x18, 0x3C, 0x3C, 0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00},
    // 0x22 '"' (2)
    {0x00, 0x6C, 0x6C, 0x6C, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x23 '#' (3)
    {0x00, 0x00, 0x6C, 0x6C, 0xFE, 0x6C, 0x6C, 0xFE, 0x6C, 0x6C, 0x00, 0x00},
    // 0x24 '$' (4)
    {0x00, 0x18, 0x7E, 0xD8, 0xD0, 0x7C, 0x1E, 0x1A, 0xFC, 0x18, 0x00, 0x00},
    // 0x25 '%' (5)
    {0x00, 0x00, 0xC6, 0xCC, 0x18, 0x30, 0x60, 0xCC, 0xC6, 0x00, 0x00, 0x00},
    // 0x26 '&' (6)
    {0x00, 0x38, 0x6C, 0x6C, 0x38, 0x76, 0xDC, 0xCC, 0xCC, 0x76, 0x00, 0x00},
    // 0x27 '\'' (7)
    {0x00, 0x18, 0x18, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x28 '(' (8)
    {0x00, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00, 0x00},
    // 0x29 ')' (9)
    {0x00, 0x60, 0x30, 0x18, 0x18, 0x18, 0x18, 0x18, 0x30, 0x60, 0x00, 0x00},
    // 0x2A '*' (10)
    {0x00, 0x00, 0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00, 0x00, 0x00},
    // 0x2B '+' (11)
    {0x00, 0x00, 0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00},
    // 0x2C ',' (12)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30, 0x00},
    // 0x2D '-' (13)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x2E '.' (14)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00, 0x00},
    // 0x2F '/' (15)
    {0x00, 0x06, 0x0C, 0x0C, 0x18, 0x30, 0x30, 0x60, 0xC0, 0x80, 0x00, 0x00},
    // 0x30 '0' (16) - crisp VCR slashed zero
    {0x00, 0x7C, 0xC6, 0xCE, 0xDE, 0xF6, 0xE6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x31 '1' (17)
    {0x00, 0x18, 0x38, 0x78, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00},
    // 0x32 '2' (18)
    {0x00, 0x7C, 0xC6, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0xFE, 0x00, 0x00},
    // 0x33 '3' (19)
    {0x00, 0x7C, 0xC6, 0x06, 0x06, 0x3C, 0x06, 0x06, 0xC6, 0x7C, 0x00, 0x00},
    // 0x34 '4' (20)
    {0x00, 0x0C, 0x1C, 0x3C, 0x6C, 0xCC, 0xFE, 0x0C, 0x0C, 0x0C, 0x00, 0x00},
    // 0x35 '5' (21)
    {0x00, 0xFE, 0xC0, 0xC0, 0xFC, 0x06, 0x06, 0x06, 0xC6, 0x7C, 0x00, 0x00},
    // 0x36 '6' (22)
    {0x00, 0x3C, 0x60, 0xC0, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x37 '7' (23)
    {0x00, 0xFE, 0xC6, 0x06, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x30, 0x00, 0x00},
    // 0x38 '8' (24)
    {0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0x7C, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x39 '9' (25)
    {0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0x06, 0x0C, 0x78, 0x00, 0x00},
    // 0x3A ':' (26)
    {0x00, 0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00},
    // 0x3B ';' (27)
    {0x00, 0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x30, 0x00, 0x00},
    // 0x3C '<' (28)
    {0x00, 0x00, 0x0C, 0x18, 0x30, 0x60, 0x30, 0x18, 0x0C, 0x00, 0x00, 0x00},
    // 0x3D '=' (29)
    {0x00, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x3E '>' (30)
    {0x00, 0x00, 0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00, 0x00, 0x00},
    // 0x3F '?' (31)
    {0x00, 0x7C, 0xC6, 0x06, 0x0C, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00},
    // 0x40 '@' (32)
    {0x00, 0x7C, 0xC6, 0xDE, 0xDE, 0xDE, 0xDC, 0xC0, 0xC6, 0x7C, 0x00, 0x00},
    // 0x41 'A' (33)
    {0x00, 0x38, 0x6C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x42 'B' (34)
    {0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0x00, 0x00},
    // 0x43 'C' (35)
    {0x00, 0x7C, 0xC6, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC6, 0x7C, 0x00, 0x00},
    // 0x44 'D' (36)
    {0x00, 0xF8, 0xCC, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xCC, 0xF8, 0x00, 0x00},
    // 0x45 'E' (37)
    {0x00, 0xFE, 0xC0, 0xC0, 0xC0, 0xF8, 0xC0, 0xC0, 0xC0, 0xFE, 0x00, 0x00},
    // 0x46 'F' (38)
    {0x00, 0xFE, 0xC0, 0xC0, 0xC0, 0xF8, 0xC0, 0xC0, 0xC0, 0xC0, 0x00, 0x00},
    // 0x47 'G' (39)
    {0x00, 0x7C, 0xC6, 0xC0, 0xC0, 0xCE, 0xC6, 0xC6, 0xC6, 0x7E, 0x00, 0x00},
    // 0x48 'H' (40)
    {0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x49 'I' (41)
    {0x00, 0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00},
    // 0x4A 'J' (42)
    {0x00, 0x3E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0xCC, 0xCC, 0x78, 0x00, 0x00},
    // 0x4B 'K' (43)
    {0x00, 0xC6, 0xCC, 0xD8, 0xF0, 0xF0, 0xD8, 0xCC, 0xC6, 0xC6, 0x00, 0x00},
    // 0x4C 'L' (44)
    {0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xFE, 0x00, 0x00},
    // 0x4D 'M' (45)
    {0x00, 0xC6, 0xEE, 0xFE, 0xD6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x4E 'N' (46)
    {0x00, 0xC6, 0xE6, 0xF6, 0xFE, 0xDE, 0xCE, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x4F 'O' (47)
    {0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x50 'P' (48)
    {0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0xC0, 0xC0, 0xC0, 0xC0, 0x00, 0x00},
    // 0x51 'Q' (49)
    {0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xD6, 0xCC, 0x76, 0x00, 0x00},
    // 0x52 'R' (50)
    {0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0xD8, 0xCC, 0xC6, 0xC6, 0x00, 0x00},
    // 0x53 'S' (51)
    {0x00, 0x7C, 0xC6, 0xC0, 0x60, 0x38, 0x0C, 0x06, 0xC6, 0x7C, 0x00, 0x00},
    // 0x54 'T' (52)
    {0x00, 0xFE, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00},
    // 0x55 'U' (53)
    {0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x56 'V' (54)
    {0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x6C, 0x6C, 0x38, 0x10, 0x00, 0x00},
    // 0x57 'W' (55)
    {0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xD6, 0xFE, 0xEE, 0xC6, 0x00, 0x00},
    // 0x58 'X' (56)
    {0x00, 0xC6, 0xC6, 0x6C, 0x38, 0x38, 0x6C, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x59 'Y' (57)
    {0x00, 0xC6, 0xC6, 0x6C, 0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00},
    // 0x5A 'Z' (58)
    {0x00, 0xFE, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0xC0, 0xFE, 0x00, 0x00},
    // 0x5B '[' (59)
    {0x00, 0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00, 0x00},
    // 0x5C '\' (60)
    {0x00, 0xC0, 0x60, 0x60, 0x30, 0x18, 0x18, 0x0C, 0x06, 0x02, 0x00, 0x00},
    // 0x5D ']' (61)
    {0x00, 0x78, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x78, 0x00, 0x00},
    // 0x5E '^' (62)
    {0x00, 0x18, 0x3C, 0x66, 0xC3, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x5F '_' (63)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFE, 0x00},
    // 0x60 '`' (64)
    {0x00, 0x30, 0x18, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x61 'a' (65)
    {0x00, 0x00, 0x00, 0x00, 0x78, 0x0C, 0x7C, 0xCC, 0xCC, 0x7E, 0x00, 0x00},
    // 0x62 'b' (66)
    {0x00, 0xC0, 0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0xFC, 0x00, 0x00},
    // 0x63 'c' (67)
    {0x00, 0x00, 0x00, 0x00, 0x7C, 0xC6, 0xC0, 0xC0, 0xC6, 0x7C, 0x00, 0x00},
    // 0x64 'd' (68)
    {0x00, 0x06, 0x06, 0x06, 0x7E, 0xC6, 0xC6, 0xC6, 0xC6, 0x7E, 0x00, 0x00},
    // 0x65 'e' (69)
    {0x00, 0x00, 0x00, 0x00, 0x7C, 0xC6, 0xFE, 0xC0, 0xC6, 0x7C, 0x00, 0x00},
    // 0x66 'f' (70)
    {0x00, 0x1C, 0x36, 0x30, 0x7C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x00, 0x00},
    // 0x67 'g' (71)
    {0x00, 0x00, 0x00, 0x00, 0x7E, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0xC6, 0x7C},
    // 0x68 'h' (72)
    {0x00, 0xC0, 0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x69 'i' (73)
    {0x00, 0x18, 0x18, 0x00, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00},
    // 0x6A 'j' (74)
    {0x00, 0x0C, 0x0C, 0x00, 0x1C, 0x0C, 0x0C, 0x0C, 0x0C, 0xCC, 0xCC, 0x78},
    // 0x6B 'k' (75)
    {0x00, 0xC0, 0xC0, 0xC0, 0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0xC6, 0x00, 0x00},
    // 0x6C 'l' (76)
    {0x00, 0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00},
    // 0x6D 'm' (77)
    {0x00, 0x00, 0x00, 0x00, 0xEC, 0xFE, 0xD6, 0xD6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x6E 'n' (78)
    {0x00, 0x00, 0x00, 0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // 0x6F 'o' (79)
    {0x00, 0x00, 0x00, 0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // 0x70 'p' (80)
    {0x00, 0x00, 0x00, 0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0xC0, 0xC0, 0xC0},
    // 0x71 'q' (81)
    {0x00, 0x00, 0x00, 0x00, 0x7E, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0x06, 0x06},
    // 0x72 'r' (82)
    {0x00, 0x00, 0x00, 0x00, 0xDC, 0xE6, 0xC0, 0xC0, 0xC0, 0xC0, 0x00, 0x00},
    // 0x73 's' (83)
    {0x00, 0x00, 0x00, 0x00, 0x7E, 0xC0, 0x7C, 0x06, 0xC6, 0x7C, 0x00, 0x00},
    // 0x74 't' (84)
    {0x00, 0x30, 0x30, 0x30, 0x7C, 0x30, 0x30, 0x30, 0x36, 0x1C, 0x00, 0x00},
    // 0x75 'u' (85)
    {0x00, 0x00, 0x00, 0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7E, 0x00, 0x00},
    // 0x76 'v' (86)
    {0x00, 0x00, 0x00, 0x00, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x10, 0x00, 0x00},
    // 0x77 'w' (87)
    {0x00, 0x00, 0x00, 0x00, 0xC6, 0xC6, 0xD6, 0xD6, 0xFE, 0x6C, 0x00, 0x00},
    // 0x78 'x' (88)
    {0x00, 0x00, 0x00, 0x00, 0xC6, 0x6C, 0x38, 0x38, 0x6C, 0xC6, 0x00, 0x00},
    // 0x79 'y' (89)
    {0x00, 0x00, 0x00, 0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0xC6, 0x7C},
    // 0x7A 'z' (90)
    {0x00, 0x00, 0x00, 0x00, 0xFE, 0x0C, 0x18, 0x30, 0x60, 0xFE, 0x00, 0x00},
    // 0x7B '{' (91)
    {0x00, 0x0E, 0x18, 0x18, 0x18, 0x70, 0x18, 0x18, 0x18, 0x0E, 0x00, 0x00},
    // 0x7C '|' (92)
    {0x00, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00},
    // 0x7D '}' (93)
    {0x00, 0x70, 0x18, 0x18, 0x18, 0x0E, 0x18, 0x18, 0x18, 0x70, 0x00, 0x00},
    // 0x7E '~' (94)
    {0x00, 0x00, 0x00, 0x00, 0x76, 0xDC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},

    // --- Extended German Umlauts & UI Symbols ---
    // U+00C4 'Ä' (95)
    {0x6C, 0x00, 0x38, 0x6C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00, 0x00},
    // U+00D6 'Ö' (96)
    {0x6C, 0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // U+00DC 'Ü' (97)
    {0x6C, 0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // U+00E4 'ä' (98)
    {0x00, 0x00, 0x6C, 0x00, 0x78, 0x0C, 0x7C, 0xCC, 0xCC, 0x7E, 0x00, 0x00},
    // U+00F6 'ö' (99)
    {0x00, 0x00, 0x6C, 0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00, 0x00},
    // U+00FC 'ü' (100)
    {0x00, 0x00, 0x6C, 0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7E, 0x00, 0x00},
    // U+00DF 'ß' (101)
    {0x00, 0x3C, 0x66, 0x66, 0x6C, 0x66, 0x66, 0x66, 0x66, 0x6C, 0x60, 0x00},
    // U+25CF '●' (102) - camcorder REC indicator dot
    {0x00, 0x00, 0x38, 0x7C, 0xFE, 0xFE, 0xFE, 0x7C, 0x38, 0x00, 0x00, 0x00},
    // U+00B0 '°' (103)
    {0x00, 0x38, 0x6C, 0x6C, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // U+25BA '►' (104)
    {0x00, 0x00, 0x60, 0x78, 0x7E, 0x7E, 0x78, 0x60, 0x00, 0x00, 0x00, 0x00},
    // U+25C4 '◄' (105)
    {0x00, 0x00, 0x0C, 0x3C, 0xFC, 0xFC, 0x3C, 0x0C, 0x00, 0x00, 0x00, 0x00},
    // U+25A0 '■' (106)
    {0x00, 0x00, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0x00, 0x00, 0x00},
    // U+2013 / U+2014 '–'/'—' (107)
    {0x00, 0x00, 0x00, 0x00, 0x00, 0xFE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
}};

// Decodes one UTF-8 codepoint starting at text[index], advancing index safely.
uint32_t decodeUtf8Next(const std::string& text, std::size_t& index) {
    const std::size_t n = text.size();
    const uint8_t b0 = static_cast<uint8_t>(text[index]);
    if (b0 < 0x80u) {
        ++index;
        return static_cast<uint32_t>(b0);
    }
    if ((b0 & 0xE0u) == 0xC0u && index + 1 < n) {
        const uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
        if ((b1 & 0xC0u) == 0x80u) {
            index += 2;
            return ((static_cast<uint32_t>(b0 & 0x1Fu)) << 6) |
                   (static_cast<uint32_t>(b1 & 0x3Fu));
        }
    }
    if ((b0 & 0xF0u) == 0xE0u && index + 2 < n) {
        const uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
        const uint8_t b2 = static_cast<uint8_t>(text[index + 2]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            index += 3;
            return ((static_cast<uint32_t>(b0 & 0x0Fu)) << 12) |
                   ((static_cast<uint32_t>(b1 & 0x3Fu)) << 6) |
                   (static_cast<uint32_t>(b2 & 0x3Fu));
        }
    }
    if ((b0 & 0xF8u) == 0xF0u && index + 3 < n) {
        const uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
        const uint8_t b2 = static_cast<uint8_t>(text[index + 2]);
        const uint8_t b3 = static_cast<uint8_t>(text[index + 3]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
            index += 4;
            return ((static_cast<uint32_t>(b0 & 0x07u)) << 18) |
                   ((static_cast<uint32_t>(b1 & 0x3Fu)) << 12) |
                   ((static_cast<uint32_t>(b2 & 0x3Fu)) << 6) |
                   (static_cast<uint32_t>(b3 & 0x3Fu));
        }
    }
    // Malformed sequence: skip one byte and return replacement '?'.
    ++index;
    return static_cast<uint32_t>('?');
}

int codepointToGlyphIndex(uint32_t cp) {
    if (cp >= 0x20u && cp <= 0x7Eu) {
        return static_cast<int>(cp - 0x20u);
    }
    switch (cp) {
        case 0x00C4u: return 95;  // Ä
        case 0x00D6u: return 96;  // Ö
        case 0x00DCu: return 97;  // Ü
        case 0x00E4u: return 98;  // ä
        case 0x00F6u: return 99;  // ö
        case 0x00FCu: return 100; // ü
        case 0x00DFu: return 101; // ß
        case 0x25CFu: return 102; // ●
        case 0x00B0u: return 103; // °
        case 0x25BAu: return 104; // ►
        case 0x25C4u: return 105; // ◄
        case 0x25A0u: return 106; // ■
        case 0x2013u:
        case 0x2014u: return 107; // – / —
        default:      return static_cast<int>('?' - 0x20);
    }
}

std::vector<uint8_t> buildFontAtlasRgba() {
    std::vector<uint8_t> pixels(static_cast<std::size_t>(kAtlasW * kAtlasH * 4), 0u);

    auto setPixel = [&](int x, int y, uint8_t alpha) {
        const std::size_t idx = static_cast<std::size_t>((y * kAtlasW + x) * 4);
        pixels[idx + 0] = 255u;
        pixels[idx + 1] = 255u;
        pixels[idx + 2] = 255u;
        pixels[idx + 3] = alpha;
    };

    for (int g = 0; g < kGlyphCount; ++g) {
        const int cellCol = g % kAtlasCols;
        const int cellRow = g / kAtlasCols;
        const int baseX = cellCol * kCellW + kCellPad;
        const int baseY = cellRow * kCellH + kCellPad;
        const GlyphBitmap& bmp = kGlyphs[static_cast<std::size_t>(g)];

        for (int row = 0; row < UiBatchRenderer::GLYPH_H; ++row) {
            const uint8_t bits = bmp[static_cast<std::size_t>(row)];
            for (int col = 0; col < UiBatchRenderer::GLYPH_W; ++col) {
                if ((bits & (0x80u >> col)) != 0u) {
                    setPixel(baseX + col, baseY + row, 255u);
                }
            }
        }
    }

    // Solid white cell for untextured rectangles inside the same draw call.
    const int whiteCol = kWhiteCellIdx % kAtlasCols;
    const int whiteRow = kWhiteCellIdx / kAtlasCols;
    for (int dy = 0; dy < kCellH; ++dy) {
        for (int dx = 0; dx < kCellW; ++dx) {
            setPixel(whiteCol * kCellW + dx, whiteRow * kCellH + dy, 255u);
        }
    }

    return pixels;
}

void getWhitePixelUv(float& u, float& v) {
    const int whiteCol = kWhiteCellIdx % kAtlasCols;
    const int whiteRow = kWhiteCellIdx / kAtlasCols;
    u = (static_cast<float>(whiteCol * kCellW) + static_cast<float>(kCellW) * 0.5f) / static_cast<float>(kAtlasW);
    v = (static_cast<float>(whiteRow * kCellH) + static_cast<float>(kCellH) * 0.5f) / static_cast<float>(kAtlasH);
}

void getGlyphUv(int glyphIdx, float& u0, float& v0, float& u1, float& v1) {
    const int cellCol = glyphIdx % kAtlasCols;
    const int cellRow = glyphIdx / kAtlasCols;
    const int baseX = cellCol * kCellW + kCellPad;
    const int baseY = cellRow * kCellH + kCellPad;
    u0 = static_cast<float>(baseX) / static_cast<float>(kAtlasW);
    v0 = static_cast<float>(baseY) / static_cast<float>(kAtlasH);
    u1 = static_cast<float>(baseX + UiBatchRenderer::GLYPH_W) / static_cast<float>(kAtlasW);
    v1 = static_cast<float>(baseY + UiBatchRenderer::GLYPH_H) / static_cast<float>(kAtlasH);
}

} // namespace

UiBatchRenderer::~UiBatchRenderer() {
    shutdown();
}

UiBatchRenderer::UiBatchRenderer(UiBatchRenderer&& other) noexcept
    : m_shader(std::move(other.m_shader)),
      m_vao(std::exchange(other.m_vao, 0)),
      m_vbo(std::exchange(other.m_vbo, 0)),
      m_atlasTex(std::exchange(other.m_atlasTex, 0)),
      m_vboCapacityVertices(std::exchange(other.m_vboCapacityVertices, 0)),
      m_viewportW(std::exchange(other.m_viewportW, 0)),
      m_viewportH(std::exchange(other.m_viewportH, 0)),
      m_initialized(std::exchange(other.m_initialized, false)),
      m_inBatch(std::exchange(other.m_inBatch, false)),
      m_vertices(std::move(other.m_vertices)) {}

UiBatchRenderer& UiBatchRenderer::operator=(UiBatchRenderer&& other) noexcept {
    if (this != &other) {
        shutdown();
        m_shader = std::move(other.m_shader);
        m_vao = std::exchange(other.m_vao, 0);
        m_vbo = std::exchange(other.m_vbo, 0);
        m_atlasTex = std::exchange(other.m_atlasTex, 0);
        m_vboCapacityVertices = std::exchange(other.m_vboCapacityVertices, 0);
        m_viewportW = std::exchange(other.m_viewportW, 0);
        m_viewportH = std::exchange(other.m_viewportH, 0);
        m_initialized = std::exchange(other.m_initialized, false);
        m_inBatch = std::exchange(other.m_inBatch, false);
        m_vertices = std::move(other.m_vertices);
    }
    return *this;
}

bool UiBatchRenderer::init() {
    shutdown();

    std::string shaderErr;
    if (!m_shader.compile(kUiVertSrc, kUiFragSrc, &shaderErr)) {
        std::cerr << "[BitmapFont] Failed to compile 2D UI shader:\n" << shaderErr << '\n';
        return false;
    }

    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    glGenTextures(1, &m_atlasTex);

    if (m_vao == 0 || m_vbo == 0 || m_atlasTex == 0) {
        std::cerr << "[BitmapFont] Failed to allocate GL objects.\n";
        shutdown();
        return false;
    }

    const std::vector<uint8_t> atlasRgba = buildFontAtlasRgba();
    glBindTexture(GL_TEXTURE_2D, m_atlasTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kAtlasW, kAtlasH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, atlasRgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    constexpr std::size_t kInitialVerts = 4096;
    m_vboCapacityVertices = kInitialVerts;
    m_vertices.reserve(kInitialVerts);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(m_vboCapacityVertices * sizeof(UiVertex)),
                 nullptr, GL_STREAM_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                          reinterpret_cast<const void*>(offsetof(UiVertex, x)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                          reinterpret_cast<const void*>(offsetof(UiVertex, u)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                          reinterpret_cast<const void*>(offsetof(UiVertex, r)));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    m_initialized = true;
    return true;
}

void UiBatchRenderer::shutdown() noexcept {
    if (m_atlasTex != 0) {
        glDeleteTextures(1, &m_atlasTex);
        m_atlasTex = 0;
    }
    if (m_vbo != 0) {
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
    }
    if (m_vao != 0) {
        glDeleteVertexArrays(1, &m_vao);
        m_vao = 0;
    }
    m_shader.destroy();
    m_vertices.clear();
    m_vboCapacityVertices = 0;
    m_initialized = false;
    m_inBatch = false;
}

void UiBatchRenderer::begin(int viewportW, int viewportH) {
    if (!m_initialized || viewportW <= 0 || viewportH <= 0) {
        m_inBatch = false;
        return;
    }
    m_viewportW = viewportW;
    m_viewportH = viewportH;
    m_vertices.clear();
    m_inBatch = true;
}

void UiBatchRenderer::end() {
    if (!m_initialized || !m_inBatch) {
        m_inBatch = false;
        return;
    }
    m_inBatch = false;

    if (m_vertices.empty()) {
        return;
    }

    glViewport(0, 0, m_viewportW, m_viewportH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    m_shader.use();
    m_shader.setVec2("uViewport", glm::vec2(static_cast<float>(m_viewportW),
                                            static_cast<float>(m_viewportH)));
    m_shader.setInt("uAtlas", 0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_atlasTex);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);

    if (m_vertices.size() > m_vboCapacityVertices) {
        m_vboCapacityVertices = std::max(m_vertices.size(), m_vboCapacityVertices * 2);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(m_vboCapacityVertices * sizeof(UiVertex)),
                     nullptr, GL_STREAM_DRAW);
    } else {
        // Orphan existing buffer storage to avoid implicit synchronization stalls.
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(m_vboCapacityVertices * sizeof(UiVertex)),
                     nullptr, GL_STREAM_DRAW);
    }

    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    static_cast<GLsizeiptr>(m_vertices.size() * sizeof(UiVertex)),
                    m_vertices.data());

    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_vertices.size()));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
}

void UiBatchRenderer::emitQuad(float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               const glm::vec4& color) {
    if (!m_inBatch || w <= 0.0f || h <= 0.0f || color.a <= 0.0f) {
        return;
    }
    const float x1 = x + w;
    const float y1 = y + h;

    const UiVertex tl{x,  y,  u0, v0, color.r, color.g, color.b, color.a};
    const UiVertex tr{x1, y,  u1, v0, color.r, color.g, color.b, color.a};
    const UiVertex br{x1, y1, u1, v1, color.r, color.g, color.b, color.a};
    const UiVertex bl{x,  y1, u0, v1, color.r, color.g, color.b, color.a};

    m_vertices.push_back(tl);
    m_vertices.push_back(bl);
    m_vertices.push_back(br);
    m_vertices.push_back(tl);
    m_vertices.push_back(br);
    m_vertices.push_back(tr);
}

void UiBatchRenderer::drawRect(float x, float y, float w, float h, const glm::vec4& color) {
    float uw = 0.0f;
    float vw = 0.0f;
    getWhitePixelUv(uw, vw);
    emitQuad(x, y, w, h, uw, vw, uw, vw, color);
}

void UiBatchRenderer::drawRectOutline(float x, float y, float w, float h,
                                      float thickness, const glm::vec4& color) {
    if (thickness <= 0.0f || w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float t = std::min(thickness, std::min(w, h) * 0.5f);
    drawRect(x, y, w, t, color);                              // top
    drawRect(x, y + h - t, w, t, color);                      // bottom
    drawRect(x, y + t, t, h - 2.0f * t, color);               // left
    drawRect(x + w - t, y + t, t, h - 2.0f * t, color);       // right
}

void UiBatchRenderer::emitTextRun(float x, float y, float scale,
                                  const std::string& rawText,
                                  const glm::vec4& color) {
    const std::string utf8Text = filtered(rawText);
    if (!m_inBatch || scale <= 0.0f || utf8Text.empty() || color.a <= 0.0f) {
        return;
    }
    const float advX = static_cast<float>(GLYPH_W) * scale;
    const float advY = static_cast<float>(LINE_ADVANCE) * scale;
    const float quadW = advX;
    const float quadH = static_cast<float>(GLYPH_H) * scale;

    float penX = x;
    float penY = y;

    std::size_t idx = 0;
    while (idx < utf8Text.size()) {
        const uint32_t cp = decodeUtf8Next(utf8Text, idx);
        if (cp == '\n') {
            penX = x;
            penY += advY;
            continue;
        }
        if (cp == '\r') {
            continue;
        }
        if (cp == '\t') {
            penX += advX * 4.0f;
            continue;
        }
        if (cp != ' ') {
            const int glyphIdx = codepointToGlyphIndex(cp);
            float u0 = 0.0f;
            float v0 = 0.0f;
            float u1 = 0.0f;
            float v1 = 0.0f;
            getGlyphUv(glyphIdx, u0, v0, u1, v1);
            emitQuad(penX, penY, quadW, quadH, u0, v0, u1, v1, color);
        }
        penX += advX;
    }
}

void UiBatchRenderer::drawText(float x,
                               float y,
                               float scale,
                               const std::string& utf8Text,
                               const glm::vec4& color,
                               bool dropShadow) {
    if (!m_inBatch || scale <= 0.0f || utf8Text.empty()) {
        return;
    }
    if (dropShadow) {
        const float offset = std::max(1.0f, scale);
        const glm::vec4 shadowCol(0.0f, 0.0f, 0.0f, color.a * 0.85f);
        emitTextRun(x + offset, y + offset, scale, utf8Text, shadowCol);
    }
    emitTextRun(x, y, scale, utf8Text, color);
}

void UiBatchRenderer::drawTextCentered(float centerX,
                                       float y,
                                       float scale,
                                       const std::string& utf8Text,
                                       const glm::vec4& color,
                                       bool dropShadow) {
    const float width = measureTextWidth(utf8Text, scale);
    drawText(centerX - width * 0.5f, y, scale, utf8Text, color, dropShadow);
}

void UiBatchRenderer::drawTextRight(float rightX,
                                    float y,
                                    float scale,
                                    const std::string& utf8Text,
                                    const glm::vec4& color,
                                    bool dropShadow) {
    const float width = measureTextWidth(utf8Text, scale);
    drawText(rightX - width, y, scale, utf8Text, color, dropShadow);
}

float UiBatchRenderer::measureTextWidth(const std::string& rawText, float scale) const {
    const std::string utf8Text = filtered(rawText);
    if (scale <= 0.0f || utf8Text.empty()) {
        return 0.0f;
    }
    const float advX = static_cast<float>(GLYPH_W) * scale;
    float maxW = 0.0f;
    float curW = 0.0f;

    std::size_t idx = 0;
    while (idx < utf8Text.size()) {
        const uint32_t cp = decodeUtf8Next(utf8Text, idx);
        if (cp == '\n') {
            maxW = std::max(maxW, curW);
            curW = 0.0f;
            continue;
        }
        if (cp == '\r') {
            continue;
        }
        if (cp == '\t') {
            curW += advX * 4.0f;
            continue;
        }
        curW += advX;
    }
    return std::max(maxW, curW);
}

float UiBatchRenderer::measureTextHeight(const std::string& utf8Text, float scale) const {
    if (scale <= 0.0f || utf8Text.empty()) {
        return 0.0f;
    }
    int lines = 1;
    for (char ch : utf8Text) {
        if (ch == '\n') {
            ++lines;
        }
    }
    return static_cast<float>(GLYPH_H) * scale +
           static_cast<float>(lines - 1) * static_cast<float>(LINE_ADVANCE) * scale;
}

} // namespace horror
