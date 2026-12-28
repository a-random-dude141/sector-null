#pragma once

#include "render/Shader.hpp"

#include "render/GlLoader.hpp"

namespace horror {

struct PostProcessParams {
    float time = 0.0f;
    float fearLevel = 0.0f;      // 0..1 proximity / chase intensity
    float vhsIntensity = 1.0f;   // 0 = Off, 1 = Normal, 2 = High
    float jumpscareFlash = 0.0f; // 0..1 strobe & tracking distortion
    float damageVignette = 0.0f; // 0..1 crimson edge hit/death darkening
    float lockerMask = 0.0f;     // 0..1 louvered metal locker hiding overlay
};

// Manages the flashlight depth shadow map FBO (GL_DEPTH_COMPONENT24, GL_NEAREST,
// GL_CLAMP_TO_BORDER with border 1.0f, GL_TEXTURE_COMPARE_MODE = GL_NONE),
// the low-resolution PS1 scene FBO (GL_RGBA8 GL_NEAREST + GL_DEPTH24_STENCIL8),
// and the fullscreen VHS / CRT / Bayer-dithering post-processing shader pass.
class PostProcess {
public:
    PostProcess() = default;
    ~PostProcess();

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    PostProcess(PostProcess&& other) noexcept;
    PostProcess& operator=(PostProcess&& other) noexcept;

    bool init(int lowResW = 480, int lowResH = 270, int shadowSize = 1024);
    void shutdown() noexcept;

    // Resizes the low-res scene FBO (e.g., to match window aspect around 270p).
    bool resizeLowRes(int lowResW, int lowResH);

    // Convenience helper: adjusts low-res width to match window aspect ratio at targetHeight.
    bool adaptToAspect(int windowW, int windowH, int targetHeight = 270);

    void beginShadowPass();
    void endShadowPass();

    void beginScenePass();
    void endScenePass();

    void renderToScreen(int windowW, int windowH, const PostProcessParams& params);

    GLuint shadowDepthTex() const noexcept { return m_shadowDepthTex; }
    GLuint sceneColorTex() const noexcept { return m_sceneColorTex; }
    int shadowSize() const noexcept { return m_shadowSize; }
    int lowResWidth() const noexcept { return m_lowResW; }
    int lowResHeight() const noexcept { return m_lowResH; }
    bool isInitialized() const noexcept { return m_initialized; }

private:
    bool createShadowFbo(int size);
    bool createSceneFbo(int width, int height);
    void destroyShadowFbo() noexcept;
    void destroySceneFbo() noexcept;

    Shader m_postShader;
    GLuint m_fullscreenVao = 0;

    GLuint m_shadowFbo = 0;
    GLuint m_shadowDepthTex = 0;
    int m_shadowSize = 0;

    GLuint m_sceneFbo = 0;
    GLuint m_sceneColorTex = 0;
    GLuint m_sceneDepthRbo = 0;
    int m_lowResW = 0;
    int m_lowResH = 0;

    bool m_initialized = false;
};

} // namespace horror
