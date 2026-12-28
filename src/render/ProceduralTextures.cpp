#include "render/ProceduralTextures.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace horror {

namespace {

struct Rgb {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

constexpr Rgb rgb8(int r, int g, int b) {
    return {static_cast<float>(r) / 255.0f,
            static_cast<float>(g) / 255.0f,
            static_cast<float>(b) / 255.0f};
}

constexpr Rgb mixRgb(const Rgb& a, const Rgb& b, float t) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return {a.r + (b.r - a.r) * u,
            a.g + (b.g - a.g) * u,
            a.b + (b.b - a.b) * u};
}

constexpr Rgb scaleRgb(const Rgb& c, float s) {
    return {c.r * s, c.g * s, c.b * s};
}

constexpr Rgb addRgb(const Rgb& a, const Rgb& b) {
    return {a.r + b.r, a.g + b.g, a.b + b.b};
}

uint32_t hashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash2D(int x, int y, uint32_t seed) {
    const uint32_t ux = static_cast<uint32_t>(x) * 374761393u;
    const uint32_t uy = static_cast<uint32_t>(y) * 668265263u;
    const uint32_t h = hashU32(ux ^ uy ^ (seed * 1442695041u));
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

int wrapMod(int v, int period) {
    const int r = v % period;
    return (r < 0) ? (r + period) : r;
}

float smoothstep01(float t) {
    const float c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

// Tileable bilinear value noise with integer grid period (periodX, periodY).
float tileValueNoise(float x, float y, int periodX, int periodY, uint32_t seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = smoothstep01(x - static_cast<float>(ix));
    const float fy = smoothstep01(y - static_cast<float>(iy));

    const int x0 = wrapMod(ix, periodX);
    const int x1 = wrapMod(ix + 1, periodX);
    const int y0 = wrapMod(iy, periodY);
    const int y1 = wrapMod(iy + 1, periodY);

    const float v00 = hash2D(x0, y0, seed);
    const float v10 = hash2D(x1, y0, seed);
    const float v01 = hash2D(x0, y1, seed);
    const float v11 = hash2D(x1, y1, seed);

    const float top = v00 + (v10 - v00) * fx;
    const float bot = v01 + (v11 - v01) * fx;
    return top + (bot - top) * fy;
}

// Multi-octave tileable FBM in [0, 1] over normalized UV in [0, 1).
float tileFbm(float u, float v, int baseFreq, int octaves, uint32_t seed) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    int freq = baseFreq;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * tileValueNoise(u * static_cast<float>(freq),
                                    v * static_cast<float>(freq),
                                    freq, freq, seed + static_cast<uint32_t>(i * 97));
        norm += amp;
        amp *= 0.5f;
        freq *= 2;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

// Top-down visual RGB canvas (py = 0 is visual top, py = h - 1 is visual bottom).
// Exports bottom-up RGBA8 for OpenGL glTexImage2D (v = 0 at visual bottom).
class Canvas {
public:
    Canvas(int w, int h)
        : m_w(w),
          m_h(h),
          m_pixels(static_cast<std::size_t>(w * h)),
          m_alpha(static_cast<std::size_t>(w * h), 1.0f) {}

    Canvas(int w, int h, const Rgb& bgRgb, float initAlpha)
        : m_w(w),
          m_h(h),
          m_pixels(static_cast<std::size_t>(w * h), bgRgb),
          m_alpha(static_cast<std::size_t>(w * h), initAlpha) {}

    int width() const { return m_w; }
    int height() const { return m_h; }

    void set(int x, int y, const Rgb& c) {
        if (x < 0 || x >= m_w || y < 0 || y >= m_h) {
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(y * m_w + x);
        m_pixels[idx] = c;
    }

    void setRgba(int x, int y, const Rgb& c, float a) {
        if (x < 0 || x >= m_w || y < 0 || y >= m_h) {
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(y * m_w + x);
        m_pixels[idx] = c;
        m_alpha[idx] = std::clamp(a, 0.0f, 1.0f);
    }

    void paintCutout(int x, int y, const Rgb& c, float blendFactor = 1.0f) {
        if (x < 0 || x >= m_w || y < 0 || y >= m_h) {
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(y * m_w + x);
        if (m_alpha[idx] < 0.5f) {
            m_pixels[idx] = c;
        } else {
            m_pixels[idx] = mixRgb(m_pixels[idx], c, blendFactor);
        }
        m_alpha[idx] = 1.0f;
    }

    float getAlpha(int x, int y) const {
        if (x < 0 || x >= m_w || y < 0 || y >= m_h) {
            return 0.0f;
        }
        return m_alpha[static_cast<std::size_t>(y * m_w + x)];
    }

    Rgb get(int x, int y) const {
        const int cx = std::clamp(x, 0, m_w - 1);
        const int cy = std::clamp(y, 0, m_h - 1);
        return m_pixels[static_cast<std::size_t>(cy * m_w + cx)];
    }

    void blend(int x, int y, const Rgb& c, float alpha) {
        if (x < 0 || x >= m_w || y < 0 || y >= m_h) {
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(y * m_w + x);
        m_pixels[idx] = mixRgb(m_pixels[idx], c, alpha);
    }

    void fillRect(int x0, int y0, int w, int h, const Rgb& c, float alpha = 1.0f) {
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) {
                blend(x, y, c, alpha);
            }
        }
    }

    void fillRectCutout(int x0, int y0, int w, int h, const Rgb& c, float blendFactor = 1.0f) {
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) {
                paintCutout(x, y, c, blendFactor);
            }
        }
    }

    void drawLineCutout(int x0, int y0, int x1, int y1, int halfWidth,
                        const Rgb& c, uint32_t seed, float erode = 0.0f,
                        bool darkShadow = false) {
        const int steps = std::max(1, std::max(std::abs(x1 - x0), std::abs(y1 - y0)) * 2);
        for (int s = 0; s <= steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            const int cx = static_cast<int>(std::lround(static_cast<float>(x0) + static_cast<float>(x1 - x0) * t));
            const int cy = static_cast<int>(std::lround(static_cast<float>(y0) + static_cast<float>(y1 - y0) * t));
            for (int dy = -halfWidth; dy <= halfWidth; ++dy) {
                for (int dx = -halfWidth; dx <= halfWidth; ++dx) {
                    const int px = cx + dx;
                    const int py = cy + dy;
                    const float n = hash2D(px, py, seed);
                    if (erode > 0.0f && n < erode) {
                        continue;
                    }
                    if (darkShadow && getAlpha(px + 1, py + 1) < 0.5f) {
                        paintCutout(px + 1, py + 1, rgb8(28, 32, 30), 1.0f);
                    }
                    const float shade = 0.88f + 0.24f * n;
                    paintCutout(px, py, scaleRgb(c, shade), 0.92f);
                }
            }
        }
    }

    void drawRectOutline(int x0, int y0, int w, int h, int thickness, const Rgb& c, float alpha = 1.0f) {
        fillRect(x0, y0, w, thickness, c, alpha);
        fillRect(x0, y0 + h - thickness, w, thickness, c, alpha);
        fillRect(x0, y0, thickness, h, c, alpha);
        fillRect(x0 + w - thickness, y0, thickness, h, c, alpha);
    }

    void drawRivet(int cx, int cy, int radius = 2) {
        for (int dy = -radius - 1; dy <= radius + 1; ++dy) {
            for (int dx = -radius - 1; dx <= radius + 1; ++dx) {
                const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
                if (d <= static_cast<float>(radius) + 0.35f) {
                    const float shade = (dx + dy < 0) ? 0.56f : 0.22f;
                    set(cx + dx, cy + dy, {shade, shade * 1.02f, shade * 1.04f});
                } else if (d <= static_cast<float>(radius) + 1.15f) {
                    blend(cx + dx, cy + dy, rgb8(18, 18, 20), 0.7f);
                }
            }
        }
    }

    TextureData toTextureData() const {
        TextureData out;
        out.width = m_w;
        out.height = m_h;
        out.rgba.resize(static_cast<std::size_t>(m_w * m_h * 4));
        for (int py = 0; py < m_h; ++py) {
            // Flip vertically so row 0 in TextureData::rgba is visual bottom (OpenGL v = 0).
            const int dstRow = (m_h - 1) - py;
            for (int px = 0; px < m_w; ++px) {
                const std::size_t srcIdx = static_cast<std::size_t>(py * m_w + px);
                const Rgb& c = m_pixels[srcIdx];
                const float a = m_alpha[srcIdx];
                const std::size_t dst = static_cast<std::size_t>((dstRow * m_w + px) * 4);
                out.rgba[dst + 0] = static_cast<uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
                out.rgba[dst + 1] = static_cast<uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
                out.rgba[dst + 2] = static_cast<uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
                out.rgba[dst + 3] = static_cast<uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
        return out;
    }

private:
    int m_w = 0;
    int m_h = 0;
    std::vector<Rgb> m_pixels;
    std::vector<float> m_alpha;
};

// Crisp 5x7 bitmap glyphs for bunker wall signage, door labels, and environmental graffiti.
// Each uint8_t uses bits 4..0 (MSB on left: bit 4 = col 0, bit 0 = col 4).
std::array<uint8_t, 7> getGlyph5x7Codepoint(uint32_t cp) {
    switch (cp) {
        case 'A': return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'B': return {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
        case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
        case 'D': return {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C};
        case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
        case 'F': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
        case 'G': return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F};
        case 'H': return {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'I': return {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case 'J': return {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C};
        case 'K': return {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
        case 'L': return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
        case 'M': return {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11};
        case 'N': return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
        case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'P': return {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
        case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
        case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
        case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
        case 'T': return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
        case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'V': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04};
        case 'W': return {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
        case 'X': return {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
        case 'Y': return {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
        case 'Z': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
        case 0xC4u: return {0x0A, 0x00, 0x0E, 0x11, 0x1F, 0x11, 0x11}; // Ä
        case 0xD6u: return {0x0A, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E}; // Ö
        case 0xDCu: return {0x0A, 0x00, 0x11, 0x11, 0x11, 0x11, 0x0E}; // Ü
        case '0': return {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
        case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case '2': return {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F};
        case '3': return {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E};
        case '4': return {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
        case '5': return {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E};
        case '6': return {0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E};
        case '7': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
        case '8': return {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
        case '9': return {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E};
        case '?': return {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
        case '!': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
        case '/': return {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};
        case '-': return {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
        case '>': return {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08};
        case '[': return {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
        case ']': return {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
        case ':': return {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
        case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x06};
        case ' ':
        default:  return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    }
}

std::array<uint8_t, 7> getSignGlyph5x7(char ch) {
    return getGlyph5x7Codepoint(static_cast<uint32_t>(static_cast<unsigned char>(ch)));
}

std::vector<uint32_t> decodeUtf8Codepoints(const char* s) {
    std::vector<uint32_t> out;
    if (s == nullptr) {
        return out;
    }
    const auto* p = reinterpret_cast<const uint8_t*>(s);
    while (*p != 0u) {
        if (*p < 0x80u) {
            out.push_back(*p++);
        } else if ((*p & 0xE0u) == 0xC0u && p[1] != 0u) {
            const uint32_t cp = (static_cast<uint32_t>(p[0] & 0x1Fu) << 6u) |
                                static_cast<uint32_t>(p[1] & 0x3Fu);
            out.push_back(cp);
            p += 2;
        } else {
            ++p;
        }
    }
    return out;
}

void drawGraffitiTextCentered(Canvas& canvas,
                              int centerY,
                              int scale,
                              const char* utf8Text,
                              const Rgb& mainColor,
                              const Rgb& edgeColor,
                              uint32_t seed,
                              int jitterY,
                              float slopePerChar,
                              float erodeProb,
                              bool carvedShadow) {
    const std::vector<uint32_t> cps = decodeUtf8Codepoints(utf8Text);
    const int len = static_cast<int>(cps.size());
    if (len <= 0 || scale <= 0) {
        return;
    }
    const int advance = 6 * scale;
    const int totalW = len * advance - scale;
    const int totalH = 7 * scale;
    const int startX = (canvas.width() - totalW) / 2;
    const int startY = centerY - totalH / 2;

    for (int i = 0; i < len; ++i) {
        const auto glyph = getGlyph5x7Codepoint(cps[static_cast<std::size_t>(i)]);
        const float hChar = hash2D(i * 13, centerY, seed + 17u);
        const int yOff = (jitterY > 0)
            ? static_cast<int>(std::lround((hChar * 2.0f - 1.0f) * static_cast<float>(jitterY)))
            : 0;
        const int slopeOff = static_cast<int>(std::lround(
            (static_cast<float>(i) - static_cast<float>(len - 1) * 0.5f) * slopePerChar));
        const int gx = startX + i * advance;
        const int gy = startY + yOff + slopeOff;

        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if ((glyph[static_cast<std::size_t>(row)] & (1u << (4 - col))) == 0u) {
                    continue;
                }
                for (int sy = 0; sy < scale; ++sy) {
                    for (int sx = 0; sx < scale; ++sx) {
                        const int px = gx + col * scale + sx;
                        const int py = gy + row * scale + sy;
                        const float n = hash2D(px, py, seed + 59u);
                        if (n < erodeProb) {
                            continue;
                        }
                        if (carvedShadow && canvas.getAlpha(px + 1, py + 1) < 0.5f) {
                            canvas.paintCutout(px + 1, py + 1, rgb8(28, 32, 30), 1.0f);
                        }
                        const bool isEdge = (sx == 0 || sy == 0 || sx == scale - 1 || sy == scale - 1);
                        const Rgb base = (isEdge && n < 0.42f) ? edgeColor : mainColor;
                        const Rgb colOut = scaleRgb(base, 0.86f + 0.24f * hash2D(px, py, seed + 101u));
                        canvas.paintCutout(px, py, colOut, 0.95f);
                    }
                }
            }
        }
    }
}

void drawPixelTextCentered(Canvas& canvas,
                           int centerY,
                           int scale,
                           const char* text,
                           const Rgb& color,
                           bool shadow = true) {
    const int len = static_cast<int>(std::strlen(text));
    if (len <= 0 || scale <= 0) {
        return;
    }
    const int advance = 6 * scale;
    const int totalW = len * advance - scale;
    const int totalH = 7 * scale;
    const int startX = (canvas.width() - totalW) / 2;
    const int startY = centerY - totalH / 2;

    for (int i = 0; i < len; ++i) {
        const auto glyph = getSignGlyph5x7(text[i]);
        const int gx = startX + i * advance;
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if ((glyph[static_cast<std::size_t>(row)] & (1u << (4 - col))) == 0u) {
                    continue;
                }
                if (shadow) {
                    canvas.fillRect(gx + col * scale + scale,
                                    startY + row * scale + scale,
                                    scale, scale, rgb8(10, 12, 12), 0.85f);
                }
                canvas.fillRect(gx + col * scale, startY + row * scale, scale, scale, color, 1.0f);
            }
        }
    }
}

// Generates a weathered bunker concrete wall with sector-colored accent band,
// seams, rivets, damp streaks, and bottom mildew grime.
TextureData makeSectorWall(const Rgb& accentColor, uint32_t seed) {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);

    const Rgb concreteDark = rgb8(54, 58, 56);
    const Rgb concreteLight = rgb8(104, 108, 103);
    const Rgb dampTint = rgb8(32, 38, 34);
    const Rgb rustTint = rgb8(92, 48, 28);

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float macro = tileFbm(u, v, 4, 4, seed + 11u);
            const float grain = hash2D(x, y, seed + 29u);
            const float pits = (grain < 0.08f) ? -0.18f : ((grain > 0.94f) ? 0.08f : 0.0f);

            Rgb col = mixRgb(concreteDark, concreteLight, macro * 0.82f + grain * 0.18f);
            col = addRgb(col, {pits * 0.45f, pits * 0.45f, pits * 0.42f});

            // Damp vertical water seepage streaks descending from upper seams.
            const float streakNoise = tileValueNoise(u * 16.0f, v * 2.0f, 16, 2, seed + 47u);
            const float dampMask = smoothstep01((streakNoise - 0.56f) * 3.2f) * (1.0f - v * 0.35f);
            col = mixRgb(col, dampTint, dampMask * 0.42f);

            // Concrete panel seams (vertical at x=0, 64; horizontal at y=36, 98).
            const bool vSeam = (x == 0 || x == 64);
            const bool vBevel = (x == 1 || x == 65);
            const bool hSeam = (y == 36 || y == 98);
            const bool hBevel = (y == 37 || y == 99);
            if (vSeam || hSeam) {
                col = scaleRgb(col, 0.38f);
            } else if (vBevel || hBevel) {
                col = scaleRgb(col, 1.18f);
            }

            // Sector identification paint stripe across middle band (y = 54..68).
            if (y >= 52 && y <= 70) {
                const float wear = tileFbm(u, v, 8, 3, seed + 83u);
                const float chip = smoothstep01((wear - 0.32f) * 2.8f);
                if (y == 52 || y == 53 || y == 69 || y == 70) {
                    col = mixRgb(col, rgb8(24, 26, 26), 0.78f * chip);
                } else {
                    const float stripeShade = 0.82f + 0.25f * macro;
                    col = mixRgb(col, scaleRgb(accentColor, stripeShade), 0.84f * chip);
                }
            }

            // Subtle rust leaks near mid-horizontal seam.
            if (y > 37 && y < 56) {
                const float rustCol = tileValueNoise(u * 24.0f, 0.0f, 24, 1, seed + 131u);
                const float dripLen = (rustCol - 0.62f) * 48.0f;
                if (static_cast<float>(y - 37) < dripLen) {
                    col = mixRgb(col, rustTint, 0.45f);
                }
            }

            // Lower wall floor grime & dark concrete baseboard.
            const float grime = smoothstep01((v - 0.72f) / 0.28f);
            col = mixRgb(col, rgb8(22, 24, 21), grime * (0.55f + 0.28f * macro));
            if (y >= 118) {
                col = mixRgb(col, rgb8(30, 32, 32), 0.75f);
                if (y == 118) {
                    col = scaleRgb(col, 0.45f);
                }
            }
            // Subtle upper ceiling shadow band.
            if (y < 8) {
                col = scaleRgb(col, 0.72f + 0.035f * static_cast<float>(y));
            }

            c.set(x, y, col);
        }
    }

    // Panel corner rivets.
    const int rivetXs[] = {6, 58, 70, 122};
    const int rivetYs[] = {8, 31, 42, 92, 104};
    for (int rx : rivetXs) {
        for (int ry : rivetYs) {
            c.drawRivet(rx, ry, 1);
        }
    }

    return c.toTextureData();
}

TextureData makeFloorConcrete() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 201u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float micro = hash2D(x, y, seed + 19u);
            const float puddle = smoothstep01((tileFbm(u, v, 4, 3, seed + 77u) - 0.62f) * 3.5f);

            Rgb col = mixRgb(rgb8(42, 44, 43), rgb8(82, 84, 80), fbm * 0.8f + micro * 0.2f);
            // Dark oil/moisture patches.
            col = mixRgb(col, rgb8(22, 26, 25), puddle * 0.55f);

            // 2x2 slab expansion joints.
            const bool seam = (x == 0 || x == 64 || y == 0 || y == 64);
            const bool bevel = (x == 1 || x == 65 || y == 1 || y == 65);
            if (seam) {
                col = scaleRgb(col, 0.35f);
            } else if (bevel) {
                col = scaleRgb(col, 1.15f);
            }

            // Fine concrete cracks.
            const float crackField = std::abs(tileFbm(u, v, 8, 3, seed + 151u) - 0.5f);
            if (crackField < 0.012f && micro > 0.25f) {
                col = scaleRgb(col, 0.52f);
            }

            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makeFloorGrate() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 307u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float rust = tileFbm(u, v, 6, 3, seed + 13u);
            const float grit = hash2D(x, y, seed + 37u);

            const bool outerBorder = (x < 6 || x >= W - 6 || y < 6 || y >= H - 6);
            const bool crossBeam = (std::abs(x - 64) < 3 || std::abs(y - 64) < 3);
            const int gx = x % 16;
            const int gy = y % 16;
            const bool bar = (gx < 3 || gy < 3);
            const bool diagBar = (std::abs((x + y) % 16 - 8) <= 1) || (std::abs((x - y + 128) % 16 - 8) <= 1);

            Rgb col;
            if (outerBorder || crossBeam || bar || diagBar) {
                const bool edgeHi = (gx == 0 || gy == 0 || x == 5 || y == 5);
                col = mixRgb(rgb8(54, 58, 60), rgb8(102, 108, 112), grit * 0.35f + (edgeHi ? 0.45f : 0.1f));
                if (rust > 0.58f) {
                    col = mixRgb(col, rgb8(108, 52, 26), (rust - 0.58f) * 1.9f);
                }
            } else {
                // Deep dark void beneath grating.
                col = mixRgb(rgb8(8, 10, 11), rgb8(20, 22, 24), grit * 0.5f);
            }
            c.set(x, y, col);
        }
    }
    c.drawRivet(3, 3, 1);
    c.drawRivet(124, 3, 1);
    c.drawRivet(3, 124, 1);
    c.drawRivet(124, 124, 1);
    return c.toTextureData();
}

TextureData makeCeilingPanel() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 409u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float noise = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 53u);

            Rgb col = mixRgb(rgb8(34, 37, 38), rgb8(64, 68, 68), noise * 0.75f + grain * 0.25f);

            // Recessed acoustic tile frame (4x4 grid of 32x32 tiles).
            const int tx = x % 32;
            const int ty = y % 32;
            if (tx < 2 || ty < 2) {
                col = rgb8(20, 22, 23);
            } else if (tx == 2 || ty == 2) {
                col = scaleRgb(col, 1.25f);
            } else if ((x % 4 == 0) && (y % 4 == 0) && tx > 4 && tx < 29 && ty > 4 && ty < 29) {
                // Subtle industrial perforation pinholes.
                col = scaleRgb(col, 0.74f);
            }

            // Overhead utility conduit strip along y = 58..69.
            if (y >= 58 && y <= 69) {
                const float cyl = 1.0f - std::abs((static_cast<float>(y) - 63.5f) / 6.0f);
                col = mixRgb(rgb8(26, 28, 30), rgb8(78, 82, 84), cyl * 0.75f + grain * 0.15f);
            }

            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makeDoorMetal() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 521u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 17u);

            // Heavy brushed gunmetal steel base.
            const float brush = tileValueNoise(u * 4.0f, v * 32.0f, 4, 32, seed + 61u);
            Rgb col = mixRgb(rgb8(46, 52, 56), rgb8(96, 102, 106), fbm * 0.6f + brush * 0.25f + grain * 0.15f);

            // Heavy outer steel frame border.
            if (x < 7 || x >= W - 7 || y < 7 || y >= H - 7) {
                col = scaleRgb(col, 0.72f);
            }
            if (x == 7 || x == W - 8 || y == 7 || y == H - 8) {
                col = scaleRgb(col, 1.32f);
            }

            // Diagonal yellow-black hazard stripe bands (top header y=8..20 and lower band y=102..118).
            if ((x >= 8 && x < W - 8) && ((y >= 9 && y <= 19) || (y >= 102 && y <= 118))) {
                const int stripe = ((x + y) / 10) & 1;
                const Rgb yellow = scaleRgb(rgb8(218, 174, 32), 0.78f + 0.30f * fbm);
                const Rgb black = rgb8(24, 24, 24);
                col = (stripe == 0) ? yellow : black;
                if (y == 9 || y == 19 || y == 102 || y == 118) {
                    col = rgb8(18, 18, 18);
                }
            }

            // Recessed armored upper panel (y=26..64) & lower kickplate (y=72..96).
            const bool upperRecess = (x >= 16 && x <= W - 17 && y >= 27 && y <= 64);
            const bool lowerRecess = (x >= 16 && x <= W - 17 && y >= 74 && y <= 95);
            if (upperRecess || lowerRecess) {
                col = scaleRgb(col, 0.80f);
                if (x == 16 || y == 27 || y == 74) {
                    col = scaleRgb(col, 0.55f);
                } else if (x == W - 17 || y == 64 || y == 95) {
                    col = scaleRgb(col, 1.40f);
                }
            }

            // Center vertical interlocking steel seam.
            if (x == 63 || x == 64) {
                col = rgb8(18, 20, 22);
            } else if (x == 62 || x == 65) {
                col = scaleRgb(col, 1.20f);
            }

            // Rust & grime along bottom kick edge.
            if (y > 96) {
                const float rust = smoothstep01((fbm - 0.45f) * 2.5f);
                col = mixRgb(col, rgb8(88, 46, 26), rust * 0.48f);
            }

            c.set(x, y, col);
        }
    }

    // Armored reinforced slit window in upper center.
    c.fillRect(36, 36, 56, 18, rgb8(16, 22, 24));
    c.drawRectOutline(36, 36, 56, 18, 2, rgb8(40, 44, 48));
    // Vertical protective window bars.
    for (int bx = 46; bx <= 82; bx += 12) {
        c.fillRect(bx, 38, 3, 14, rgb8(68, 72, 74));
    }

    // Electronic lock box & amber status LED near right mid-latch.
    c.fillRect(94, 58, 20, 22, rgb8(30, 34, 38));
    c.drawRectOutline(94, 58, 20, 22, 1, rgb8(95, 100, 105));
    c.fillRect(99, 63, 10, 4, rgb8(235, 155, 36)); // amber status indicator
    c.fillRect(100, 71, 8, 5, rgb8(75, 80, 84));  // handle grip

    // Heavy structural rivets.
    for (int ry : {14, 46, 84, 112}) {
        c.drawRivet(4, ry, 1);
        c.drawRivet(123, ry, 1);
    }

    return c.toTextureData();
}

TextureData makeExitGate(bool unlocked) {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    const uint32_t seed = unlocked ? 631u : 619u;

    const Rgb statusGlow = unlocked ? rgb8(48, 240, 118) : rgb8(235, 42, 36);
    const Rgb statusDim = unlocked ? rgb8(24, 112, 56) : rgb8(116, 22, 20);

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 23u);

            Rgb col = mixRgb(rgb8(38, 43, 46), rgb8(82, 88, 92), fbm * 0.75f + grain * 0.25f);

            // Thick bulkhead frame & diagonal blast-door ribs.
            if (x < 10 || x >= W - 10 || y < 10 || y >= H - 10) {
                col = scaleRgb(col, 0.68f);
            }

            // Hazard stripes along left & right vertical borders.
            if ((x >= 2 && x <= 8) || (x >= W - 9 && x <= W - 3)) {
                const int stripe = ((x + y) / 8) & 1;
                col = (stripe == 0) ? scaleRgb(statusGlow, 0.72f) : rgb8(20, 20, 22);
            }

            // Bottom hazard threshold.
            if (y >= H - 12 && x >= 10 && x < W - 10) {
                const int stripe = ((x - y + 256) / 10) & 1;
                col = (stripe == 0) ? scaleRgb(statusGlow, 0.75f) : rgb8(20, 20, 22);
            }

            // Center vertical heavy airlock seal.
            if (std::abs(x - 64) <= 2) {
                col = (x == 64) ? rgb8(14, 16, 18) : statusDim;
            }

            // Armored lower pressure ribs.
            if (y >= 72 && y <= 108 && x >= 16 && x <= W - 17) {
                if ((y - 72) % 9 < 3) {
                    col = scaleRgb(col, 0.65f);
                } else if ((y - 72) % 9 == 3) {
                    col = scaleRgb(col, 1.25f);
                }
            }

            c.set(x, y, col);
        }
    }

    // Glowing overhead airlock status bar.
    c.fillRect(16, 14, 96, 12, rgb8(16, 18, 20));
    c.drawRectOutline(16, 14, 96, 12, 1, rgb8(90, 96, 100));
    for (int i = 0; i < 6; ++i) {
        c.fillRect(22 + i * 15, 17, 10, 6, statusGlow);
    }

    // Center electronic status display plate ("LOCKED" or "OPEN").
    c.fillRect(16, 34, 96, 30, rgb8(16, 20, 22));
    c.drawRectOutline(16, 34, 96, 30, 2, statusDim);
    drawPixelTextCentered(c, 49, 2, unlocked ? "OPEN" : "LOCKED", statusGlow, true);

    // Corner pressure bolts.
    for (int bx : {14, 113}) {
        for (int by : {14, 68, 110}) {
            c.drawRivet(bx, by, 2);
        }
    }

    return c.toTextureData();
}

TextureData makeLockerFront() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 701u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 31u);

            // Painted industrial olive-steel locker door.
            Rgb col = mixRgb(rgb8(52, 62, 58), rgb8(88, 100, 94), fbm * 0.75f + grain * 0.25f);

            // Outer recessed door casing & seam.
            if (x < 6 || x >= W - 6 || y < 5 || y >= H - 5) {
                col = scaleRgb(col, 0.58f);
            } else if (x == 6 || x == W - 7 || y == 5 || y == H - 6) {
                col = rgb8(16, 18, 18);
            } else if (x == 7 || y == 6) {
                col = scaleRgb(col, 1.25f);
            }

            // Scratches & rust wear near bottom and handle side.
            if (y > 98) {
                const float rust = smoothstep01((fbm - 0.42f) * 2.8f);
                col = mixRgb(col, rgb8(96, 50, 28), rust * 0.62f);
            }

            c.set(x, y, col);
        }
    }

    // Upper horizontal louvered ventilation slats (6 crisp dark slits!).
    for (int s = 0; s < 6; ++s) {
        const int sy = 14 + s * 6;
        c.fillRect(20, sy, 88, 1, rgb8(116, 128, 122));     // lit upper louver lip
        c.fillRect(20, sy + 1, 88, 3, rgb8(10, 12, 12));    // deep dark vent slot
        c.fillRect(20, sy + 4, 88, 1, rgb8(40, 46, 44));    // lower shadow bevel
    }

    // Small stamped locker plate below upper vents.
    c.fillRect(46, 54, 36, 12, rgb8(30, 34, 34));
    c.drawRectOutline(46, 54, 36, 12, 1, rgb8(104, 112, 108));
    drawPixelTextCentered(c, 60, 1, "04", rgb8(195, 202, 192), false);

    // Metal latch plate & recessed handle on right side.
    c.fillRect(96, 62, 16, 26, rgb8(36, 40, 42));
    c.drawRectOutline(96, 62, 16, 26, 1, rgb8(110, 118, 116));
    c.fillRect(101, 66, 6, 16, rgb8(16, 18, 20));     // handle recess
    c.fillRect(102, 68, 4, 12, rgb8(138, 146, 144));  // vertical metal pull handle

    // Lower ventilation slats (4 slits).
    for (int s = 0; s < 4; ++s) {
        const int sy = 94 + s * 6;
        c.fillRect(20, sy, 88, 1, rgb8(102, 112, 106));
        c.fillRect(20, sy + 1, 88, 3, rgb8(12, 14, 14));
    }

    // Left hinges.
    c.fillRect(5, 22, 4, 12, rgb8(42, 46, 46));
    c.fillRect(5, 92, 4, 12, rgb8(42, 46, 46));

    return c.toTextureData();
}

TextureData makeLockerSide() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 733u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 3, seed);
            const float grain = hash2D(x, y, seed + 19u);

            Rgb col = mixRgb(rgb8(46, 56, 52), rgb8(78, 90, 84), fbm * 0.75f + grain * 0.25f);
            if (x == 0 || x == W - 1 || y == 0 || y == H - 1) {
                col = scaleRgb(col, 0.55f);
            }
            if (y > 48) {
                col = mixRgb(col, rgb8(88, 46, 26), smoothstep01((fbm - 0.45f) * 2.5f) * 0.55f);
            }
            c.set(x, y, col);
        }
    }
    c.drawRivet(4, 4, 1);
    c.drawRivet(59, 4, 1);
    c.drawRivet(4, 59, 1);
    c.drawRivet(59, 59, 1);
    return c.toTextureData();
}

TextureData makeWallSign(const char* mainText,
                         const char* subText,
                         const Rgb& accentColor,
                         const Rgb& textColor,
                         uint32_t seed) {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 41u);

            // Weathered dark painted steel backing plate.
            Rgb col = mixRgb(rgb8(24, 28, 30), rgb8(48, 52, 54), fbm * 0.7f + grain * 0.3f);

            // Outer rusty metal flange.
            if (x < 6 || x >= W - 6 || y < 6 || y >= H - 6) {
                col = mixRgb(rgb8(64, 68, 70), rgb8(102, 54, 30), smoothstep01((fbm - 0.45f) * 2.5f) * 0.65f);
            }

            // Sector accent top & bottom header bars.
            if ((x >= 10 && x < W - 10) && ((y >= 12 && y <= 24) || (y >= H - 25 && y <= H - 13))) {
                const float wear = smoothstep01((tileFbm(u, v, 8, 3, seed + 89u) - 0.24f) * 3.0f);
                col = mixRgb(col, scaleRgb(accentColor, 0.85f + 0.22f * fbm), 0.90f * wear);
            }

            c.set(x, y, col);
        }
    }

    // Crisp inner border around dark sign plaque.
    c.drawRectOutline(7, 7, W - 14, H - 14, 2, scaleRgb(accentColor, 0.85f));
    c.drawRectOutline(10, 27, W - 20, H - 54, 1, rgb8(82, 88, 90));

    // Bold readable main code ("SEC-A".."SEC-D" or "EXIT").
    const int mainScale = (std::strlen(mainText) <= 4) ? 4 : 3;
    drawPixelTextCentered(c, 56, mainScale, mainText, textColor, true);

    // Smaller subtitle ("SECTOR 01" or "AIRLOCK").
    drawPixelTextCentered(c, 84, 2, subText, scaleRgb(accentColor, 1.05f), true);

    // Subtle diagonal grime scratches across sign for weathered bunker feel.
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float scratch = tileValueNoise(static_cast<float>(x) * 0.14f,
                                                 static_cast<float>(y) * 0.04f,
                                                 16, 8, seed + 173u);
            if (scratch > 0.86f) {
                c.blend(x, y, rgb8(18, 20, 20), 0.35f);
            }
        }
    }

    // Mounting bolts in all four corners.
    c.drawRivet(4, 4, 2);
    c.drawRivet(W - 5, 4, 2);
    c.drawRivet(4, H - 5, 2);
    c.drawRivet(W - 5, H - 5, 2);

    return c.toTextureData();
}

TextureData makeCoreCrystal() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 811u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 3, seed);
            const float pulse = 0.5f + 0.5f * std::sin((u * 4.0f + v * 2.0f) * 6.2831853f);

            // Bright luminous cyan energy core with crystalline veins.
            Rgb col = mixRgb(rgb8(20, 148, 198), rgb8(168, 250, 255), fbm * 0.55f + pulse * 0.45f);

            // Subtle bright energy lattice lines.
            const bool vein = (std::abs(((x + y) % 16) - 8) == 0) || (std::abs(((x - y + 64) % 16) - 8) == 0);
            if (vein) {
                col = mixRgb(col, rgb8(225, 255, 255), 0.65f);
            }

            // Dark metallic containment rings top/bottom and center band.
            if (y < 7 || y >= H - 7 || (y >= 29 && y <= 34)) {
                const float metal = 0.4f + 0.4f * hash2D(x, y, seed + 9u);
                col = mixRgb(rgb8(26, 36, 44), rgb8(78, 96, 108), metal);
                if (y == 7 || y == H - 8 || y == 29 || y == 34) {
                    col = rgb8(110, 245, 255);
                }
            }

            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makeBatteryPack() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 853u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float grain = hash2D(x, y, seed);

            Rgb col;
            if (y < 10 || y >= H - 10) {
                // Brushed silver metal terminal caps.
                const float sheen = 0.5f + 0.5f * std::sin(u * 6.2831853f);
                col = mixRgb(rgb8(96, 102, 106), rgb8(185, 192, 196), sheen * 0.65f + grain * 0.25f);
            } else if (y < 22) {
                // Bold amber/yellow industrial top band.
                col = mixRgb(rgb8(205, 152, 24), rgb8(244, 196, 48), 0.6f + 0.4f * grain);
            } else {
                // Matte black rugged battery casing.
                col = mixRgb(rgb8(24, 28, 30), rgb8(48, 52, 54), grain * 0.55f + v * 0.2f);
            }

            if (y == 10 || y == 22 || y == H - 10) {
                col = rgb8(16, 18, 20);
            }
            c.set(x, y, col);
        }
    }

    // Green charge level LED bars & high-contrast lightning bolt icon.
    c.fillRect(10, 28, 12, 5, rgb8(68, 232, 92));
    c.fillRect(10, 36, 12, 5, rgb8(68, 232, 92));
    c.fillRect(10, 44, 12, 5, rgb8(232, 198, 42));

    // Pixel lightning bolt on right half.
    c.fillRect(40, 27, 8, 4, rgb8(248, 212, 48));
    c.fillRect(36, 31, 9, 4, rgb8(248, 212, 48));
    c.fillRect(34, 35, 14, 4, rgb8(248, 212, 48));
    c.fillRect(39, 39, 8, 4, rgb8(248, 212, 48));
    c.fillRect(35, 43, 8, 5, rgb8(248, 212, 48));

    return c.toTextureData();
}

TextureData makeGlowstick() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 887u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float grain = hash2D(x, y, seed);

            Rgb col;
            if (y < 9 || y >= H - 9) {
                // Dark ribbed plastic end caps.
                col = mixRgb(rgb8(18, 22, 20), rgb8(42, 48, 44), ((x & 2) ? 0.65f : 0.2f) + grain * 0.15f);
            } else {
                // Luminous neon-green chemiluminescent tube with bright inner core highlight.
                const float cyl = 0.5f + 0.5f * std::sin(u * 6.2831853f);
                const float bubble = tileFbm(u, v, 8, 2, seed + 11u);
                col = mixRgb(rgb8(52, 228, 72), rgb8(215, 255, 200), cyl * 0.55f + bubble * 0.35f + grain * 0.1f);
            }
            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makeSentinelBody() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 919u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float rust = tileFbm(u, v, 8, 3, seed + 43u);
            const float grain = hash2D(x, y, seed + 71u);

            // Dark charred cybernetic armor plating.
            Rgb col = mixRgb(rgb8(20, 22, 25), rgb8(58, 62, 66), fbm * 0.72f + grain * 0.28f);

            // Oxidized corrosion patches.
            if (rust > 0.58f) {
                col = mixRgb(col, rgb8(102, 42, 22), (rust - 0.58f) * 1.9f);
            }

            // Angular armor plate seams.
            const bool seam = (x % 32 == 0) || (y % 32 == 0) ||
                              (std::abs((x % 32) - (y % 32)) == 0 && (x % 64 < 32));
            if (seam) {
                col = rgb8(10, 10, 12);
            }

            // Ribbed hydraulic conduit strips.
            if ((x >= 10 && x <= 18) || (x >= 108 && x <= 116)) {
                col = ((y / 3) & 1) ? rgb8(26, 28, 30) : rgb8(48, 50, 54);
            }

            // Glowing crimson cybernetic circuitry traces.
            const bool traceH = (y == 24 || y == 64 || y == 96) && (x > 20 && x < 108) && ((x / 16) % 2 == 0);
            const bool traceV = (x == 48 || x == 80) && (y > 16 && y < 112) && ((y / 20) % 2 == 1);
            if (traceH || traceV) {
                col = rgb8(224, 34, 34);
            } else {
                // Soft red emissive bleed adjacent to traces.
                const bool nearH = (std::abs(y - 24) == 1 || std::abs(y - 64) == 1 || std::abs(y - 96) == 1)
                                   && (x > 20 && x < 108) && ((x / 16) % 2 == 0);
                const bool nearV = (std::abs(x - 48) == 1 || std::abs(x - 80) == 1)
                                   && (y > 16 && y < 112) && ((y / 20) % 2 == 1);
                if (nearH || nearV) {
                    col = mixRgb(col, rgb8(150, 22, 22), 0.65f);
                }
            }

            c.set(x, y, col);
        }
    }

    // Glowing red sensor nodes at circuit junctions.
    for (int ny : {24, 64, 96}) {
        c.fillRect(46, ny - 2, 5, 5, rgb8(255, 54, 46));
        c.fillRect(78, ny - 2, 5, 5, rgb8(255, 54, 46));
    }

    return c.toTextureData();
}

TextureData makeListenerBody() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 953u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float organic = tileFbm(u, v, 4, 4, seed);
            // Stretched vertical fibrous muscle/tendon striations.
            const float fiber = tileFbm(u * 2.0f, v * 0.5f, 8, 3, seed + 37u);
            const float charNoise = tileFbm(u, v, 6, 3, seed + 83u);
            const float grain = hash2D(x, y, seed + 127u);

            // Pale ash-bone mottled skin.
            Rgb col = mixRgb(rgb8(116, 108, 102), rgb8(194, 188, 178), organic * 0.65f + fiber * 0.25f + grain * 0.10f);

            // Striated pale-pink/crimson exposed sinew veins.
            const float veinField = std::abs(fiber - 0.5f);
            if (veinField < 0.045f) {
                const float t = 1.0f - veinField / 0.045f;
                col = mixRgb(col, rgb8(118, 36, 40), t * 0.72f);
            }

            // Charred darkened creases & sunken organic pits.
            if (charNoise > 0.64f) {
                col = mixRgb(col, rgb8(32, 26, 26), (charNoise - 0.64f) * 2.2f);
            }
            if (grain < 0.035f) {
                col = scaleRgb(col, 0.45f);
            }

            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makePipeRust() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 991u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float rust = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 29u);

            // Oxidized iron base + heavy orange-brown flaky rust.
            Rgb col = mixRgb(rgb8(46, 44, 42), rgb8(82, 76, 72), grain * 0.35f + rust * 0.65f);
            const float rustPatch = smoothstep01((rust - 0.36f) * 2.4f);
            col = mixRgb(col, mixRgb(rgb8(118, 52, 24), rgb8(152, 74, 32), grain), rustPatch * 0.85f);

            // Horizontal bolted pipe joint flange rings.
            if (y == 0 || y == 1 || y == 31 || y == 32) {
                col = scaleRgb(col, 0.45f);
            } else if (y == 2 || y == 33) {
                col = scaleRgb(col, 1.30f);
            }

            c.set(x, y, col);
        }
    }
    return c.toTextureData();
}

TextureData makeServerRack() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 1031u;

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float grain = hash2D(x, y, seed);
            // Dark vintage steel server cabinet.
            Rgb col = mixRgb(rgb8(20, 24, 26), rgb8(38, 42, 46), grain * 0.45f);
            if (x < 6 || x >= W - 6 || y < 4 || y >= H - 4) {
                col = mixRgb(rgb8(34, 38, 42), rgb8(54, 58, 62), grain * 0.4f);
            }
            c.set(x, y, col);
        }
    }

    // 7 stacked 1U/2U mainframe blade bays.
    for (int bay = 0; bay < 7; ++bay) {
        const int by = 6 + bay * 17;
        c.fillRect(8, by, W - 16, 14, rgb8(26, 30, 34));
        c.drawRectOutline(8, by, W - 16, 14, 1, rgb8(56, 62, 66));

        // Left ventilation grille slots.
        for (int sx = 12; sx < 68; sx += 4) {
            c.fillRect(sx, by + 3, 2, 8, rgb8(10, 12, 14));
        }

        // Drive faceplate / tape slot in middle-right.
        c.fillRect(72, by + 3, 18, 8, rgb8(16, 18, 22));
        c.fillRect(74, by + 6, 14, 2, rgb8(48, 52, 56));

        // Crisp status LED dots (green, amber, crimson).
        for (int led = 0; led < 5; ++led) {
            const int lx = 95 + led * 4;
            const int ly = by + 5;
            const float r = hash2D(bay * 7 + led, bay, seed + 97u);
            Rgb ledCol = rgb8(16, 22, 18); // off
            if (r > 0.78f) {
                ledCol = rgb8(240, 42, 38); // red fault/alert LED
            } else if (r > 0.46f) {
                ledCol = rgb8(54, 232, 92); // green active LED
            } else if (r > 0.28f) {
                ledCol = rgb8(240, 178, 38); // amber activity LED
            }
            c.fillRect(lx, ly, 2, 3, ledCol);
        }
    }

    // Rack mounting screw holes along side rails.
    for (int y = 9; y < H - 6; y += 8) {
        c.fillRect(3, y, 2, 2, rgb8(14, 16, 18));
        c.fillRect(W - 5, y, 2, 2, rgb8(14, 16, 18));
    }

    return c.toTextureData();
}

TextureData makeSurvivorSuit(const Rgb& fabricDark,
                             const Rgb& fabricLight,
                             const Rgb& stripeColor,
                             const Rgb& stripeAccent,
                             uint32_t seed) {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float weave = tileFbm(u, v, 8, 3, seed);
            const float grime = tileFbm(u, v, 4, 4, seed + 37u);
            const float grain = hash2D(x, y, seed + 79u);
            const float ripstop = (((x % 6) == 0) || ((y % 6) == 0)) ? 0.08f : 0.0f;

            // Industrial insulated hazmat/bunker suit fabric with micro ripstop weave.
            Rgb col = mixRgb(fabricDark, fabricLight, weave * 0.65f + grain * 0.25f + ripstop);

            // Subtle bunker dust & damp wear patches.
            if (grime > 0.62f) {
                col = mixRgb(col, rgb8(22, 24, 22), (grime - 0.62f) * 1.45f);
            }

            // Heavy stitched vertical & horizontal suit seams.
            const bool vSeam = (x == 20 || x == 64 || x == 108);
            const bool hSeam = (y == 30 || y == 88);
            if (vSeam || hSeam) {
                col = scaleRgb(col, 0.42f);
            } else if (x == 21 || x == 65 || x == 109 || y == 31 || y == 89) {
                col = scaleRgb(col, 1.18f);
            }

            // Upper dark tinted helmet-visor / armor-plate reference band (y = 6..24).
            if (y >= 6 && y <= 24 && x >= 14 && x <= W - 15) {
                const float visorGrad = static_cast<float>(y - 6) / 18.0f;
                const float glint = smoothstep01(1.0f - std::abs((u - 0.35f) * 4.0f + (visorGrad - 0.3f) * 1.4f));
                col = mixRgb(rgb8(14, 22, 28), rgb8(48, 66, 78), visorGrad * 0.55f + glint * 0.45f);
                if (y == 6 || y == 24 || x == 14 || x == W - 15) {
                    col = rgb8(32, 36, 40);
                }
            }

            // High-visibility reflective shoulder/chest safety stripe band (y = 38..52).
            if (y >= 38 && y <= 52) {
                const float sheen = 0.78f + 0.22f * std::sin(u * 12.56637f);
                if (y == 38 || y == 39 || y == 51 || y == 52) {
                    col = rgb8(20, 22, 24);
                } else if (y >= 43 && y <= 47) {
                    col = scaleRgb(stripeAccent, sheen);
                } else {
                    col = scaleRgb(stripeColor, 0.85f + 0.15f * grain);
                }
            }

            // Reinforced tactical harness webbing straps (x = 34..42 and x = 86..94).
            if ((x >= 34 && x <= 42) || (x >= 86 && x <= 94)) {
                const bool buckle = (y >= 56 && y <= 66);
                if (buckle) {
                    col = mixRgb(rgb8(76, 82, 86), rgb8(136, 144, 150), grain * 0.5f + 0.3f);
                } else if (y > 26) {
                    const float rib = ((y & 2) != 0) ? 0.82f : 1.0f;
                    col = scaleRgb(rgb8(32, 34, 36), rib);
                }
            }

            // Lower knee/boot reinforcement grime.
            if (y >= 94) {
                col = mixRgb(col, rgb8(26, 28, 28), 0.48f);
            }

            c.set(x, y, col);
        }
    }

    // Chest utility pouch & small clipped radio badge.
    c.fillRect(48, 60, 32, 22, rgb8(30, 34, 34));
    c.drawRectOutline(48, 60, 32, 22, 1, rgb8(88, 96, 94));
    c.fillRect(54, 65, 20, 4, stripeColor);
    c.drawRivet(51, 63, 1);
    c.drawRivet(76, 63, 1);

    return c.toTextureData();
}

TextureData makeMimicRevealed() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 1109u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float tearField = tileFbm(u * 1.5f, v * 0.8f, 6, 3, seed + 41u);
            const float wireWave = std::sin(u * 38.0f + fbm * 9.0f) * std::cos(v * 24.0f - fbm * 6.0f);
            const float grain = hash2D(x, y, seed + 97u);

            // Base corrupted & charred torn hazmat suit remnants.
            Rgb col = mixRgb(rgb8(26, 28, 30), rgb8(64, 66, 60), fbm * 0.7f + grain * 0.3f);

            // Jagged central rupture exposing raw crimson biomechanical wires & necrotic sinew.
            const float centerDist = std::abs(u - 0.5f) * 2.0f + (tearField - 0.5f) * 0.55f;
            if (centerDist < 0.48f) {
                const float cavity = 1.0f - (centerDist / 0.48f);
                col = mixRgb(rgb8(42, 10, 12), rgb8(138, 22, 26), cavity * 0.78f + grain * 0.22f);

                // Exposed glistening crimson & dark-copper biomechanical wire bundles.
                if (wireWave > 0.32f) {
                    col = mixRgb(col, rgb8(232, 34, 38), smoothstep01((wireWave - 0.32f) * 2.5f) * 0.92f);
                } else if (wireWave < -0.45f) {
                    col = mixRgb(col, rgb8(14, 12, 14), 0.75f);
                }
            } else if (centerDist < 0.56f) {
                // Frayed blood-soaked fabric tear lip.
                col = mixRgb(rgb8(96, 18, 18), rgb8(152, 42, 34), grain * 0.6f + 0.2f);
            }

            // Distorted bone-white cracked mask / faceplate fragments across upper band.
            if (y >= 10 && y <= 40) {
                const float maskShape = std::abs(u - 0.5f) * 2.2f + std::abs((v - 0.20f) * 4.2f);
                if (maskShape < 0.78f) {
                    const float crack = std::abs(tileFbm(u * 2.0f, v * 2.0f, 8, 3, seed + 163u) - 0.5f);
                    Rgb bone = mixRgb(rgb8(176, 170, 158), rgb8(226, 220, 206), fbm * 0.7f + grain * 0.3f);
                    if (crack < 0.025f) {
                        bone = rgb8(24, 10, 12);
                    }
                    col = mixRgb(col, bone, 0.85f);
                }
            }

            // Splatters & dark crimson corrosion.
            if (tearField > 0.68f) {
                col = mixRgb(col, rgb8(116, 18, 20), (tearField - 0.68f) * 2.4f);
            }

            c.set(x, y, col);
        }
    }

    // Hollow sunken asymmetric eye slits & jagged crimson split-jaw scar on bone mask.
    c.fillRect(42, 18, 14, 6, rgb8(12, 6, 8));
    c.fillRect(46, 20, 6, 2, rgb8(255, 42, 36));
    c.fillRect(72, 17, 15, 7, rgb8(12, 6, 8));
    c.fillRect(77, 19, 6, 3, rgb8(255, 42, 36));
    c.fillRect(48, 30, 32, 8, rgb8(16, 4, 6));
    c.fillRect(52, 33, 24, 3, rgb8(215, 28, 32));

    return c.toTextureData();
}

TextureData makeDualConsolePanel() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 1151u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 29u);

            // Heavy brushed gunmetal industrial terminal casing.
            Rgb col = mixRgb(rgb8(34, 40, 44), rgb8(72, 78, 82), fbm * 0.70f + grain * 0.30f);

            // Outer steel frame border.
            if (x < 6 || x >= W - 6 || y < 6 || y >= H - 6) {
                col = scaleRgb(col, 0.62f);
            } else if (x == 6 || x == W - 7 || y == 6 || y == H - 7) {
                col = scaleRgb(col, 1.30f);
            }

            // Bottom amber/black caution trim bar (y = 108..119).
            if (x >= 8 && x < W - 8 && y >= 108 && y <= 119) {
                const int stripe = ((x + y) / 8) & 1;
                col = (stripe == 0) ? scaleRgb(rgb8(224, 166, 34), 0.82f + 0.20f * fbm) : rgb8(20, 22, 24);
            }

            c.set(x, y, col);
        }
    }

    // Top status indicator strip recess (y = 10..22).
    c.fillRect(14, 10, 100, 12, rgb8(14, 18, 20));
    c.drawRectOutline(14, 10, 100, 12, 1, rgb8(96, 104, 108));
    for (int i = 0; i < 8; ++i) {
        const Rgb seg = (i < 4) ? rgb8(228, 166, 36) : rgb8(48, 212, 198);
        c.fillRect(18 + i * 12, 13, 8, 6, seg);
    }

    // Left recessed biometric hand-scanner pad (x = 14..70, y = 28..96).
    c.fillRect(14, 28, 56, 68, rgb8(12, 24, 28));
    c.drawRectOutline(14, 28, 56, 68, 2, rgb8(82, 94, 98));
    // Subtle cyan biometric scan grid lines.
    for (int gy = 34; gy < 92; gy += 6) {
        c.fillRect(17, gy, 50, 1, rgb8(24, 78, 86), 0.75f);
    }
    for (int gx = 20; gx < 66; gx += 8) {
        c.fillRect(gx, 31, 1, 62, rgb8(24, 78, 86), 0.65f);
    }
    // Stylized glowing biometric palm silhouette on scanner glass.
    c.fillRect(30, 56, 24, 24, rgb8(48, 214, 222), 0.72f); // palm
    c.fillRect(28, 42, 4, 14, rgb8(64, 232, 238), 0.78f);  // finger 1
    c.fillRect(35, 36, 4, 20, rgb8(64, 232, 238), 0.78f);  // finger 2
    c.fillRect(42, 35, 4, 21, rgb8(64, 232, 238), 0.78f);  // finger 3
    c.fillRect(49, 40, 4, 16, rgb8(64, 232, 238), 0.78f);  // finger 4
    c.fillRect(55, 58, 5, 13, rgb8(64, 232, 238), 0.78f);  // thumb
    // Bright horizontal scanner laser sweep line.
    c.fillRect(16, 62, 52, 2, rgb8(164, 255, 255), 0.92f);

    // Right tactical keypad + "SYNC" readout panel (x = 76..114, y = 28..96).
    c.fillRect(76, 28, 38, 24, rgb8(14, 20, 18));
    c.drawRectOutline(76, 28, 38, 24, 1, rgb8(88, 96, 98));
    c.fillRect(80, 33, 30, 4, rgb8(56, 236, 128));
    c.fillRect(80, 41, 20, 3, rgb8(232, 174, 38));
    c.fillRect(80, 46, 26, 2, rgb8(84, 168, 174));

    // 3x4 industrial keypad buttons.
    for (int row = 0; row < 4; ++row) {
        for (int colIdx = 0; colIdx < 3; ++colIdx) {
            const int bx = 79 + colIdx * 11;
            const int by = 57 + row * 9;
            const Rgb btnCol = (row == 3 && colIdx == 2)
                ? rgb8(220, 62, 46)
                : ((row == 3 && colIdx == 0) ? rgb8(52, 186, 96) : rgb8(74, 82, 86));
            c.fillRect(bx, by, 8, 6, btnCol);
            c.drawRectOutline(bx, by, 8, 6, 1, rgb8(22, 24, 26));
        }
    }

    // Mounting bolts in all four corners.
    c.drawRivet(4, 4, 1);
    c.drawRivet(W - 5, 4, 1);
    c.drawRivet(4, H - 5, 1);
    c.drawRivet(W - 5, H - 5, 1);

    return c.toTextureData();
}

TextureData makeVaultDoorMetal() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 1193u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float brush = tileValueNoise(u * 24.0f, v * 4.0f, 24, 4, seed + 53u);
            const float grain = hash2D(x, y, seed + 17u);

            // Thick dark reinforced bunker vault alloy steel.
            Rgb col = mixRgb(rgb8(36, 42, 48), rgb8(86, 94, 100), fbm * 0.58f + brush * 0.24f + grain * 0.18f);

            // Massive armored perimeter flange.
            if (x < 9 || x >= W - 9 || y < 9 || y >= H - 9) {
                col = scaleRgb(col, 0.62f);
            } else if (x == 9 || x == W - 10 || y == 9 || y == H - 10) {
                col = scaleRgb(col, 1.36f);
            }

            // Bold amber/black diagonal vault hazard stripes (top y=10..20 and bottom y=106..118).
            if ((x >= 10 && x < W - 10) && ((y >= 10 && y <= 20) || (y >= 106 && y <= 118))) {
                const int stripe = ((x + y) / 9) & 1;
                const Rgb amber = scaleRgb(rgb8(236, 162, 26), 0.80f + 0.26f * fbm);
                col = (stripe == 0) ? amber : rgb8(18, 20, 22);
                if (y == 10 || y == 20 || y == 106 || y == 118) {
                    col = rgb8(14, 16, 18);
                }
            }

            // Recessed armored inner bulkhead coffer (x=18..110, y=26..100).
            if (x >= 18 && x <= W - 19 && y >= 26 && y <= 100) {
                col = scaleRgb(col, 0.82f);
                if (x == 18 || y == 26) {
                    col = scaleRgb(col, 0.50f);
                } else if (x == W - 19 || y == 100) {
                    col = scaleRgb(col, 1.42f);
                }
            }

            // Twin heavy horizontal steel locking bolts spanning across the vault face!
            const bool upperBolt = (y >= 42 && y <= 52 && x >= 10 && x < W - 10);
            const bool lowerBolt = (y >= 76 && y <= 86 && x >= 10 && x < W - 10);
            if (upperBolt || lowerBolt) {
                const int relY = upperBolt ? (y - 42) : (y - 76);
                const float cyl = 1.0f - std::abs((static_cast<float>(relY) - 5.0f) / 5.5f);
                col = mixRgb(rgb8(42, 46, 52), rgb8(152, 160, 168), cyl * 0.78f + grain * 0.16f);
                if (relY == 0 || relY == 10) {
                    col = rgb8(14, 16, 18);
                }
            }

            // Oil streaks & rust grime near bottom threshold.
            if (y > 96) {
                const float rust = smoothstep01((fbm - 0.44f) * 2.5f);
                col = mixRgb(col, rgb8(92, 46, 24), rust * 0.45f);
            }

            c.set(x, y, col);
        }
    }

    // Central armored dual-lock gear housing + "VAULT" stencil plaque.
    c.fillRect(36, 54, 56, 20, rgb8(22, 26, 30));
    c.drawRectOutline(36, 54, 56, 20, 2, rgb8(116, 124, 130));
    drawPixelTextCentered(c, 64, 2, "VAULT", rgb8(242, 182, 52), true);

    // Heavy lock bolt clamps along left & right edges.
    for (int by : {40, 74}) {
        c.fillRect(10, by, 14, 14, rgb8(48, 54, 60));
        c.drawRectOutline(10, by, 14, 14, 1, rgb8(118, 126, 132));
        c.fillRect(W - 24, by, 14, 14, rgb8(48, 54, 60));
        c.drawRectOutline(W - 24, by, 14, 14, 1, rgb8(118, 126, 132));
    }

    // Perimeter heavy vault rivets.
    for (int ry : {14, 34, 64, 94, 114}) {
        c.drawRivet(4, ry, 2);
        c.drawRivet(W - 5, ry, 2);
    }

    return c.toTextureData();
}

// ============================================================================
// Environmental Lore Wall Graffiti (Alpha-Cutout) & Micro-Clue / Easter-Egg Textures
// ============================================================================

TextureData makeGraffitiDontAnswer() {
    constexpr int W = 128;
    constexpr int H = 64;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1409u;

    const Rgb paint = rgb8(178, 34, 28);
    const Rgb edge = rgb8(96, 16, 14);
    drawGraffitiTextCentered(c, 16, 2, "NICHT", paint, edge, seed + 1u, 2, 0.25f, 0.08f, true);
    drawGraffitiTextCentered(c, 37, 2, "ANTWORTEN", paint, edge, seed + 19u, 2, -0.15f, 0.08f, true);

    // Three jagged vertical crimson paint drips descending from letters
    const std::array<std::array<int, 3>, 3> drips = {{{38, 22, 13}, {74, 43, 14}, {101, 43, 16}}};
    for (const auto& d : drips) {
        for (int dy = 0; dy < d[2]; ++dy) {
            const int px = d[0] + ((dy > 6 && (dy % 4 == 0)) ? 1 : 0);
            const int py = d[1] + dy;
            const Rgb col = (dy > d[2] - 4) ? edge : paint;
            c.paintCutout(px, py, col);
            if (dy < d[2] / 2) {
                c.paintCutout(px + 1, py, edge);
            }
        }
    }

    // Rough frantic smeared crimson underline beneath ANTWORTEN
    c.drawLineCutout(14, 51, 112, 49, 1, paint, seed + 73u, 0.14f, true);
    return c.toTextureData();
}

TextureData makeGraffitiTallyMarks() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1427u;

    const Rgb chalk = rgb8(207, 212, 204);
    const Rgb chalkDim = rgb8(146, 152, 146);

    // Upper half: 4 five-bar tally groups (||||/) + 3 unfinished gouges (|||) = 23 tallies
    for (int g = 0; g < 4; ++g) {
        const int gx = 10 + (g % 2) * 58;
        const int gy = 14 + (g / 2) * 30;
        for (int b = 0; b < 4; ++b) {
            const int x = gx + b * 10;
            const int jit = static_cast<int>(std::lround((hash2D(g, b, seed) - 0.5f) * 3.0f));
            c.drawLineCutout(x + jit, gy, x - jit, gy + 21, 1, chalk, seed + static_cast<uint32_t>(g * 17 + b), 0.10f, true);
        }
        // Diagonal 5th slash across the four bars
        c.drawLineCutout(gx - 4, gy + 18, gx + 36, gy + 3, 1, chalk, seed + static_cast<uint32_t>(g * 31 + 9), 0.08f, true);
    }
    // 3 unfinished vertical scratches beside/below
    for (int b = 0; b < 3; ++b) {
        const int x = 48 + b * 12;
        c.drawLineCutout(x, 72, x + ((b == 1) ? 2 : -1), 87, 1, chalk, seed + static_cast<uint32_t>(200 + b), 0.10f, true);
    }

    // Lower half: crooked scratched "WIEDER DA"
    drawGraffitiTextCentered(c, 106, 2, "WIEDER DA", chalk, chalkDim, seed + 311u, 2, 0.25f, 0.10f, true);
    return c.toTextureData();
}

TextureData makeGraffitiNotHisVoice() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1451u;

    // Dried rust-red hand/palm smear behind upper text
    for (int y = 14; y < 84; ++y) {
        for (int x = 18; x < 110; ++x) {
            const float dx = (static_cast<float>(x) - 62.0f) / 36.0f;
            const float dy = (static_cast<float>(y) - 48.0f) / 28.0f;
            const float d = std::sqrt(dx * dx + dy * dy);
            const float n = tileFbm(static_cast<float>(x) / 128.0f, static_cast<float>(y) / 128.0f, 6, 3, seed);
            if (d + (n - 0.5f) * 0.72f < 0.74f && hash2D(x, y, seed + 13u) > 0.36f) {
                c.paintCutout(x, y, mixRgb(rgb8(86, 22, 18), rgb8(136, 34, 28), n));
            }
        }
    }

    // Stacked 3-line panicked chalk-white scrawl
    const Rgb chalk = rgb8(216, 218, 210);
    const Rgb chalkEdge = rgb8(152, 156, 150);
    drawGraffitiTextCentered(c, 22, 2, "NICHT", chalk, chalkEdge, seed + 29u, 2, -0.35f, 0.08f, true);
    drawGraffitiTextCentered(c, 46, 2, "SEINE", chalk, chalkEdge, seed + 47u, 2, 0.30f, 0.08f, true);
    drawGraffitiTextCentered(c, 70, 2, "STIMME", chalk, chalkEdge, seed + 71u, 2, -0.25f, 0.08f, true);

    // Jagged broken zigzag radio wave crossed out with crimson X
    const Rgb waveCol = rgb8(168, 34, 30);
    int prevX = 14;
    int prevY = 104;
    for (int i = 1; i <= 14; ++i) {
        const int nx = 14 + i * 7;
        const int amp = (i == 7 || i == 8) ? 2 : 9;
        const int ny = 104 + ((i & 1) ? -amp : amp);
        c.drawLineCutout(prevX, prevY, nx, ny, 1, waveCol, seed + static_cast<uint32_t>(100 + i), 0.06f, true);
        prevX = nx;
        prevY = ny;
    }
    c.drawLineCutout(50, 90, 78, 118, 2, rgb8(196, 32, 28), seed + 211u, 0.06f, true);
    c.drawLineCutout(78, 90, 50, 118, 2, rgb8(196, 32, 28), seed + 223u, 0.06f, true);

    return c.toTextureData();
}

TextureData makeGraffitiNoExit() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1481u;

    // Faded official yellow-amber industrial stencil "EXIT ->" in center
    const Rgb stencil = rgb8(184, 141, 42);
    const Rgb stencilDim = rgb8(122, 92, 26);
    drawGraffitiTextCentered(c, 54, 2, "EXIT", stencil, stencilDim, seed + 5u, 0, 0.0f, 0.16f, false);
    // Block right-pointing stencil arrow below EXIT
    c.fillRectCutout(28, 69, 54, 7, stencil);
    for (int row = 0; row < 15; ++row) {
        const int span = 15 - std::abs(row - 7) * 2;
        if (span > 0) {
            c.fillRectCutout(80, 65 + row, span, 1, stencil);
        }
    }
    // Erode stencil slightly for weathered industrial age
    for (int y = 44; y < 84; ++y) {
        for (int x = 22; x < 104; ++x) {
            if (c.getAlpha(x, y) > 0.5f && hash2D(x, y, seed + 41u) < 0.15f) {
                c.setRgba(x, y, rgb8(28, 30, 30), 0.0f);
            }
        }
    }

    // Violent thick crimson X slashing across the official stencil
    const Rgb crimson = rgb8(186, 30, 26);
    const Rgb darkRed = rgb8(102, 16, 14);
    c.drawLineCutout(18, 40, 108, 86, 2, crimson, seed + 83u, 0.08f, true);
    c.drawLineCutout(108, 40, 18, 86, 2, crimson, seed + 97u, 0.08f, true);

    // Crooked crimson scrawl KEIN above and AUSGANG below
    drawGraffitiTextCentered(c, 19, 2, "KEIN", crimson, darkRed, seed + 131u, 2, -0.30f, 0.08f, true);
    drawGraffitiTextCentered(c, 106, 2, "AUSGANG", crimson, darkRed, seed + 157u, 2, 0.25f, 0.08f, true);
    return c.toTextureData();
}

TextureData makeGraffitiTwoSignatures() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1511u;

    const Rgb pale = rgb8(198, 200, 192);
    const Rgb paleDim = rgb8(132, 136, 130);
    const Rgb red = rgb8(188, 34, 30);
    const Rgb redDark = rgb8(108, 18, 16);

    // Top row: two neat pale stencil boxes [I] [I] + crude jittered red third [?]
    auto drawBoxMark = [&](int bx, int by, const Rgb& col, bool isQuestion) {
        c.drawLineCutout(bx, by, bx + 22, by, 1, col, seed + static_cast<uint32_t>(bx), 0.08f, true);
        c.drawLineCutout(bx, by + 22, bx + 22, by + 22, 1, col, seed + static_cast<uint32_t>(bx + 1), 0.08f, true);
        c.drawLineCutout(bx, by, bx, by + 22, 1, col, seed + static_cast<uint32_t>(bx + 2), 0.08f, true);
        c.drawLineCutout(bx + 22, by, bx + 22, by + 22, 1, col, seed + static_cast<uint32_t>(bx + 3), 0.08f, true);
        if (!isQuestion) {
            c.drawLineCutout(bx + 11, by + 5, bx + 11, by + 17, 1, col, seed + static_cast<uint32_t>(bx + 4), 0.05f, true);
        } else {
            const auto q = getGlyph5x7Codepoint('?');
            for (int r = 0; r < 7; ++r) {
                for (int colIdx = 0; colIdx < 5; ++colIdx) {
                    if ((q[static_cast<std::size_t>(r)] & (1u << (4 - colIdx))) != 0u) {
                        c.fillRectCutout(bx + 6 + colIdx * 2, by + 4 + r * 2, 2, 2, col);
                    }
                }
            }
        }
    };
    drawBoxMark(16, 14, pale, false);
    drawBoxMark(52, 14, pale, false);
    drawBoxMark(88, 16, red, true);

    // Middle: "2 REIN", Bottom: "3 RAUS?"
    drawGraffitiTextCentered(c, 64, 2, "2 REIN", pale, paleDim, seed + 61u, 1, -0.15f, 0.08f, true);
    drawGraffitiTextCentered(c, 98, 2, "3 RAUS?", red, redDark, seed + 89u, 2, 0.30f, 0.08f, true);
    return c.toTextureData();
}

TextureData makeGraffitiCountSteps() {
    constexpr int W = 128;
    constexpr int H = 64;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1543u;

    const Rgb ash = rgb8(198, 198, 188);
    const Rgb ashDim = rgb8(136, 138, 132);

    // Sloping slightly right-downward: "ZÄHL DIE" / "SCHRITTE"
    drawGraffitiTextCentered(c, 16, 2, "Z\xC3\x84HL DIE", ash, ashDim, seed + 3u, 1, 0.55f, 0.11f, true);
    drawGraffitiTextCentered(c, 37, 2, "SCHRITTE", ash, ashDim, seed + 27u, 1, 0.45f, 0.11f, true);

    // Bottom-right motif: three curved acoustic click arcs ))) + crooked arrow
    for (int arc = 0; arc < 3; ++arc) {
        const float radius = 5.0f + static_cast<float>(arc) * 4.5f;
        for (int a = -45; a <= 45; a += 9) {
            const float rad = static_cast<float>(a) * 0.0174533f;
            const int px = 98 + static_cast<int>(std::lround(std::cos(rad) * radius));
            const int py = 54 + static_cast<int>(std::lround(std::sin(rad) * radius));
            c.paintCutout(px, py, ash);
            c.paintCutout(px + 1, py + 1, rgb8(28, 32, 30));
        }
    }
    c.drawLineCutout(18, 55, 44, 57, 1, ashDim, seed + 91u, 0.12f, true);
    c.drawLineCutout(38, 53, 44, 57, 1, ashDim, seed + 92u, 0.08f, true);
    c.drawLineCutout(38, 60, 44, 57, 1, ashDim, seed + 93u, 0.08f, true);

    return c.toTextureData();
}

TextureData makeLoreBrokenTerminal() {
    constexpr int W = 128;
    constexpr int H = 128;
    Canvas c(W, H);
    constexpr uint32_t seed = 1601u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float grain = hash2D(x, y, seed + 17u);

            // Dark steel CRT monitor bezel
            Rgb col = mixRgb(rgb8(30, 34, 36), rgb8(64, 68, 70), fbm * 0.65f + grain * 0.35f);
            if (x < 6 || x >= W - 6 || y < 6 || y >= H - 6) {
                col = scaleRgb(col, 0.62f);
            } else if (x == 11 || x == W - 12 || y == 11 || y == 96) {
                col = scaleRgb(col, 1.35f);
            }

            // Recessed cracked CRT phosphor display (x=12..115, y=12..95)
            if (x >= 12 && x <= 115 && y >= 12 && y <= 95) {
                const float scan = ((y & 1) == 0) ? 1.0f : 0.72f;
                const float glitchBand = (y >= 46 && y <= 53) ? 1.45f : 1.0f;
                const float staticNoise = hash2D(x / 2, y, seed + 71u);
                const Rgb phosphorDark = rgb8(10, 26, 22);
                const Rgb phosphorLit = (y >= 46 && y <= 53) ? rgb8(196, 148, 36) : rgb8(48, 178, 132);
                col = mixRgb(phosphorDark, phosphorLit, (0.14f + 0.34f * staticNoise * glitchBand) * scan);
            }
            c.set(x, y, col);
        }
    }

    // Crisp CRT glitch log text lines inside screen
    drawPixelTextCentered(c, 28, 2, "ERR 04", rgb8(236, 172, 48), true);
    drawPixelTextCentered(c, 50, 1, "SEKTOR 0 // LOG", rgb8(138, 246, 198), false);
    // Tiny simulated readout bars
    for (int row = 0; row < 3; ++row) {
        const int ry = 64 + row * 8;
        c.fillRect(20, ry, 46 + (row * 13) % 38, 3, rgb8(64, 206, 148), 0.75f);
    }

    // Diagonal glass impact fracture crack across CRT face
    for (int step = 0; step < 68; ++step) {
        const int cx = 22 + step;
        const int cy = 18 + static_cast<int>(step * 0.92f) + ((step / 7) % 2) * 2;
        c.set(cx, cy, rgb8(186, 224, 212));
        c.set(cx + 1, cy, rgb8(12, 16, 16));
        if (step > 20 && step < 48) {
            c.set(cx - (step - 20) / 2, cy + (step - 20) / 3, rgb8(152, 194, 184));
        }
    }

    // Lower bezel vent slits & glowing amber fault LED
    for (int vx = 16; vx < 76; vx += 6) {
        c.fillRect(vx, 104, 3, 14, rgb8(12, 14, 16));
    }
    c.fillRect(92, 106, 14, 7, rgb8(232, 148, 32));
    c.drawRectOutline(92, 106, 14, 7, 1, rgb8(22, 24, 26));
    c.drawRivet(4, 4, 1);
    c.drawRivet(W - 5, 4, 1);
    c.drawRivet(4, H - 5, 1);
    c.drawRivet(W - 5, H - 5, 1);

    return c.toTextureData();
}

TextureData makeLoreCassetteTape() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 1637u;

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float grain = hash2D(x, y, seed);
            Rgb col = mixRgb(rgb8(26, 28, 30), rgb8(50, 54, 58), grain * 0.55f);
            if (x < 3 || x >= W - 3 || y < 3 || y >= H - 3) {
                col = scaleRgb(col, 0.65f);
            } else if (x == 3 || y == 3) {
                col = scaleRgb(col, 1.35f);
            }
            c.set(x, y, col);
        }
    }

    // Aged pale cream paper label across upper cassette shell
    c.fillRect(6, 7, 52, 20, rgb8(204, 198, 174));
    c.fillRect(6, 7, 52, 4, rgb8(152, 46, 36));
    c.drawRectOutline(6, 7, 52, 20, 1, rgb8(68, 64, 56));
    drawPixelTextCentered(c, 19, 1, "CAM-04", rgb8(32, 30, 28), false);

    // Central transparent tape window + twin white notched spools + dark magnetic tape
    c.fillRect(10, 31, 44, 18, rgb8(16, 18, 20));
    c.drawRectOutline(10, 31, 44, 18, 1, rgb8(82, 86, 90));
    c.fillRect(20, 36, 24, 8, rgb8(48, 32, 22)); // dark brown tape ribbon bridge
    for (int sx : {20, 44}) {
        for (int dy = -5; dy <= 5; ++dy) {
            for (int dx = -5; dx <= 5; ++dx) {
                const int d2 = dx * dx + dy * dy;
                if (d2 <= 25 && d2 >= 6) {
                    c.set(sx + dx, 40 + dy, rgb8(212, 214, 206));
                }
            }
        }
    }

    // Bottom trapezoidal transport ridge & tiny corner screws
    c.fillRect(14, 53, 36, 7, rgb8(36, 40, 44));
    c.drawRivet(5, 5, 1);
    c.drawRivet(58, 5, 1);
    c.drawRivet(5, 58, 1);
    c.drawRivet(58, 58, 1);

    return c.toTextureData();
}

TextureData makeLoreIdBadge() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 1667u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float grime = tileFbm(u, v, 6, 3, seed);
            const float grain = hash2D(x, y, seed + 19u);
            // Yellowed laminated PVC security card
            Rgb col = mixRgb(rgb8(178, 174, 158), rgb8(224, 220, 204), grime * 0.65f + grain * 0.35f);
            if (x < 3 || x >= W - 3 || y < 3 || y >= H - 3) {
                col = rgb8(64, 68, 70);
            }
            // Dried rust/oil corner stain on bottom-right
            const float dx = static_cast<float>(x - 54) / 18.0f;
            const float dy = static_cast<float>(y - 52) / 18.0f;
            const float stain = 1.0f - std::sqrt(dx * dx + dy * dy);
            if (stain > 0.0f) {
                col = mixRgb(col, rgb8(92, 42, 22), std::clamp(stain * 0.85f, 0.0f, 0.85f));
            }
            c.set(x, y, col);
        }
    }

    // Top lanyard slot + cyan/amber header stripe
    c.fillRect(24, 4, 16, 3, rgb8(18, 22, 24));
    c.fillRect(4, 10, 56, 9, rgb8(42, 134, 146));
    drawPixelTextCentered(c, 14, 1, "BKR-0", rgb8(236, 244, 242), false);

    // Left dark operative portrait box with frantic diagonal scratch marks over the face
    c.fillRect(7, 23, 22, 24, rgb8(32, 38, 42));
    c.drawRectOutline(7, 23, 22, 24, 1, rgb8(82, 86, 88));
    c.fillRect(14, 27, 8, 8, rgb8(96, 102, 106));   // blurred head silhouette
    c.fillRect(11, 36, 14, 9, rgb8(68, 76, 80));    // shoulders
    for (int s = 0; s < 16; ++s) {
        c.set(9 + s, 25 + s, rgb8(216, 214, 202));
        c.set(25 - s, 26 + s, rgb8(204, 200, 188));
    }

    // Right printed text bars
    c.fillRect(33, 25, 22, 3, rgb8(38, 42, 44));
    c.fillRect(33, 31, 18, 2, rgb8(72, 76, 78));
    c.fillRect(33, 36, 24, 2, rgb8(72, 76, 78));
    c.fillRect(33, 41, 14, 3, rgb8(178, 42, 34));

    // Bottom security barcode
    for (int bx = 8; bx < 56; bx += 3) {
        const int bw = ((bx * 7) % 3 == 0) ? 2 : 1;
        c.fillRect(bx, 51, bw, 8, rgb8(24, 26, 28));
    }

    return c.toTextureData();
}

TextureData makeLoreLockerScratch() {
    constexpr int W = 128;
    constexpr int H = 64;
    Canvas c(W, H, rgb8(28, 30, 30), 0.0f);
    constexpr uint32_t seed = 1699u;

    const Rgb gouge = rgb8(214, 220, 212);
    const Rgb midGouge = rgb8(158, 166, 160);

    // Clustered frantic diagonal metal/concrete scratch grooves
    for (int k = 0; k < 14; ++k) {
        const int x0 = 10 + static_cast<int>(hash2D(k, 1, seed) * 76.0f);
        const int y0 = 8 + static_cast<int>(hash2D(k, 2, seed) * 28.0f);
        const int dx = 18 + static_cast<int>(hash2D(k, 3, seed) * 26.0f);
        const int dy = 10 + static_cast<int>(hash2D(k, 4, seed) * 22.0f);
        const Rgb col = (k % 3 == 0) ? midGouge : gouge;
        c.drawLineCutout(x0, y0, x0 + dx, y0 + dy, 0, col, seed + static_cast<uint32_t>(k * 13), 0.12f, true);
    }
    // Four deep parallel frantic claw/fingernail drags
    for (int g = 0; g < 4; ++g) {
        c.drawLineCutout(16 + g * 6, 12, 54 + g * 5, 52, 1, gouge, seed + static_cast<uint32_t>(300 + g), 0.08f, true);
    }
    // Tiny crooked scratched "04" in upper-right
    drawGraffitiTextCentered(c, 22, 2, "   04", gouge, midGouge, seed + 401u, 1, 0.20f, 0.14f, true);

    return c.toTextureData();
}

TextureData makeLoreCrackedVisor() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H);
    constexpr uint32_t seed = 1723u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float grain = hash2D(x, y, seed);
            const float sheen = smoothstep01(1.0f - std::abs((u - 0.34f) * 2.6f + (v - 0.30f) * 1.4f));
            Rgb col = mixRgb(rgb8(16, 24, 30), rgb8(72, 98, 114), sheen * 0.72f + grain * 0.18f);
            if (x < 3 || x >= W - 3 || y < 3 || y >= H - 3) {
                col = rgb8(32, 36, 40);
            }
            // Dried dark crimson smear on lower-right visor edge
            const float dx = static_cast<float>(x - 48) / 14.0f;
            const float dy = static_cast<float>(y - 46) / 12.0f;
            const float smear = 1.0f - std::sqrt(dx * dx + dy * dy);
            if (smear > 0.0f) {
                col = mixRgb(col, rgb8(122, 22, 22), std::clamp(smear * 0.78f, 0.0f, 0.78f));
            }
            c.set(x, y, col);
        }
    }

    // Crisp spiderweb impact fracture cracks radiating from (22, 26)
    const int ix = 22;
    const int iy = 26;
    const std::array<std::array<int, 2>, 8> rays = {{
        {4, 10}, {58, 8}, {60, 32}, {50, 58}, {18, 60}, {4, 46}, {36, 4}, {38, 44}
    }};
    for (std::size_t r = 0; r < rays.size(); ++r) {
        const int x1 = rays[r][0];
        const int y1 = rays[r][1];
        const int steps = std::max(1, std::max(std::abs(x1 - ix), std::abs(y1 - iy)));
        for (int s = 0; s <= steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            const int px = static_cast<int>(std::lround(static_cast<float>(ix) + static_cast<float>(x1 - ix) * t));
            const int py = static_cast<int>(std::lround(static_cast<float>(iy) + static_cast<float>(y1 - iy) * t));
            c.set(px, py, rgb8(196, 218, 226));
            c.set(px + 1, py + 1, rgb8(10, 14, 18));
        }
    }
    // Concentric shock ring around impact crater
    for (int a = 0; a < 360; a += 6) {
        const float rad = static_cast<float>(a) * 0.0174533f;
        const int px = ix + static_cast<int>(std::lround(std::cos(rad) * 10.0f));
        const int py = iy + static_cast<int>(std::lround(std::sin(rad) * 8.0f));
        c.set(px, py, rgb8(176, 202, 212));
    }

    return c.toTextureData();
}

TextureData makeLoreOilRustStain() {
    constexpr int W = 64;
    constexpr int H = 64;
    Canvas c(W, H, rgb8(34, 36, 36), 0.0f);
    constexpr uint32_t seed = 1759u;

    for (int y = 0; y < H; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(H);
        for (int x = 0; x < W; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(W);
            const float fbm = tileFbm(u, v, 4, 4, seed);
            const float streak = tileValueNoise(u * 10.0f, v * 2.5f, 10, 3, seed + 37u);
            const float grain = hash2D(x, y, seed + 83u);

            // Elongated organic pool + drag streaks extending from top (v=0, wall side) downward
            const float dx = (u - 0.50f) * 2.15f;
            const float dy = (v - 0.44f) * 1.95f;
            const float radial = std::sqrt(dx * dx + dy * dy);
            const float dragReach = (v > 0.45f) ? ((streak - 0.48f) * 0.55f) : 0.0f;
            const float field = radial - (fbm - 0.45f) * 0.65f - dragReach;

            if (field < 0.78f) {
                Rgb col;
                if (field < 0.42f) {
                    // Viscous black-brown bio-oil core with faint wet specular flecks
                    col = mixRgb(rgb8(16, 12, 12), rgb8(42, 32, 28), grain * 0.65f);
                    if (grain > 0.90f) {
                        col = rgb8(108, 102, 94);
                    }
                } else {
                    // Oxidized rust halo bleeding outward into concrete
                    const float t = std::clamp((field - 0.42f) / 0.36f, 0.0f, 1.0f);
                    col = mixRgb(rgb8(62, 28, 16), rgb8(124, 58, 28), t * 0.75f + grain * 0.25f);
                }
                c.paintCutout(x, y, col);
            }
        }
    }

    return c.toTextureData();
}

} // namespace

TextureData generateTexture(TextureId id) {
    switch (id) {
        case TextureId::WallSectorA:    return makeSectorWall(rgb8(54, 152, 168), 101u);  // Muted Cyan
        case TextureId::WallSectorB:    return makeSectorWall(rgb8(198, 138, 38), 113u);  // Warning Amber
        case TextureId::WallSectorC:    return makeSectorWall(rgb8(168, 56, 46), 127u);   // Rust Red
        case TextureId::WallSectorD:    return makeSectorWall(rgb8(92, 154, 58), 139u);   // Toxic Olive/Green
        case TextureId::FloorConcrete:  return makeFloorConcrete();
        case TextureId::FloorGrate:     return makeFloorGrate();
        case TextureId::CeilingPanel:   return makeCeilingPanel();
        case TextureId::DoorMetal:      return makeDoorMetal();
        case TextureId::ExitGateLocked: return makeExitGate(false);
        case TextureId::ExitGateOpen:   return makeExitGate(true);
        case TextureId::LockerFront:    return makeLockerFront();
        case TextureId::LockerSide:     return makeLockerSide();
        case TextureId::SignSectorA:
            return makeWallSign("SEC-A", "SECTOR 01", rgb8(54, 152, 168), rgb8(186, 240, 248), 751u);
        case TextureId::SignSectorB:
            return makeWallSign("SEC-B", "SECTOR 02", rgb8(198, 138, 38), rgb8(250, 224, 148), 757u);
        case TextureId::SignSectorC:
            return makeWallSign("SEC-C", "SECTOR 03", rgb8(168, 56, 46), rgb8(248, 184, 174), 761u);
        case TextureId::SignSectorD:
            return makeWallSign("SEC-D", "SECTOR 04", rgb8(92, 154, 58), rgb8(198, 242, 172), 769u);
        case TextureId::SignExit:
            return makeWallSign("EXIT", "AIRLOCK", rgb8(48, 208, 96), rgb8(152, 255, 176), 773u);
        case TextureId::CoreCrystal:    return makeCoreCrystal();
        case TextureId::BatteryPack:    return makeBatteryPack();
        case TextureId::Glowstick:      return makeGlowstick();
        case TextureId::SentinelBody:   return makeSentinelBody();
        case TextureId::ListenerBody:   return makeListenerBody();
        case TextureId::PipeRust:           return makePipeRust();
        case TextureId::ServerRack:         return makeServerRack();
        case TextureId::SurvivorSuitHost:
            return makeSurvivorSuit(rgb8(42, 54, 48), rgb8(76, 92, 82),
                                    rgb8(36, 198, 152), rgb8(96, 248, 224), 1061u);
        case TextureId::SurvivorSuitClient:
            return makeSurvivorSuit(rgb8(42, 46, 52), rgb8(78, 82, 88),
                                    rgb8(226, 132, 30), rgb8(252, 196, 72), 1087u);
        case TextureId::MimicRevealed:      return makeMimicRevealed();
        case TextureId::DualConsolePanel:     return makeDualConsolePanel();
        case TextureId::VaultDoorMetal:       return makeVaultDoorMetal();
        case TextureId::GraffitiDontAnswer:   return makeGraffitiDontAnswer();
        case TextureId::GraffitiTallyMarks:   return makeGraffitiTallyMarks();
        case TextureId::GraffitiNotHisVoice:  return makeGraffitiNotHisVoice();
        case TextureId::GraffitiNoExit:       return makeGraffitiNoExit();
        case TextureId::GraffitiTwoSignatures: return makeGraffitiTwoSignatures();
        case TextureId::GraffitiCountSteps:   return makeGraffitiCountSteps();
        case TextureId::LoreBrokenTerminal:   return makeLoreBrokenTerminal();
        case TextureId::LoreCassetteTape:     return makeLoreCassetteTape();
        case TextureId::LoreIdBadge:          return makeLoreIdBadge();
        case TextureId::LoreLockerScratch:    return makeLoreLockerScratch();
        case TextureId::LoreCrackedVisor:     return makeLoreCrackedVisor();
        case TextureId::LoreOilRustStain:     return makeLoreOilRustStain();
        case TextureId::Count:
        default:
            return makeFloorConcrete();
    }
}

const char* textureIdName(TextureId id) {
    switch (id) {
        case TextureId::WallSectorA:        return "WallSectorA";
        case TextureId::WallSectorB:        return "WallSectorB";
        case TextureId::WallSectorC:        return "WallSectorC";
        case TextureId::WallSectorD:        return "WallSectorD";
        case TextureId::FloorConcrete:      return "FloorConcrete";
        case TextureId::FloorGrate:         return "FloorGrate";
        case TextureId::CeilingPanel:       return "CeilingPanel";
        case TextureId::DoorMetal:          return "DoorMetal";
        case TextureId::ExitGateLocked:     return "ExitGateLocked";
        case TextureId::ExitGateOpen:       return "ExitGateOpen";
        case TextureId::LockerFront:        return "LockerFront";
        case TextureId::LockerSide:         return "LockerSide";
        case TextureId::SignSectorA:        return "SignSectorA";
        case TextureId::SignSectorB:        return "SignSectorB";
        case TextureId::SignSectorC:        return "SignSectorC";
        case TextureId::SignSectorD:        return "SignSectorD";
        case TextureId::SignExit:           return "SignExit";
        case TextureId::CoreCrystal:        return "CoreCrystal";
        case TextureId::BatteryPack:        return "BatteryPack";
        case TextureId::Glowstick:          return "Glowstick";
        case TextureId::SentinelBody:       return "SentinelBody";
        case TextureId::ListenerBody:       return "ListenerBody";
        case TextureId::PipeRust:           return "PipeRust";
        case TextureId::ServerRack:         return "ServerRack";
        case TextureId::SurvivorSuitHost:   return "SurvivorSuitHost";
        case TextureId::SurvivorSuitClient: return "SurvivorSuitClient";
        case TextureId::MimicRevealed:      return "MimicRevealed";
        case TextureId::DualConsolePanel:      return "DualConsolePanel";
        case TextureId::VaultDoorMetal:        return "VaultDoorMetal";
        case TextureId::GraffitiDontAnswer:    return "GraffitiDontAnswer";
        case TextureId::GraffitiTallyMarks:    return "GraffitiTallyMarks";
        case TextureId::GraffitiNotHisVoice:   return "GraffitiNotHisVoice";
        case TextureId::GraffitiNoExit:        return "GraffitiNoExit";
        case TextureId::GraffitiTwoSignatures: return "GraffitiTwoSignatures";
        case TextureId::GraffitiCountSteps:    return "GraffitiCountSteps";
        case TextureId::LoreBrokenTerminal:    return "LoreBrokenTerminal";
        case TextureId::LoreCassetteTape:      return "LoreCassetteTape";
        case TextureId::LoreIdBadge:           return "LoreIdBadge";
        case TextureId::LoreLockerScratch:     return "LoreLockerScratch";
        case TextureId::LoreCrackedVisor:      return "LoreCrackedVisor";
        case TextureId::LoreOilRustStain:      return "LoreOilRustStain";
        case TextureId::Count:
        default:                               return "Unknown";
    }
}

bool textureUsesAlphaCutout(TextureId id) noexcept {
    switch (id) {
        case TextureId::GraffitiDontAnswer:
        case TextureId::GraffitiTallyMarks:
        case TextureId::GraffitiNotHisVoice:
        case TextureId::GraffitiNoExit:
        case TextureId::GraffitiTwoSignatures:
        case TextureId::GraffitiCountSteps:
        case TextureId::LoreLockerScratch:
        case TextureId::LoreOilRustStain:
            return true;
        default:
            return false;
    }
}

} // namespace horror
