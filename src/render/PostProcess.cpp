#include "render/PostProcess.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <utility>

namespace horror {

namespace {

constexpr const char* kPostVertSrc = R"GLSL(
#version 330 core

out vec2 vUv;

void main() {
    // Fullscreen triangle covering NDC [-1, 1] without needing a VBO.
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

constexpr const char* kPostFragSrc = R"GLSL(
#version 330 core

in vec2 vUv;
out vec4 FragColor;

uniform sampler2D uSceneTex;
uniform vec2 uResolution;
uniform vec2 uLowRes;
uniform float uTime;
uniform float uFearLevel;
uniform float uVhsIntensity;
uniform float uJumpscareFlash;
uniform float uDamageVignette;
uniform float uLockerMask;

float hash11(float p) {
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// 4x4 Bayer ordered dithering threshold in [0, 1).
float bayer4x4(ivec2 p) {
    int idx = (p.y & 3) * 4 + (p.x & 3);
    const float kBayer[16] = float[16](
         0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
        12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
         3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
        15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
    );
    return kBayer[idx];
}

void main() {
    vec2 uv = vUv;
    float vhs = clamp(uVhsIntensity, 0.0, 2.0);
    float fear = clamp(uFearLevel, 0.0, 1.0);
    float jump = clamp(uJumpscareFlash, 0.0, 1.0);
    float damage = clamp(uDamageVignette, 0.0, 1.0);
    float locker = clamp(uLockerMask, 0.0, 1.0);

    float vhsOn = smoothstep(0.0, 0.2, vhs);
    float effectScale = vhs * 0.85;

    // --- 1. VHS Horizontal Tracking Tear & Line Jitter ---
    float tearStrength = (0.12 * effectScale) * (fear * fear) + jump * 0.95;
    // Occasional rolling tracking band even at moderate tension.
    float bandPos = fract(-uTime * (0.17 + fear * 0.35));
    float bandDist = abs(uv.y - bandPos);
    bandDist = min(bandDist, 1.0 - bandDist);
    float bandMask = 1.0 - smoothstep(0.0, 0.085 + fear * 0.06, bandDist);

    float rowIdx = floor(uv.y * uLowRes.y);
    float timeTick = floor(uTime * (18.0 + fear * 24.0 + jump * 40.0));
    float rowNoise = hash21(vec2(rowIdx, timeTick)) * 2.0 - 1.0;
    float burstGate = step(0.86 - fear * 0.42 - jump * 0.65, hash11(timeTick * 1.37 + floor(uv.y * 9.0)));

    float hShift = 0.0;
    if (vhs > 0.01 || jump > 0.01) {
        // Subtle VHS head-switching tear at very bottom edge.
        float headSwitch = (1.0 - smoothstep(0.0, 0.022, uv.y)) * vhsOn;
        hShift += headSwitch * rowNoise * 0.012 * clamp(vhs, 0.0, 1.5);

        // Tracking band wave + jitter.
        float bandWave = sin(uv.y * 140.0 + uTime * 35.0) * 0.0025 * (0.25 + fear * 1.4);
        hShift += bandMask * (bandWave + rowNoise * 0.006 * (fear + jump)) * clamp(effectScale + jump, 0.0, 2.0);

        // Sharp horizontal glitch tears during high fear or jumpscare.
        hShift += burstGate * rowNoise * (0.018 * tearStrength + 0.045 * jump);
    }

    vec2 sampleUv = vec2(clamp(uv.x + hShift, 0.001, 0.999), clamp(uv.y, 0.001, 0.999));

    // --- 2. Chromatic Aberration ---
    vec2 centered = uv - 0.5;
    float edgeFactor = dot(centered, centered) * 2.4;
    float caOffset = (0.0011 * effectScale * (0.6 + edgeFactor))
                   + (0.0048 * fear * fear * (0.5 + effectScale))
                   + (0.0135 * jump);

    vec3 color;
    if (caOffset > 0.00015) {
        float r = texture(uSceneTex, vec2(clamp(sampleUv.x + caOffset, 0.001, 0.999), sampleUv.y)).r;
        float g = texture(uSceneTex, sampleUv).g;
        float b = texture(uSceneTex, vec2(clamp(sampleUv.x - caOffset, 0.001, 0.999), sampleUv.y)).b;
        color = vec3(r, g, b);
    } else {
        color = texture(uSceneTex, sampleUv).rgb;
    }

    // --- 3. PS1 4x4 Bayer Ordered Dithering + 5-Bit Color Quantization ---
    if (vhs > 0.01) {
        ivec2 lowPx = ivec2(floor(sampleUv * uLowRes));
        float bayer = bayer4x4(lowPx) - 0.5; // [-0.5, 0.5)
        const float kLevels = 31.0;          // 5-bit per channel (PS1 RGB555)
        vec3 quantized = floor(clamp(color + (bayer / kLevels), 0.0, 1.0) * kLevels + 0.5) / kLevels;
        float ditherBlend = clamp(0.65 + 0.35 * vhs, 0.0, 1.0) * vhsOn;
        color = mix(color, quantized, ditherBlend);
    }

    // --- 4. CRT Scanlines & Analog VHS Film Grain ---
    if (vhs > 0.01) {
        // Lock scanlines cleanly to low-res row pitch to avoid moire.
        float scanWave = 0.5 + 0.5 * sin(uv.y * uLowRes.y * 6.2831853);
        float scanDarken = mix(1.0, 0.84 + 0.16 * scanWave, clamp(0.45 * vhs, 0.0, 0.85));
        color *= scanDarken;

        // Analog luminance/chroma tape grain.
        vec2 grainCoord = floor(uv * uLowRes) + vec2(fract(uTime * 19.3) * 137.0, fract(uTime * 31.7) * 251.0);
        float grain = hash21(grainCoord) - 0.5;
        float grainAmp = (0.032 * effectScale) + (0.045 * fear * vhsOn) + (0.14 * jump);
        color += vec3(grain) * grainAmp;

        // Faint white tracking snow specks inside the rolling tear band.
        float snow = step(0.965 - fear * 0.04 - jump * 0.25, hash21(vec2(floor(uv.x * uLowRes.x), rowIdx + timeTick * 17.0)));
        color += vec3(0.42, 0.45, 0.48) * snow * (bandMask * 0.55 * vhsOn + jump * 0.85);

        // Subtle cool-green camcorder shadow floor.
        float luma = dot(color, vec3(0.299, 0.587, 0.114));
        vec3 vhsTint = mix(vec3(0.95, 1.01, 0.99), vec3(1.0), smoothstep(0.0, 0.35, luma));
        color *= mix(vec3(1.0), vhsTint, clamp(0.5 * vhs, 0.0, 0.8));
    }

    // --- 5. Jumpscare Strobe & High-Contrast Shock ---
    if (jump > 0.001) {
        float strobe = step(0.5, fract(uTime * 28.0));
        vec3 flashTint = mix(vec3(1.25, 0.18, 0.14), vec3(1.35, 1.28, 1.25), strobe);
        color = mix(color, color * flashTint + vec3(0.18, 0.03, 0.03), jump * 0.72);
        // Harsh momentary static wash on peak jumpscare.
        float shockNoise = hash21(floor(uv * uLowRes) + vec2(uTime * 97.0, uTime * 53.0));
        color = mix(color, vec3(shockNoise), jump * 0.28);
    }

    // --- 6. Vignette + Heartbeat Crimson Edge Pulse (fearLevel > 0.35) ---
    float distSq = dot(centered * vec2(1.18, 1.0), centered * vec2(1.18, 1.0));
    float baseVig = smoothstep(0.16, 0.78, distSq);
    color *= 1.0 - baseVig * (0.28 + 0.16 * clamp(vhs, 0.0, 1.5) + 0.22 * fear);

    float heartStrength = smoothstep(0.35, 1.0, fear);
    float redEdge = 0.0;
    if (heartStrength > 0.001) {
        float rate = mix(1.35, 2.55, heartStrength);
        float phase = fract(uTime * rate);
        // Two-peak lub-dub heartbeat envelope (avoid pow() on signed values in GLSL).
        float dLub = (phase - 0.14) * 14.0;
        float dDub = (phase - 0.32) * 16.0;
        float lub = exp(-(dLub * dLub));
        float dub = 0.65 * exp(-(dDub * dDub));
        float beat = clamp(lub + dub, 0.0, 1.0);
        redEdge += heartStrength * (0.18 + 0.55 * beat);
    }
    redEdge = clamp(redEdge + damage * 0.85, 0.0, 1.0);
    if (redEdge > 0.001) {
        float edgeMask = smoothstep(0.14, 0.68, distSq);
        color = mix(color, vec3(0.45, 0.02, 0.03), edgeMask * redEdge * 0.78);
    }

    // --- 7. Locker Hiding View Mask (dark enclosure + louvered horizontal vent slits) ---
    if (locker > 0.001) {
        // Outer dark steel interior around the vent cluster.
        float vertWindow = smoothstep(0.20, 0.23, uv.y) * (1.0 - smoothstep(0.77, 0.80, uv.y));
        float horizWindow = smoothstep(0.08, 0.12, uv.x) * (1.0 - smoothstep(0.88, 0.92, uv.x));
        float aperture = vertWindow * horizWindow;

        // 5 horizontal louvered slats across the aperture.
        float slitPhase = fract((uv.y - 0.22) / 0.112);
        // Slit opening occupies [0.18..0.52]; solid metal louver fills the rest.
        float slitOpen = smoothstep(0.15, 0.21, slitPhase) * (1.0 - smoothstep(0.49, 0.55, slitPhase));
        float visibility = aperture * slitOpen;

        // Subtle metallic rim catch-light along the underside of each metal louver.
        float rimHighlight = aperture * smoothstep(0.50, 0.54, slitPhase) * (1.0 - smoothstep(0.56, 0.62, slitPhase));

        // Darken view slightly even through slits, and almost totally black on solid metal slats.
        vec3 lockerMetal = vec3(0.025, 0.030, 0.028) + vec3(0.045, 0.052, 0.048) * rimHighlight;
        vec3 throughSlit = color * 0.88;
        vec3 masked = mix(lockerMetal, throughSlit, visibility);
        color = mix(color, masked, locker);
    }

    FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
)GLSL";

} // namespace

PostProcess::~PostProcess() {
    shutdown();
}

PostProcess::PostProcess(PostProcess&& other) noexcept
    : m_postShader(std::move(other.m_postShader)),
      m_fullscreenVao(std::exchange(other.m_fullscreenVao, 0)),
      m_shadowFbo(std::exchange(other.m_shadowFbo, 0)),
      m_shadowDepthTex(std::exchange(other.m_shadowDepthTex, 0)),
      m_shadowSize(std::exchange(other.m_shadowSize, 0)),
      m_sceneFbo(std::exchange(other.m_sceneFbo, 0)),
      m_sceneColorTex(std::exchange(other.m_sceneColorTex, 0)),
      m_sceneDepthRbo(std::exchange(other.m_sceneDepthRbo, 0)),
      m_lowResW(std::exchange(other.m_lowResW, 0)),
      m_lowResH(std::exchange(other.m_lowResH, 0)),
      m_initialized(std::exchange(other.m_initialized, false)) {}

PostProcess& PostProcess::operator=(PostProcess&& other) noexcept {
    if (this != &other) {
        shutdown();
        m_postShader = std::move(other.m_postShader);
        m_fullscreenVao = std::exchange(other.m_fullscreenVao, 0);
        m_shadowFbo = std::exchange(other.m_shadowFbo, 0);
        m_shadowDepthTex = std::exchange(other.m_shadowDepthTex, 0);
        m_shadowSize = std::exchange(other.m_shadowSize, 0);
        m_sceneFbo = std::exchange(other.m_sceneFbo, 0);
        m_sceneColorTex = std::exchange(other.m_sceneColorTex, 0);
        m_sceneDepthRbo = std::exchange(other.m_sceneDepthRbo, 0);
        m_lowResW = std::exchange(other.m_lowResW, 0);
        m_lowResH = std::exchange(other.m_lowResH, 0);
        m_initialized = std::exchange(other.m_initialized, false);
    }
    return *this;
}

bool PostProcess::init(int lowResW, int lowResH, int shadowSize) {
    shutdown();

    lowResW = std::max(160, lowResW);
    lowResH = std::max(90, lowResH);
    shadowSize = std::max(256, shadowSize);

    std::string shaderErr;
    if (!m_postShader.compile(kPostVertSrc, kPostFragSrc, &shaderErr)) {
        std::cerr << "[PostProcess] Failed to compile VHS/CRT post shader:\n" << shaderErr << '\n';
        return false;
    }

    glGenVertexArrays(1, &m_fullscreenVao);
    if (m_fullscreenVao == 0) {
        std::cerr << "[PostProcess] Failed to create fullscreen VAO.\n";
        shutdown();
        return false;
    }

    if (!createShadowFbo(shadowSize)) {
        shutdown();
        return false;
    }

    if (!createSceneFbo(lowResW, lowResH)) {
        shutdown();
        return false;
    }

    m_initialized = true;
    return true;
}

void PostProcess::shutdown() noexcept {
    destroySceneFbo();
    destroyShadowFbo();
    if (m_fullscreenVao != 0) {
        glDeleteVertexArrays(1, &m_fullscreenVao);
        m_fullscreenVao = 0;
    }
    m_postShader.destroy();
    m_initialized = false;
}

bool PostProcess::createShadowFbo(int size) {
    destroyShadowFbo();

    glGenFramebuffers(1, &m_shadowFbo);
    glGenTextures(1, &m_shadowDepthTex);

    glBindTexture(GL_TEXTURE_2D, m_shadowDepthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float borderColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderColor);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadowDepthTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[PostProcess] Shadow FBO incomplete (status=0x"
                  << std::hex << status << std::dec << ").\n";
        destroyShadowFbo();
        return false;
    }

    m_shadowSize = size;
    return true;
}

bool PostProcess::createSceneFbo(int width, int height) {
    destroySceneFbo();

    glGenFramebuffers(1, &m_sceneFbo);
    glGenTextures(1, &m_sceneColorTex);
    glGenRenderbuffers(1, &m_sceneDepthRbo);

    glBindTexture(GL_TEXTURE_2D, m_sceneColorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindRenderbuffer(GL_RENDERBUFFER, m_sceneDepthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sceneColorTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_sceneDepthRbo);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[PostProcess] Low-res scene FBO incomplete (status=0x"
                  << std::hex << status << std::dec << ").\n";
        destroySceneFbo();
        return false;
    }

    m_lowResW = width;
    m_lowResH = height;
    return true;
}

void PostProcess::destroyShadowFbo() noexcept {
    if (m_shadowFbo != 0) {
        glDeleteFramebuffers(1, &m_shadowFbo);
        m_shadowFbo = 0;
    }
    if (m_shadowDepthTex != 0) {
        glDeleteTextures(1, &m_shadowDepthTex);
        m_shadowDepthTex = 0;
    }
    m_shadowSize = 0;
}

void PostProcess::destroySceneFbo() noexcept {
    if (m_sceneFbo != 0) {
        glDeleteFramebuffers(1, &m_sceneFbo);
        m_sceneFbo = 0;
    }
    if (m_sceneColorTex != 0) {
        glDeleteTextures(1, &m_sceneColorTex);
        m_sceneColorTex = 0;
    }
    if (m_sceneDepthRbo != 0) {
        glDeleteRenderbuffers(1, &m_sceneDepthRbo);
        m_sceneDepthRbo = 0;
    }
    m_lowResW = 0;
    m_lowResH = 0;
}

bool PostProcess::resizeLowRes(int lowResW, int lowResH) {
    lowResW = std::max(160, lowResW);
    lowResH = std::max(90, lowResH);
    if (lowResW == m_lowResW && lowResH == m_lowResH && m_sceneFbo != 0) {
        return true;
    }
    return createSceneFbo(lowResW, lowResH);
}

bool PostProcess::adaptToAspect(int windowW, int windowH, int targetHeight) {
    if (windowW <= 0 || windowH <= 0) {
        return true;
    }
    targetHeight = std::clamp(targetHeight, 144, 480);
    const float aspect = static_cast<float>(windowW) / static_cast<float>(windowH);
    const int targetW = std::clamp(static_cast<int>(std::lround(static_cast<float>(targetHeight) * aspect)),
                                   240, 864);
    return resizeLowRes(targetW, targetHeight);
}

void PostProcess::beginShadowPass() {
    if (!m_initialized) {
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glViewport(0, 0, m_shadowSize, m_shadowSize);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glClear(GL_DEPTH_BUFFER_BIT);
}

void PostProcess::endShadowPass() {
    if (!m_initialized) {
        return;
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PostProcess::beginScenePass() {
    if (!m_initialized) {
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo);
    glViewport(0, 0, m_lowResW, m_lowResH);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.01f, 0.012f, 0.014f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void PostProcess::endScenePass() {
    if (!m_initialized) {
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PostProcess::renderToScreen(int windowW, int windowH, const PostProcessParams& params) {
    if (!m_initialized || windowW <= 0 || windowH <= 0) {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, windowW, windowH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_postShader.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_sceneColorTex);
    m_postShader.setInt("uSceneTex", 0);
    m_postShader.setVec2("uResolution", glm::vec2(static_cast<float>(windowW), static_cast<float>(windowH)));
    m_postShader.setVec2("uLowRes", glm::vec2(static_cast<float>(m_lowResW), static_cast<float>(m_lowResH)));
    m_postShader.setFloat("uTime", params.time);
    m_postShader.setFloat("uFearLevel", params.fearLevel);
    m_postShader.setFloat("uVhsIntensity", params.vhsIntensity);
    m_postShader.setFloat("uJumpscareFlash", params.jumpscareFlash);
    m_postShader.setFloat("uDamageVignette", params.damageVignette);
    m_postShader.setFloat("uLockerMask", params.lockerMask);

    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

} // namespace horror
