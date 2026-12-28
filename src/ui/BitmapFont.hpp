#pragma once

#include "render/Shader.hpp"

#include "render/GlLoader.hpp"
#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace horror {

// Self-contained OpenGL 3.3 Core 2D UI & VCR pixel bitmap font batch renderer.
// Coordinate system: screen pixels with (0, 0) at top-left, +X right, +Y down.
// Embedded 8x12 VCR pixel font supports printable ASCII (0x20..0x7E) plus
// German umlauts & special symbols (Ä, Ö, Ü, ä, ö, ü, ß, ●, °, ►, ◄, ■, –) via UTF-8.
class UiBatchRenderer {
public:
    static constexpr int GLYPH_W = 8;
    static constexpr int GLYPH_H = 12;
    static constexpr int LINE_ADVANCE = 14;

    UiBatchRenderer() = default;
    ~UiBatchRenderer();

    UiBatchRenderer(const UiBatchRenderer&) = delete;
    UiBatchRenderer& operator=(const UiBatchRenderer&) = delete;

    UiBatchRenderer(UiBatchRenderer&& other) noexcept;
    UiBatchRenderer& operator=(UiBatchRenderer&& other) noexcept;

    bool init();
    void shutdown() noexcept;
    bool isInitialized() const noexcept { return m_initialized; }

    void begin(int viewportW, int viewportH);
    void end();

    void drawRect(float x, float y, float w, float h, const glm::vec4& color);
    void drawRectOutline(float x, float y, float w, float h, float thickness, const glm::vec4& color);

    void drawText(float x,
                  float y,
                  float scale,
                  const std::string& utf8Text,
                  const glm::vec4& color,
                  bool dropShadow = true);

    void drawTextCentered(float centerX,
                          float y,
                          float scale,
                          const std::string& utf8Text,
                          const glm::vec4& color,
                          bool dropShadow = true);

    void drawTextRight(float rightX,
                       float y,
                       float scale,
                       const std::string& utf8Text,
                       const glm::vec4& color,
                       bool dropShadow = true);

    float measureTextWidth(const std::string& utf8Text, float scale) const;
    float measureTextHeight(const std::string& utf8Text, float scale) const;

    static float glyphWidth(float scale) noexcept { return static_cast<float>(GLYPH_W) * scale; }
    static float glyphHeight(float scale) noexcept { return static_cast<float>(GLYPH_H) * scale; }
    static float lineHeight(float scale) noexcept { return static_cast<float>(LINE_ADVANCE) * scale; }

private:
    struct UiVertex {
        float x;
        float y;
        float u;
        float v;
        float r;
        float g;
        float b;
        float a;
    };

    void emitQuad(float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1,
                  const glm::vec4& color);
    void emitTextRun(float x, float y, float scale, const std::string& utf8Text, const glm::vec4& color);

    Shader m_shader;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    GLuint m_atlasTex = 0;
    std::size_t m_vboCapacityVertices = 0;

    int m_viewportW = 0;
    int m_viewportH = 0;
    bool m_initialized = false;
    bool m_inBatch = false;

    std::vector<UiVertex> m_vertices;
};

using BitmapFontRenderer = UiBatchRenderer;

} // namespace horror
