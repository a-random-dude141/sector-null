#include "render/Renderer.hpp"

#include "core/Math.hpp"
#include "world/Pathfinder.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>

namespace horror {

namespace {

constexpr const char* kShadowVertSrc = R"GLSL(
#version 330 core

layout(location = 0) in vec3 aPos;

uniform mat4 uLightSpaceMatrix;
uniform mat4 uModel;

void main() {
    gl_Position = uLightSpaceMatrix * uModel * vec4(aPos, 1.0);
}
)GLSL";

constexpr const char* kShadowFragSrc = R"GLSL(
#version 330 core

void main() {
    // Depth written automatically to shadow depth attachment.
}
)GLSL";

constexpr const char* kSceneVertSrc = R"GLSL(
#version 330 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec3 aColor;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMatrix;
uniform mat4 uLightSpaceMatrix;
uniform bool uVertexSnap;
uniform vec2 uSnapGrid;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;
out vec3 vColor;
out vec4 vLightSpacePos;

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vNormal = normalize(uNormalMatrix * aNormal);
    vUv = aUv;
    vColor = aColor;
    vLightSpacePos = uLightSpaceMatrix * worldPos;

    vec4 clipPos = uProj * uView * worldPos;
    if (uVertexSnap && clipPos.w > 0.001) {
        vec2 ndc = clipPos.xy / clipPos.w;
        ndc = floor(ndc * uSnapGrid + 0.5) / uSnapGrid;
        clipPos.xy = ndc * clipPos.w;
    }
    gl_Position = clipPos;
}
)GLSL";

constexpr const char* kSceneFragSrc = R"GLSL(
#version 330 core

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUv;
in vec3 vColor;
in vec4 vLightSpacePos;

out vec4 FragColor;

uniform sampler2D uDiffuseTex;
uniform sampler2D uShadowMap;

uniform vec3 uCameraPos;
uniform vec3 uTint;
uniform vec3 uEmissive;

uniform vec3 uAmbientColor;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform vec4 uBlackoutRect; // minX, minZ, maxX, maxZ of a sector without power

uniform bool uFlashlightEnabled;
uniform vec3 uFlashPos;
uniform vec3 uFlashDir;
uniform vec3 uFlashColor;
uniform float uFlashIntensity;
uniform float uFlashInnerCos;
uniform float uFlashOuterCos;
uniform float uFlashRange;
uniform float uShadowTexelSize;

uniform bool uSpot2Enabled;
uniform vec3 uSpot2Pos;
uniform vec3 uSpot2Dir;
uniform vec3 uSpot2Color;
uniform float uSpot2Intensity;
uniform float uSpot2InnerCos;
uniform float uSpot2OuterCos;
uniform float uSpot2Range;

uniform int uPointLightCount;
uniform vec3 uPointLightPos[16];
uniform vec3 uPointLightColor[16];
uniform float uPointLightRadius[16];
uniform float uPointLightIntensity[16];

float computeFlashlightShadow(vec4 lightSpacePos, vec3 normal, vec3 lightDir) {
    if (lightSpacePos.w <= 0.0001) {
        return 0.0;
    }
    vec3 projCoords = lightSpacePos.xyz / lightSpacePos.w;
    projCoords = projCoords * 0.5 + 0.5;

    if (projCoords.z > 1.0 || projCoords.z < 0.0 ||
        projCoords.x < 0.0 || projCoords.x > 1.0 ||
        projCoords.y < 0.0 || projCoords.y > 1.0) {
        return 1.0;
    }

    float ndl = max(dot(normal, lightDir), 0.0);
    float bias = max(0.0026 * (1.0 - ndl), 0.00055);

    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(float(x), float(y)) * uShadowTexelSize;
            float closestDepth = texture(uShadowMap, projCoords.xy + offset).r;
            lit += (projCoords.z - bias <= closestDepth) ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

void main() {
    vec4 texSample = texture(uDiffuseTex, vUv);
    if (texSample.a < 0.35) {
        discard;
    }
    vec3 N = normalize(vNormal);
    vec3 albedo = texSample.rgb * vColor * uTint;

    // Minimal cold bunker ambient so unlit corridors remain genuinely oppressive.
    vec3 lighting = uAmbientColor * (0.82 + 0.18 * max(N.y, 0.0));
    if (all(greaterThanEqual(vWorldPos.xz, uBlackoutRect.xy)) &&
        all(lessThanEqual(vWorldPos.xz, uBlackoutRect.zw))) {
        lighting *= 0.12;
    }

    // Dynamic Flashlight Spotlight with 3x3 PCF Shadow Map.
    if (uFlashlightEnabled && uFlashIntensity > 0.001) {
        vec3 toLight = uFlashPos - vWorldPos;
        float dist = length(toLight);
        if (dist < uFlashRange) {
            vec3 L = toLight / max(dist, 0.0001);
            float ndl = max(dot(N, L), 0.0);
            float theta = dot(-L, normalize(uFlashDir));
            float spot = smoothstep(uFlashOuterCos, uFlashInnerCos, theta);

            float rangeAtten = clamp(1.0 - dist / uFlashRange, 0.0, 1.0);
            float atten = (rangeAtten * rangeAtten) / (1.0 + 0.025 * dist * dist);

            if (spot > 0.001 && ndl > 0.001) {
                float shadow = computeFlashlightShadow(vLightSpacePos, N, L);
                // Soft inner hot-spot core plus broader beam cone.
                float hotSpot = smoothstep(uFlashInnerCos, 0.992, theta);
                float beamBoost = 1.0 + 0.35 * hotSpot;
                lighting += uFlashColor * (uFlashIntensity * beamBoost * spot * atten * ndl * shadow);
            }

            // Very subtle close-range bounce spill around flashlight rim.
            if (dist < 4.2) {
                float spill = clamp(1.0 - dist / 4.2, 0.0, 1.0);
                float wrap = max(0.0, (dot(N, L) + 0.25) / 1.25);
                lighting += uFlashColor * (0.09 * uFlashIntensity * spill * spill * wrap);
            }
        }
    }

    // 2nd Dynamic Spotlight (Co-op partner flashlight OR disguised Mimic UNIT-09 flashlight).
    if (uSpot2Enabled && uSpot2Intensity > 0.001) {
        vec3 toLight2 = uSpot2Pos - vWorldPos;
        float dist2 = length(toLight2);
        if (dist2 < uSpot2Range) {
            vec3 L2 = toLight2 / max(dist2, 0.0001);
            float ndl2 = max(dot(N, L2), 0.0);
            float theta2 = dot(-L2, normalize(uSpot2Dir));
            float spot2 = smoothstep(uSpot2OuterCos, uSpot2InnerCos, theta2);

            float rangeAtten2 = clamp(1.0 - dist2 / uSpot2Range, 0.0, 1.0);
            float atten2 = (rangeAtten2 * rangeAtten2) / (1.0 + 0.028 * dist2 * dist2);

            if (spot2 > 0.001 && ndl2 > 0.001) {
                float hotSpot2 = smoothstep(uSpot2InnerCos, 0.992, theta2);
                float beamBoost2 = 1.0 + 0.32 * hotSpot2;
                lighting += uSpot2Color * (uSpot2Intensity * beamBoost2 * spot2 * atten2 * ndl2);
            }

            // Subtle close-range muzzle rim spill around the 2nd torch so partner/Mimic is readable.
            if (dist2 < 3.6) {
                float spill2 = clamp(1.0 - dist2 / 3.6, 0.0, 1.0);
                float wrap2 = max(0.0, (dot(N, L2) + 0.22) / 1.22);
                lighting += uSpot2Color * (0.085 * uSpot2Intensity * spill2 * spill2 * wrap2);
            }
        }
    }

    // Up to 16 dynamic point lights (glowsticks, flickering lamps, cores, exit beacon, monster eyes).
    int lightCount = clamp(uPointLightCount, 0, 16);
    for (int i = 0; i < lightCount; ++i) {
        vec3 toLight = uPointLightPos[i] - vWorldPos;
        float dist = length(toLight);
        float radius = uPointLightRadius[i];
        if (dist < radius && radius > 0.001) {
            vec3 L = toLight / max(dist, 0.0001);
            float wrapNdl = max(0.0, (dot(N, L) + 0.18) / 1.18);
            float falloff = clamp(1.0 - dist / radius, 0.0, 1.0);
            float atten = (falloff * falloff) / (1.0 + 0.16 * dist * dist);
            lighting += uPointLightColor[i] * (uPointLightIntensity[i] * atten * wrapNdl);
        }
    }

    vec3 diffuseLit = albedo * lighting;

    // Dense exponential-squared darkness fog fading corridors cleanly into pitch black around 12-15m.
    float viewDist = length(uCameraPos - vWorldPos);
    float fogArg = viewDist * uFogDensity;
    float fogFactor = clamp(exp(-(fogArg * fogArg)), 0.0, 1.0);

    // Emissive lights (glowsticks, cores, Sentinel crimson eye, emergency lamps) pierce deeper through fog.
    vec3 color = mix(uFogColor, diffuseLit, fogFactor) + uEmissive * mix(0.24, 1.0, fogFactor);

    // Gentle highlight compression before 5-bit Bayer dithering in Pass 3.
    color = color / (1.0 + color * 0.22);

    FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
)GLSL";

bool shouldClampTexture(TextureId id) noexcept {
    switch (id) {
        case TextureId::DoorMetal:
        case TextureId::ExitGateLocked:
        case TextureId::ExitGateOpen:
        case TextureId::LockerFront:
        case TextureId::SignSectorA:
        case TextureId::SignSectorB:
        case TextureId::SignSectorC:
        case TextureId::SignSectorD:
        case TextureId::SignExit:
        case TextureId::BatteryPack:
        case TextureId::DualConsolePanel:
        case TextureId::VaultDoorMetal:
        case TextureId::GraffitiDontAnswer:
        case TextureId::GraffitiTallyMarks:
        case TextureId::GraffitiNotHisVoice:
        case TextureId::GraffitiNoExit:
        case TextureId::GraffitiTwoSignatures:
        case TextureId::GraffitiCountSteps:
        case TextureId::LoreBrokenTerminal:
        case TextureId::LoreCassetteTape:
        case TextureId::LoreIdBadge:
        case TextureId::LoreLockerScratch:
        case TextureId::LoreCrackedVisor:
        case TextureId::LoreOilRustStain:
            return true;
        default:
            return false;
    }
}

float evalCeilingLightFlicker(const CeilingLight& light, float time, bool exitAlarm) noexcept {
    if (light.isEmergency) {
        const float rate = exitAlarm ? 5.2f : 2.6f;
        const float wave = 0.5f + 0.5f * std::sin(time * rate + light.phase);
        const float pulse = 0.30f + 0.70f * (wave * wave);
        if (!light.flickering) {
            return pulse;
        }
        const float stutter = std::sin(time * 19.7f + light.phase * 3.1f) *
                              std::sin(time * 31.3f + light.phase * 1.7f);
        const float glitch = (stutter > 0.62f) ? 0.18f : 1.0f;
        return pulse * glitch;
    }

    if (!light.flickering) {
        return 1.0f;
    }

    // Failing fluorescent tube buzz & occasional blackout dip.
    const float f1 = std::sin(time * 7.3f + light.phase);
    const float f2 = std::sin(time * 23.1f + light.phase * 2.3f);
    const float f3 = std::sin(time * 47.9f + light.phase * 4.1f);
    const float combined = f1 * 0.45f + f2 * 0.35f + f3 * 0.20f;
    if (combined < -0.52f) {
        return 0.08f;
    }
    if (combined < -0.15f) {
        return 0.48f;
    }
    return 0.88f + 0.12f * std::max(0.0f, f2);
}

glm::vec3 safeUpVector(const glm::vec3& forward) noexcept {
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    if (std::abs(glm::dot(forward, worldUp)) > 0.985f) {
        return glm::vec3(0.0f, 0.0f, 1.0f);
    }
    return worldUp;
}

} // namespace

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::init(int windowW, int windowH, std::string* errOut) {
    shutdown();

    std::string shaderErr;
    if (!m_shadowShader.compile(kShadowVertSrc, kShadowFragSrc, &shaderErr)) {
        const std::string msg = "Failed to compile flashlight shadow shader:\n" + shaderErr;
        if (errOut != nullptr) {
            *errOut = msg;
        } else {
            std::cerr << "[Renderer] " << msg << '\n';
        }
        return false;
    }

    if (!m_sceneShader.compile(kSceneVertSrc, kSceneFragSrc, &shaderErr)) {
        const std::string msg = "Failed to compile PS1 3D scene shader:\n" + shaderErr;
        if (errOut != nullptr) {
            *errOut = msg;
        } else {
            std::cerr << "[Renderer] " << msg << '\n';
        }
        shutdown();
        return false;
    }

    if (!m_postProcess.init(480, 270, 1024)) {
        const std::string msg = "Failed to initialize PostProcess FBOs (shadow + low-res scene).";
        if (errOut != nullptr) {
            *errOut = msg;
        } else {
            std::cerr << "[Renderer] " << msg << '\n';
        }
        shutdown();
        return false;
    }

    if (windowW > 0 && windowH > 0) {
        m_postProcess.adaptToAspect(windowW, windowH, 270);
    }

    if (!uploadProceduralTextures()) {
        const std::string msg = "Failed to upload procedural PS1 textures.";
        if (errOut != nullptr) {
            *errOut = msg;
        } else {
            std::cerr << "[Renderer] " << msg << '\n';
        }
        shutdown();
        return false;
    }

    // Build reusable dynamic prop and articulated monster/survivor primitives.
    m_unitBoxMesh = BunkerMeshBuilder::buildBoxMesh(glm::vec3(0.5f));
    m_doorMesh = BunkerMeshBuilder::buildDoorMesh();
    m_vaultDoorMesh = BunkerMeshBuilder::buildVaultDoorMesh();
    m_dualConsoleMesh = BunkerMeshBuilder::buildDualConsoleMesh();
    m_exitGateMesh = BunkerMeshBuilder::buildExitGateMesh();
    m_lockerBodyMesh = BunkerMeshBuilder::buildLockerBodyMesh();
    m_lockerDoorMesh = BunkerMeshBuilder::buildLockerDoorMesh();
    m_energyCoreMesh = BunkerMeshBuilder::buildEnergyCoreMesh();
    m_corePedestalMesh = BunkerMeshBuilder::buildCorePedestalMesh();
    m_batteryMesh = BunkerMeshBuilder::buildBatteryMesh();
    m_glowstickMesh = BunkerMeshBuilder::buildGlowstickMesh();
    m_lampFixtureMesh = BunkerMeshBuilder::buildLampFixtureMesh();
    m_lampBulbMesh = BunkerMeshBuilder::buildLampBulbMesh();
    m_brokenTerminalMesh = BunkerMeshBuilder::buildBrokenTerminalMesh();
    m_brokenTerminalScreenMesh = BunkerMeshBuilder::buildBrokenTerminalScreenMesh();
    m_cassetteTapeMesh = BunkerMeshBuilder::buildCassetteTapeMesh();
    m_idBadgeMesh = BunkerMeshBuilder::buildIdBadgeMesh();

    m_renderTime = 0.0f;
    m_lastActivePointLightCount = 0;
    m_initialized = true;

    if (errOut != nullptr) {
        errOut->clear();
    }
    return true;
}

void Renderer::shutdown() noexcept {
    m_staticBatches.clear();
    m_builtSeed = 0;
    m_builtWidth = 0;
    m_builtHeight = 0;
    m_builtIsCoop = false;

    m_unitBoxMesh.destroy();
    m_doorMesh.destroy();
    m_vaultDoorMesh.destroy();
    m_dualConsoleMesh.destroy();
    m_exitGateMesh.destroy();
    m_lockerBodyMesh.destroy();
    m_lockerDoorMesh.destroy();
    m_energyCoreMesh.destroy();
    m_corePedestalMesh.destroy();
    m_batteryMesh.destroy();
    m_glowstickMesh.destroy();
    m_lampFixtureMesh.destroy();
    m_lampBulbMesh.destroy();
    m_brokenTerminalMesh.destroy();
    m_brokenTerminalScreenMesh.destroy();
    m_cassetteTapeMesh.destroy();
    m_idBadgeMesh.destroy();

    destroyTextures();
    m_shadowShader.destroy();
    m_sceneShader.destroy();
    m_postProcess.shutdown();

    m_frameMonsters.clear();
    m_framePartner = CachedPartnerRender{};
    m_spot2 = SecondarySpotLight{};
    m_ceilingFlickerCache.clear();
    m_activePointLights.clear();
    m_hasPrevRemotePos = false;
    m_remoteAnimPhase = 0.0f;
    m_remoteSmoothedSpeed = 0.0f;
    m_spectatorInitialized = false;
    m_lastActivePointLightCount = 0;
    m_initialized = false;
}

bool Renderer::uploadProceduralTextures() {
    destroyTextures();

    glGenTextures(static_cast<GLsizei>(TEXTURE_COUNT), m_textures.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    for (std::size_t i = 0; i < TEXTURE_COUNT; ++i) {
        if (m_textures[i] == 0) {
            return false;
        }
        const auto id = static_cast<TextureId>(i);
        const TextureData data = generateTexture(id);
        if (!data.valid()) {
            return false;
        }

        const GLint wrapMode = shouldClampTexture(id) ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        glBindTexture(GL_TEXTURE_2D, m_textures[i]);
        glTexImage2D(GL_TEXTURE_2D,
                     0,
                     GL_RGBA8,
                     data.width,
                     data.height,
                     0,
                     GL_RGBA,
                     GL_UNSIGNED_BYTE,
                     data.rgba.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapMode);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapMode);
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void Renderer::destroyTextures() noexcept {
    bool anyValid = false;
    for (GLuint tex : m_textures) {
        if (tex != 0) {
            anyValid = true;
            break;
        }
    }
    if (anyValid) {
        glDeleteTextures(static_cast<GLsizei>(TEXTURE_COUNT), m_textures.data());
    }
    m_textures.fill(0);
}

void Renderer::rebuildLevelGeometry(const BunkerMap& map) {
    if (!m_initialized) {
        return;
    }
    m_hasPrevRemotePos = false;
    m_remoteAnimPhase = 0.0f;
    m_remoteSmoothedSpeed = 0.0f;
    m_spectatorInitialized = false;

    if (map.width <= 0 || map.height <= 0 || map.cells.empty()) {
        m_staticBatches.clear();
        m_builtSeed = 0;
        m_builtWidth = 0;
        m_builtHeight = 0;
        m_builtIsCoop = false;
        return;
    }

    m_staticBatches = BunkerMeshBuilder::buildStaticBunker(map);
    m_builtSeed = map.seed;
    m_builtDifficulty = map.difficulty;
    m_builtWidth = map.width;
    m_builtHeight = map.height;
    m_builtIsCoop = map.isCoop;
}

void Renderer::ensureLevelGeometryMatches(const BunkerMap& map) {
    if (map.width <= 0 || map.height <= 0) {
        return;
    }
    if (m_staticBatches.empty() ||
        m_builtSeed != map.seed ||
        m_builtDifficulty != map.difficulty ||
        m_builtWidth != map.width ||
        m_builtHeight != map.height ||
        m_builtIsCoop != map.isCoop) {
        rebuildLevelGeometry(map);
    }
}

glm::mat4 Renderer::computeDoorModel(const DoorRuntime& door) const noexcept {
    const float yaw = (door.orientation == DoorOrientation::NorthSouth) ? 0.0f : HALF_PI;
    glm::mat4 model = glm::translate(glm::mat4(1.0f), door.worldPos);
    model = glm::rotate(model, yaw, glm::vec3(0.0f, 1.0f, 0.0f));

    // Slide blast door smoothly into the flanking solid wall.
    const float slideX = clamp(door.openAmount, 0.0f, 1.0f) * (TILE_SIZE * 0.88f);
    // Violent metallic shudder while a monster bashes against a closed door.
    float bashJitterZ = 0.0f;
    if (door.state == DoorState::BeingForced && door.forceProgress > 0.0f) {
        const float impactEnv = 0.35f + 0.65f * door.forceProgress;
        bashJitterZ = std::sin(m_renderTime * 54.0f) * 0.042f * impactEnv;
    }

    model = glm::translate(model, glm::vec3(slideX, 0.0f, bashJitterZ));
    return model;
}

glm::mat4 Renderer::computeExitGateModel(const ExitGateRuntime& gate) const noexcept {
    const glm::vec3 facing = (glm::length(gate.facingDir) > 1e-4f)
        ? glm::normalize(gate.facingDir)
        : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 wallOffset = -facing * (TILE_SIZE * 0.5f - 0.14f);
    const float yaw = std::atan2(facing.x, facing.z);

    glm::mat4 model = glm::translate(glm::mat4(1.0f), gate.worldPos + wallOffset);
    model = glm::rotate(model, yaw, glm::vec3(0.0f, 1.0f, 0.0f));

    if (gate.unlocked) {
        // Slide airlock gate partway open to reveal the glowing green escape bay.
        const float openSlide = clamp(gate.openAmount, 0.0f, 1.0f) * 0.85f;
        model = glm::translate(model, glm::vec3(openSlide, 0.0f, 0.0f));
    }
    return model;
}

glm::mat4 Renderer::computeDualConsoleModel(const glm::vec3& pos,
                                            const glm::vec3& facingDir) const noexcept {
    const glm::vec3 facing = (glm::length(facingDir) > 1e-4f)
        ? glm::normalize(facingDir)
        : glm::vec3(0.0f, 0.0f, 1.0f);
    const float yaw = std::atan2(facing.x, facing.z);
    glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
    model = glm::rotate(model, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
    return model;
}

void Renderer::prepareMonstersForFrame(const GameSession& session) {
    m_frameMonsters.clear();
    const auto& monsters = session.monsters().monsters();
    m_frameMonsters.reserve(monsters.size());

    const bool isJumpscare = (session.state() == GameState::Jumpscare) ||
                             (session.isCoop() && session.isLocalCoopJumpscareActive());
    const int jumpscareId = session.jumpscareMonsterId();
    const float jumpscareProg = session.jumpscareProgress();

    for (const auto& m : monsters) {
        if (!m.active) {
            continue;
        }
        CachedMonsterRender cached;
        cached.monsterId = m.id;
        cached.type = m.type;
        cached.state = m.state;
        cached.alertIntensity = m.alertIntensity;
        cached.mimicDisguised = (m.type == MonsterType::Mimic) && m.mimicDisguised;
        cached.mimicFlashlightOn = (m.type == MonsterType::Mimic) && m.mimicDisguised && m.mimicFlashlightOn;

        glm::mat4 root = glm::translate(glm::mat4(1.0f), m.pos);
        root = glm::rotate(root, m.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        cached.rootTransform = root;

        MonsterPoseParams pose;
        pose.type = m.type;
        pose.state = m.state;
        pose.animPhase = m.animPhase;
        pose.headTwitch = m.headTwitch;
        pose.alertIntensity = m.alertIntensity;
        pose.isJumpscare = (isJumpscare && m.id == jumpscareId);
        pose.jumpscareProgress = jumpscareProg;
        pose.mimicDisguised = m.mimicDisguised;
        pose.mimicFlashlightOn = m.mimicFlashlightOn;
        pose.mimicDisguisePlayerId = m.mimicDisguisePlayerId;
        pose.mimicRevealProgress = m.mimicRevealProgress;
        pose.moveSpeed = std::hypot(m.vel.x, m.vel.z);
        if (cached.mimicDisguised && pose.moveSpeed < 0.05f && m.state == MonsterState::MimicLure) {
            // Smooth fallback when client snapshots only update position/animPhase without vel
            pose.moveSpeed = 2.6f;
        }

        glm::vec3 eyeLocal(0.0f, m.eyeHeight(), 0.25f);
        glm::vec3 flashLocalPos(-0.22f, 1.32f, 0.42f);
        glm::vec3 flashLocalDir(0.0f, 0.0f, 1.0f);
        cached.parts = BunkerMeshBuilder::buildMonsterParts(
            pose, &eyeLocal, &flashLocalPos, &flashLocalDir);
        cached.eyeWorldPos = glm::vec3(root * glm::vec4(eyeLocal, 1.0f));
        cached.flashlightWorldPos = glm::vec3(root * glm::vec4(flashLocalPos, 1.0f));
        cached.flashlightWorldDir = glm::normalize(glm::vec3(root * glm::vec4(flashLocalDir, 0.0f)));

        m_frameMonsters.push_back(std::move(cached));
    }
}

void Renderer::prepareRemotePartnerForFrame(const GameSession& session,
                                            float dt,
                                            bool hidePartnerMesh) {
    m_framePartner = CachedPartnerRender{};
    if (!session.isCoop() || session.state() == GameState::Title) {
        m_hasPrevRemotePos = false;
        return;
    }

    const Player& remote = session.remotePlayer();
    if (remote.isDeadSpectator()) {
        m_hasPrevRemotePos = false;
        return;
    }

    // Track horizontal speed smoothly from both velocity and position delta (for Client snapshot updates).
    float speed = std::hypot(remote.velocity().x, remote.velocity().z);
    if (m_hasPrevRemotePos && dt > 1e-4f) {
        const float deltaXZ = distXZ(remote.position(), m_prevRemotePos);
        if (deltaXZ < 2.5f) {
            speed = std::max(speed, deltaXZ / dt);
        }
    }
    m_prevRemotePos = remote.position();
    m_hasPrevRemotePos = true;

    const float speedBlend = 1.0f - std::exp(-12.0f * std::max(dt, 0.0f));
    m_remoteSmoothedSpeed = lerp(m_remoteSmoothedSpeed, clamp(speed, 0.0f, 7.5f), speedBlend);

    if (m_remoteSmoothedSpeed > 0.18f && !remote.isDowned() && !remote.inLocker()) {
        const float rate = remote.isSprinting() ? 10.5f : (remote.isCrouching() ? 5.5f : 7.5f);
        m_remoteAnimPhase += dt * rate;
    } else {
        m_remoteAnimPhase += dt * 1.4f;
    }
    if (m_remoteAnimPhase > TWO_PI * 100.0f) {
        m_remoteAnimPhase = std::fmod(m_remoteAnimPhase, TWO_PI);
    }

    if (remote.inLocker()) {
        return;
    }

    const glm::vec3 fwdXZ = remote.forwardDirXZ();
    const float meshYaw = std::atan2(fwdXZ.x, fwdXZ.z);
    glm::mat4 root = glm::translate(glm::mat4(1.0f), remote.position());
    root = glm::rotate(root, meshYaw, glm::vec3(0.0f, 1.0f, 0.0f));

    const bool remoteIsHost = (session.remotePlayerIndex() == 0);
    const float distressWave = 0.5f + 0.5f * std::sin(m_renderTime * 4.6f);
    const float distressPulse = distressWave * distressWave;

    SurvivorPoseParams pose;
    pose.suitTexture = remoteIsHost ? TextureId::SurvivorSuitHost : TextureId::SurvivorSuitClient;
    pose.accentColor = remoteIsHost ? COOP_HOST_GLOWSTICK_COLOR : COOP_CLIENT_GLOWSTICK_COLOR;
    pose.animPhase = m_remoteAnimPhase;
    pose.moveSpeed = m_remoteSmoothedSpeed;
    pose.pitch = remote.pitch();
    pose.headTwitch = 0.0f;
    pose.crouching = remote.isCrouching();
    pose.downed = remote.isDowned();
    pose.flashlightOn = remote.flashlightOn() && remote.battery() > 0.0f;
    pose.isMimicDisguise = false;
    pose.distressPulse = distressPulse;

    glm::vec3 flashLocalPos(-0.22f, 1.32f, 0.42f);
    glm::vec3 flashLocalDir(0.0f, 0.0f, 1.0f);
    m_framePartner.parts = BunkerMeshBuilder::buildSurvivorParts(pose, &flashLocalPos, &flashLocalDir);
    m_framePartner.visible = !hidePartnerMesh;
    m_framePartner.downed = remote.isDowned();
    m_framePartner.rootTransform = root;
    m_framePartner.distressPulse = distressPulse;
    m_framePartner.distressBeaconWorldPos = remote.position() + glm::vec3(0.0f, 0.42f, 0.0f);
    m_framePartner.flashlightOn = pose.flashlightOn;
    m_framePartner.flashlightIntensity = pose.flashlightOn
        ? (2.15f * clamp(remote.flashlightFlicker(), 0.12f, 1.0f))
        : 0.0f;
    m_framePartner.flashlightWorldPos = glm::vec3(root * glm::vec4(flashLocalPos, 1.0f));
    m_framePartner.flashlightWorldDir = glm::normalize(glm::vec3(root * glm::vec4(flashLocalDir, 0.0f)));
}

void Renderer::selectSecondarySpotlight(const GameSession& session,
                                        const std::vector<bool>& closedDoorMask,
                                        const glm::vec3& camPos,
                                        bool excludeRemotePartner) {
    m_spot2 = SecondarySpotLight{};
    if (!session.isCoop() || session.state() == GameState::Title) {
        return;
    }

    struct SpotCandidate {
        glm::vec3 pos{0.0f};
        glm::vec3 dir{0.0f, 0.0f, 1.0f};
        glm::vec3 color{1.0f};
        float intensity = 0.0f;
        bool isMimic = false;
    };

    std::vector<SpotCandidate> candidates;
    candidates.reserve(4);

    if (!excludeRemotePartner && m_framePartner.flashlightOn && m_framePartner.flashlightIntensity > 0.01f) {
        candidates.push_back(SpotCandidate{
            m_framePartner.flashlightWorldPos,
            m_framePartner.flashlightWorldDir,
            glm::vec3(1.0f, 0.94f, 0.84f), // Warm-white Co-op partner flashlight
            m_framePartner.flashlightIntensity,
            false
        });
    }

    for (const auto& cm : m_frameMonsters) {
        if (cm.type == MonsterType::Mimic && cm.mimicDisguised && cm.mimicFlashlightOn) {
            // Subtle eerie micro-flicker & sickly pale-greenish tint as fair Mimic tell.
            const float fWave = std::sin(m_renderTime * 17.3f + static_cast<float>(cm.monsterId) * 2.1f) *
                                std::sin(m_renderTime * 29.7f + static_cast<float>(cm.monsterId) * 1.3f);
            const float mimicFlicker = (fWave > 0.74f)
                ? 0.58f
                : (0.94f + 0.06f * std::sin(m_renderTime * 5.2f + static_cast<float>(cm.monsterId)));
            candidates.push_back(SpotCandidate{
                cm.flashlightWorldPos,
                cm.flashlightWorldDir,
                glm::vec3(0.84f, 1.00f, 0.78f), // Subtly sickly pale-greenish Mimic beam
                2.05f * mimicFlicker,
                true
            });
        }
    }

    float bestScore = -1.0f;
    for (const auto& cand : candidates) {
        const float dirLen = glm::length(cand.dir);
        if (dirLen < 1e-4f) {
            continue;
        }
        const glm::vec3 beamDir = cand.dir / dirLen;

        // Clamp beam reach to the first wall/door/floor/ceiling so unshadowed Spot2 never bleeds through walls!
        float beamHitDist = 18.0f;
        const float horizLen = std::hypot(beamDir.x, beamDir.z);
        if (horizLen > 0.08f) {
            const glm::vec3 dirXZ(beamDir.x / horizLen, 0.0f, beamDir.z / horizLen);
            const float xzDist = Pathfinder::raycastWallDistance(
                session.map(), closedDoorMask, cand.pos, dirXZ, 18.0f * horizLen);
            beamHitDist = std::min(beamHitDist, xzDist / horizLen);
        }
        if (beamDir.y < -0.05f && cand.pos.y > 0.06f) {
            beamHitDist = std::min(beamHitDist, (cand.pos.y - 0.06f) / (-beamDir.y));
        } else if (beamDir.y > 0.05f && cand.pos.y < WALL_HEIGHT - 0.06f) {
            beamHitDist = std::min(beamHitDist, (WALL_HEIGHT - 0.06f - cand.pos.y) / beamDir.y);
        }
        beamHitDist = clamp(beamHitDist, 0.25f, 18.0f);

        const glm::vec3 hitPos = cand.pos + beamDir * std::max(0.15f, beamHitDist - 0.22f);
        const glm::vec3 midPos = cand.pos + beamDir * (beamHitDist * 0.50f);

        const float distSource = glm::length(cand.pos - camPos);
        const float distHit = glm::length(hitPos - camPos);
        const float effectiveDist = std::min(distSource, distHit);
        if (effectiveDist > 26.0f) {
            continue;
        }

        // Visible if local viewer can see either the torch muzzle OR its beam sweeping around a corner!
        const bool losSource = Pathfinder::hasLineOfSight(session.map(), closedDoorMask, camPos, cand.pos);
        const bool losHit = Pathfinder::hasLineOfSight(session.map(), closedDoorMask, camPos, hitPos);
        const bool losMid = Pathfinder::hasLineOfSight(session.map(), closedDoorMask, camPos, midPos);
        if (!losSource && !losHit && !losMid) {
            continue;
        }

        const float score = (cand.intensity / (1.0f + 0.08f * effectiveDist)) + (losSource ? 0.35f : 0.0f);
        if (score > bestScore) {
            bestScore = score;
            m_spot2.enabled = true;
            m_spot2.pos = cand.pos;
            m_spot2.dir = beamDir;
            m_spot2.color = cand.color;
            m_spot2.intensity = cand.intensity;
            m_spot2.innerCos = std::cos(14.0f * DEG_TO_RAD);
            m_spot2.outerCos = std::cos(28.5f * DEG_TO_RAD);
            m_spot2.range = std::min(19.0f, beamHitDist + 0.45f);
            m_spot2.hasBouncePoint = true;
            m_spot2.bouncePos = glm::vec3(
                hitPos.x,
                clamp(hitPos.y, 0.28f, WALL_HEIGHT - 0.28f),
                hitPos.z);
            m_spot2.isMimic = cand.isMimic;
        }
    }
}

void Renderer::computeCeilingFlickers(const GameSession& session) {
    const auto& lights = session.map().ceilingLights;
    m_ceilingFlickerCache.resize(lights.size());
    const bool exitAlarm = session.interactables().exitGate().alarmActive;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        m_ceilingFlickerCache[i] = evalCeilingLightFlicker(lights[i], m_renderTime, exitAlarm);
        const RandomEventState& event = session.randomEvents().state();
        if (event.type == RandomEventType::Blackout &&
            session.map().getSector(worldToTile(lights[i].pos)) == event.sector) {
            m_ceilingFlickerCache[i] *= 0.04f;
        }
    }
}

void Renderer::collectPointLights(const GameSession& session,
                                  const glm::vec3& camPos,
                                  const glm::vec3& camForward) {
    m_activePointLights.clear();

    // 1. Jumpscare strobe light directly in front of the lunging monster's face!
    if (session.state() == GameState::Jumpscare ||
        (session.isCoop() && session.isLocalCoopJumpscareActive())) {
        const float strobeStep = std::fmod(m_renderTime * 24.0f, 1.0f);
        const bool whiteFlash = (strobeStep > 0.52f);
        const glm::vec3 strobeCol = whiteFlash
            ? glm::vec3(1.0f, 0.94f, 0.90f)
            : glm::vec3(1.0f, 0.14f, 0.08f);
        const float strobeAmp = whiteFlash ? 5.6f : 4.8f;
        m_activePointLights.push_back(PointLightData{
            camPos + camForward * 0.26f,
            strobeCol,
            6.0f,
            strobeAmp,
            -1000.0f
        });
    }

    // 2. Monster crimson optic eye / acoustic organ / revealed Mimic maw lights.
    for (const auto& cm : m_frameMonsters) {
        const float d = glm::length(cm.eyeWorldPos - camPos);
        if (cm.type == MonsterType::Sentinel) {
            const bool aggressive = (cm.state == MonsterState::Chase || cm.state == MonsterState::Alert);
            m_activePointLights.push_back(PointLightData{
                cm.eyeWorldPos,
                glm::vec3(1.0f, 0.10f, 0.06f),
                aggressive ? 8.0f : 6.4f,
                1.85f + 0.95f * cm.alertIntensity,
                d - 4.0f // Prioritize nearby monster eye light
            });
        } else if (cm.type == MonsterType::Mimic) {
            if (!cm.mimicDisguised) {
                const bool revealing = (cm.state == MonsterState::MimicReveal);
                const bool aggressive = revealing ||
                                        (cm.state == MonsterState::Chase || cm.state == MonsterState::BreakDoor);
                m_activePointLights.push_back(PointLightData{
                    cm.eyeWorldPos,
                    glm::vec3(1.0f, 0.08f, 0.12f),
                    aggressive ? 7.8f : 5.4f,
                    revealing ? 2.85f : (1.55f + 0.95f * cm.alertIntensity),
                    d - 3.8f
                });
            }
        } else if (cm.type == MonsterType::Listener &&
                   (cm.state == MonsterState::Chase || cm.state == MonsterState::Alert)) {
            m_activePointLights.push_back(PointLightData{
                cm.eyeWorldPos,
                glm::vec3(0.85f, 0.14f, 0.18f),
                3.2f,
                0.55f + 0.55f * cm.alertIntensity,
                d - 1.5f
            });
        }
    }

    // 2b. Co-op Remote Partner Downed distress beacon & 2nd spotlight corridor bounce spill.
    if (session.isCoop()) {
        if (m_framePartner.visible && m_framePartner.downed) {
            const float d = glm::length(m_framePartner.distressBeaconWorldPos - camPos);
            m_activePointLights.push_back(PointLightData{
                m_framePartner.distressBeaconWorldPos,
                glm::vec3(1.0f, 0.10f, 0.08f),
                8.8f,
                0.55f + 2.45f * m_framePartner.distressPulse,
                d - 4.8f // High priority so downed partner's red pulse stands out down a dark corridor
            });
        }

        if (m_spot2.enabled && m_spot2.intensity > 0.01f) {
            const float normInt = clamp(m_spot2.intensity / 2.15f, 0.2f, 1.25f);
            if (m_spot2.hasBouncePoint) {
                const float dBounce = glm::length(m_spot2.bouncePos - camPos);
                m_activePointLights.push_back(PointLightData{
                    m_spot2.bouncePos,
                    m_spot2.color,
                    6.8f,
                    1.05f * normInt,
                    dBounce - 3.6f
                });
            }
            const glm::vec3 muzzlePos = m_spot2.pos + m_spot2.dir * 0.16f;
            const float dMuzzle = glm::length(muzzlePos - camPos);
            m_activePointLights.push_back(PointLightData{
                muzzlePos,
                m_spot2.color,
                4.2f,
                0.55f * normInt,
                dMuzzle - 2.6f
            });
        }

        // Dual Console status indicator ambient spill lights (Exit & Supply Vault terminals).
        for (const auto& dc : session.interactables().dualConsoles()) {
            const glm::vec3 mid = (dc.posA + dc.posB) * 0.5f + glm::vec3(0.0f, 1.32f, 0.0f);
            const float d = glm::length(mid - camPos);
            if (d > 20.0f) {
                continue;
            }
            glm::vec3 col(0.95f, 0.18f, 0.12f);
            float intensity = 0.85f;
            if (dc.unlocked) {
                col = glm::vec3(0.18f, 1.0f, 0.44f);
                intensity = 1.45f;
            } else if (dc.soloOverrideActive || dc.consoleAActive || dc.consoleBActive) {
                const float pulse = 0.65f + 0.35f * std::sin(m_renderTime * 9.0f);
                col = glm::vec3(1.0f, 0.68f, 0.14f);
                intensity = 1.65f * pulse;
            } else if (dc.isExit && session.coresCollected() < session.coresRequired()) {
                col = glm::vec3(0.85f, 0.12f, 0.10f);
                intensity = 0.55f;
            }
            m_activePointLights.push_back(PointLightData{
                mid,
                col,
                5.8f,
                intensity,
                d - 1.2f
            });
        }
    }

    // 3. Dropped Glowsticks (Host neon-green, Client warm-amber, unstable flicker on Mimic fakes!).
    for (std::size_t i = 0; i < session.interactables().glowsticks().size(); ++i) {
        const auto& gs = session.interactables().glowsticks()[i];
        if (gs.kind == ProjectileKind::Flashbang ||
            (gs.kind == ProjectileKind::Decoy && std::fmod(gs.age, 0.9f) >= 0.2f)) {
            continue; // gadgets give no steady light; the decoy blinks
        }
        const glm::vec3 lPos = gs.pos + glm::vec3(0.0f, 0.18f, 0.0f);
        const float d = glm::length(lPos - camPos);
        float shimmer = 0.94f + 0.06f * std::sin(m_renderTime * 5.0f + static_cast<float>(i) * 1.9f);
        if (gs.isFakeMimic) {
            const float t = m_renderTime * 11.5f + static_cast<float>(gs.id) * 2.37f;
            const float w = std::sin(t) * std::sin(t * 2.71f + 0.9f);
            shimmer = (w > 0.58f) ? 0.24f : (0.80f + 0.20f * std::sin(t * 0.55f));
        }
        m_activePointLights.push_back(PointLightData{
            lPos,
            gs.color,
            8.2f,
            2.30f * shimmer,
            d - 3.0f
        });
    }

    // 4. Uncollected Energy Cores (pulsing electric cyan glow).
    for (const auto& p : session.interactables().pickups()) {
        if (p.collected || p.type != ItemType::EnergyCore) {
            continue;
        }
        const glm::vec3 lPos = p.worldPos + glm::vec3(0.0f, 1.18f, 0.0f);
        const float d = glm::length(lPos - camPos);
        const float pulse = 0.80f + 0.20f * std::sin(m_renderTime * 3.1f + p.bobPhase);
        m_activePointLights.push_back(PointLightData{
            lPos,
            glm::vec3(0.16f, 0.88f, 1.0f),
            7.4f,
            1.95f * pulse,
            d - 2.0f
        });
    }

    // 5. Exit Airlock status beacon (red when locked, pulsing bright green when unlocked!).
    {
        const auto& gate = session.interactables().exitGate();
        const glm::vec3 facing = (glm::length(gate.facingDir) > 1e-4f)
            ? glm::normalize(gate.facingDir)
            : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 beaconPos = gate.worldPos - facing * (TILE_SIZE * 0.5f - 0.55f) + glm::vec3(0.0f, 2.20f, 0.0f);
        const float d = glm::length(beaconPos - camPos);
        if (gate.unlocked) {
            const float pulse = 0.65f + 0.35f * (0.5f + 0.5f * std::sin(m_renderTime * 5.4f));
            m_activePointLights.push_back(PointLightData{
                beaconPos,
                glm::vec3(0.18f, 1.0f, 0.44f),
                10.5f,
                2.80f * pulse,
                d - 3.5f
            });
        } else {
            m_activePointLights.push_back(PointLightData{
                beaconPos,
                glm::vec3(0.95f, 0.14f, 0.10f),
                7.0f,
                1.50f,
                d - 1.0f
            });
        }
    }

    // 6. Ceiling lights & flickering emergency junction lights.
    const auto& ceilingLights = session.map().ceilingLights;
    for (std::size_t i = 0; i < ceilingLights.size(); ++i) {
        const auto& cl = ceilingLights[i];
        const float flicker = (i < m_ceilingFlickerCache.size()) ? m_ceilingFlickerCache[i] : 1.0f;
        const float effIntensity = cl.intensity * 1.55f * flicker;
        if (effIntensity <= 0.02f) {
            continue;
        }
        const glm::vec3 lPos(cl.pos.x, cl.pos.y - 0.16f, cl.pos.z);
        const float d = glm::length(lPos - camPos);
        if (d > 24.0f) {
            continue;
        }
        m_activePointLights.push_back(PointLightData{
            lPos,
            cl.color,
            cl.isEmergency ? 9.2f : 8.2f,
            effIntensity,
            d
        });
    }

    // Sort closest/highest-priority lights first and keep up to MAX_DYNAMIC_POINT_LIGHTS (16).
    std::sort(m_activePointLights.begin(), m_activePointLights.end(),
              [](const PointLightData& a, const PointLightData& b) {
                  return a.sortScore < b.sortScore;
              });

    if (static_cast<int>(m_activePointLights.size()) > MAX_DYNAMIC_POINT_LIGHTS) {
        m_activePointLights.resize(static_cast<std::size_t>(MAX_DYNAMIC_POINT_LIGHTS));
    }
    m_lastActivePointLightCount = static_cast<int>(m_activePointLights.size());
}

void Renderer::drawShadowMesh(const Mesh& mesh, const glm::mat4& model) const {
    if (!mesh.valid()) {
        return;
    }
    m_shadowShader.setMat4("uModel", model);
    mesh.draw();
}

void Renderer::drawLitMesh(const Mesh& mesh,
                           TextureId texture,
                           const glm::mat4& model,
                           const glm::vec3& tint,
                           const glm::vec3& emissive) const {
    if (!mesh.valid()) {
        return;
    }
    const std::size_t texIdx = static_cast<std::size_t>(texture);
    const GLuint glTex = (texIdx < TEXTURE_COUNT) ? m_textures[texIdx] : m_textures[0];

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, glTex);

    const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(model)));
    m_sceneShader.setMat4("uModel", model);
    m_sceneShader.setMat3("uNormalMatrix", normalMat);
    m_sceneShader.setVec3("uTint", tint);
    m_sceneShader.setVec3("uEmissive", emissive);

    mesh.draw();
}

void Renderer::renderShadowPass(const GameSession& session,
                                const glm::mat4& lightSpaceMatrix,
                                int hiddenLockerId) {
    m_postProcess.beginShadowPass();
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);

    m_shadowShader.use();
    m_shadowShader.setMat4("uLightSpaceMatrix", lightSpaceMatrix);

    const glm::mat4 identity(1.0f);

    // Static bunker geometry (walls, pillars, server racks, doorframes).
    // Skip alpha-cutout flat decals (graffiti, scratches, oil stains) so they never cast opaque shadow boxes.
    for (const auto& batch : m_staticBatches) {
        if (textureUsesAlphaCutout(batch.texture)) {
            continue;
        }
        drawShadowMesh(batch.mesh, identity);
    }

    // Wall-mounted broken lore CRT terminals cast crisp shadows in the flashlight beam.
    for (const auto& clue : session.map().loreClues) {
        if (clue.propType == LorePropType::BrokenTerminal) {
            glm::mat4 termModel = glm::translate(glm::mat4(1.0f), clue.pos);
            termModel = glm::rotate(termModel, clue.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
            drawShadowMesh(m_brokenTerminalMesh, termModel);
        }
    }

    // Security blast doors & Co-op Supply Vault doors.
    for (const auto& door : session.interactables().doors()) {
        drawShadowMesh(door.isVaultDoor ? m_vaultDoorMesh : m_doorMesh, computeDoorModel(door));
    }

    // Co-op Dual Console security terminal pedestals.
    for (const auto& dc : session.interactables().dualConsoles()) {
        drawShadowMesh(m_dualConsoleMesh, computeDualConsoleModel(dc.posA, dc.facingA));
        drawShadowMesh(m_dualConsoleMesh, computeDualConsoleModel(dc.posB, dc.facingB));
    }

    // Exit airlock gate.
    drawShadowMesh(m_exitGateMesh, computeExitGateModel(session.interactables().exitGate()));

    // Hiding lockers (skip occupied viewer locker so nothing clips near flashlight).
    for (const auto& locker : session.interactables().lockers()) {
        if (hiddenLockerId >= 0 && locker.id == hiddenLockerId) {
            continue;
        }
        const float yaw = std::atan2(locker.facingDir.x, locker.facingDir.z);
        glm::mat4 base = glm::translate(glm::mat4(1.0f), locker.worldPos);
        base = glm::rotate(base, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        drawShadowMesh(m_lockerBodyMesh, base);

        glm::mat4 doorMat = glm::translate(base, glm::vec3(-0.43f, 0.0f, 0.34f));
        doorMat = glm::rotate(doorMat, -locker.doorOpenAmount * (88.0f * DEG_TO_RAD), glm::vec3(0.0f, 1.0f, 0.0f));
        drawShadowMesh(m_lockerDoorMesh, doorMat);
    }

    // Energy core pedestals.
    for (const auto& p : session.interactables().pickups()) {
        if (p.type == ItemType::EnergyCore) {
            drawShadowMesh(m_corePedestalMesh, glm::translate(glm::mat4(1.0f), p.worldPos));
        }
    }

    // Remote Co-op partner articulated survivor casts shadows in corridors!
    if (m_framePartner.visible) {
        for (const auto& part : m_framePartner.parts) {
            const Mesh& mesh = part.useBoxMesh ? m_unitBoxMesh : m_energyCoreMesh;
            drawShadowMesh(mesh, m_framePartner.rootTransform * part.localTransform);
        }
    }

    // Articulated active monsters (incl. disguised/revealed Mimic) cast dramatic shadows!
    for (const auto& cm : m_frameMonsters) {
        for (const auto& part : cm.parts) {
            const Mesh& mesh = part.useBoxMesh ? m_unitBoxMesh : m_energyCoreMesh;
            drawShadowMesh(mesh, cm.rootTransform * part.localTransform);
        }
    }

    glDisable(GL_POLYGON_OFFSET_FILL);
    m_postProcess.endShadowPass();
}

void Renderer::renderScenePass(const GameSession& session,
                               const GameSettings& settings,
                               const glm::mat4& view,
                               const glm::mat4& proj,
                               const glm::vec3& camPos,
                               const glm::mat4& lightSpaceMatrix,
                               bool flashEnabled,
                               const glm::vec3& flashPos,
                               const glm::vec3& flashDir,
                               float flashIntensity,
                               int hiddenLockerId) {
    m_postProcess.beginScenePass();
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    m_sceneShader.use();
    m_sceneShader.setMat4("uView", view);
    m_sceneShader.setMat4("uProj", proj);
    m_sceneShader.setMat4("uLightSpaceMatrix", lightSpaceMatrix);
    m_sceneShader.setBool("uVertexSnap", settings.ps1VertexSnap);

    // Snap grid proportional to low-res FBO (subtle retro PS1 wobble without ruining signage).
    const glm::vec2 snapGrid(
        static_cast<float>(std::max(160, m_postProcess.lowResWidth() / 2)),
        static_cast<float>(std::max(90, m_postProcess.lowResHeight() / 2)));
    m_sceneShader.setVec2("uSnapGrid", snapGrid);

    m_sceneShader.setInt("uDiffuseTex", 0);
    m_sceneShader.setInt("uShadowMap", 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_postProcess.shadowDepthTex());

    const BalanceProfile& balance = session.balanceProfile();
    const bool isTitleScene = (session.state() == GameState::Title);
    const Player& localPl = session.localPlayer();
    const Player& remotePl = session.remotePlayer();
    const bool spectatingPartner = session.isCoop() &&
                                   session.state() != GameState::Jumpscare &&
                                   localPl.lifeState() == PlayerLifeState::DeadSpectator &&
                                   remotePl.lifeState() != PlayerLifeState::DeadSpectator;
    const Player& flashOwner = spectatingPartner ? remotePl : localPl;
    const bool emergencyLight = !isTitleScene && flashEnabled && flashOwner.emergencyLightActive();

    m_sceneShader.setVec3("uCameraPos", camPos);
    m_sceneShader.setVec3("uAmbientColor", balance.ambientColor);
    m_sceneShader.setVec3("uFogColor", glm::vec3(0.010f, 0.012f, 0.014f));
    m_sceneShader.setFloat("uFogDensity", balance.fogDensity);

    glm::vec4 blackoutRect(1.0f, 1.0f, -1.0f, -1.0f); // empty
    const RandomEventState& event = session.randomEvents().state();
    if (event.type == RandomEventType::Blackout) {
        const BunkerMap& map = session.map();
        blackoutRect = glm::vec4(1e9f, 1e9f, -1e9f, -1e9f);
        for (int gz = 0; gz < map.height; ++gz) {
            for (int gx = 0; gx < map.width; ++gx) {
                if (map.getSector(gx, gz) != event.sector) {
                    continue;
                }
                blackoutRect.x = std::min(blackoutRect.x, static_cast<float>(gx) * TILE_SIZE);
                blackoutRect.y = std::min(blackoutRect.y, static_cast<float>(gz) * TILE_SIZE);
                blackoutRect.z = std::max(blackoutRect.z, static_cast<float>(gx + 1) * TILE_SIZE);
                blackoutRect.w = std::max(blackoutRect.w, static_cast<float>(gz + 1) * TILE_SIZE);
            }
        }
    }
    m_sceneShader.setVec4("uBlackoutRect", blackoutRect);

    // Flashlight Spotlight uniforms (warm-amber dim emergency light at 0% battery on Easy / Normal).
    m_sceneShader.setBool("uFlashlightEnabled", flashEnabled);
    m_sceneShader.setVec3("uFlashPos", flashPos);
    m_sceneShader.setVec3("uFlashDir", flashDir);
    m_sceneShader.setVec3("uFlashColor",
                          emergencyLight ? glm::vec3(1.0f, 0.62f, 0.36f)
                                         : glm::vec3(1.0f, 0.96f, 0.88f));
    m_sceneShader.setFloat("uFlashIntensity", flashIntensity);
    m_sceneShader.setFloat("uFlashInnerCos", std::cos(balance.flashInnerDeg * DEG_TO_RAD));
    m_sceneShader.setFloat("uFlashOuterCos", std::cos(balance.flashOuterDeg * DEG_TO_RAD));
    m_sceneShader.setFloat("uFlashRange",
                           emergencyLight ? balance.emergencyLightRange : balance.flashRange);
    m_sceneShader.setFloat("uShadowTexelSize",
                           1.0f / static_cast<float>(std::max(1, m_postProcess.shadowSize())));

    // 2nd Dynamic Spotlight uniforms (Co-op partner or disguised Mimic UNIT-09 flashlight).
    m_sceneShader.setBool("uSpot2Enabled", m_spot2.enabled);
    m_sceneShader.setVec3("uSpot2Pos", m_spot2.pos);
    m_sceneShader.setVec3("uSpot2Dir", m_spot2.dir);
    m_sceneShader.setVec3("uSpot2Color", m_spot2.color);
    m_sceneShader.setFloat("uSpot2Intensity", m_spot2.enabled ? m_spot2.intensity : 0.0f);
    m_sceneShader.setFloat("uSpot2InnerCos", m_spot2.innerCos);
    m_sceneShader.setFloat("uSpot2OuterCos", m_spot2.outerCos);
    m_sceneShader.setFloat("uSpot2Range", m_spot2.range);

    // Upload sorted dynamic point lights (up to 16).
    const int lightCount = static_cast<int>(m_activePointLights.size());
    m_sceneShader.setInt("uPointLightCount", lightCount);
    if (lightCount > 0) {
        std::array<glm::vec3, MAX_DYNAMIC_POINT_LIGHTS> positions{};
        std::array<glm::vec3, MAX_DYNAMIC_POINT_LIGHTS> colors{};
        std::array<float, MAX_DYNAMIC_POINT_LIGHTS> radii{};
        std::array<float, MAX_DYNAMIC_POINT_LIGHTS> intensities{};

        for (int i = 0; i < lightCount; ++i) {
            const auto& pl = m_activePointLights[static_cast<std::size_t>(i)];
            positions[static_cast<std::size_t>(i)] = pl.pos;
            colors[static_cast<std::size_t>(i)] = pl.color;
            radii[static_cast<std::size_t>(i)] = pl.radius;
            intensities[static_cast<std::size_t>(i)] = pl.intensity;
        }

        m_sceneShader.setVec3Array("uPointLightPos[0]", positions.data(), lightCount);
        m_sceneShader.setVec3Array("uPointLightColor[0]", colors.data(), lightCount);
        m_sceneShader.setFloatArray("uPointLightRadius[0]", radii.data(), lightCount);
        m_sceneShader.setFloatArray("uPointLightIntensity[0]", intensities.data(), lightCount);
    }

    const glm::mat4 identity(1.0f);

    // 1. Static bunker batches (walls, floors, ceilings, pipes, racks, pillars, signs).
    for (const auto& batch : m_staticBatches) {
        // Give sector & exit signs a tiny emissive lift so codes stay faintly legible in dim light.
        glm::vec3 batchEmissive(0.0f);
        if (batch.texture == TextureId::SignExit) {
            batchEmissive = session.interactables().exitGate().unlocked
                ? glm::vec3(0.08f, 0.35f, 0.14f)
                : glm::vec3(0.16f, 0.04f, 0.04f);
        } else if (batch.texture == TextureId::SignSectorA ||
                   batch.texture == TextureId::SignSectorB ||
                   batch.texture == TextureId::SignSectorC ||
                   batch.texture == TextureId::SignSectorD) {
            batchEmissive = glm::vec3(0.03f, 0.035f, 0.035f);
        }
        drawLitMesh(batch.mesh, batch.texture, identity, glm::vec3(1.0f), batchEmissive);
    }

    // 2. Security Blast Doors & Co-op Supply Vault Doors.
    for (const auto& door : session.interactables().doors()) {
        const glm::mat4 doorModel = computeDoorModel(door);
        if (door.isVaultDoor) {
            drawLitMesh(m_vaultDoorMesh, TextureId::VaultDoorMetal, doorModel);
            const glm::vec3 stripCol = door.vaultUnlocked
                ? glm::vec3(0.20f, 1.00f, 0.45f)
                : glm::vec3(1.00f, 0.14f, 0.10f);
            const glm::vec3 stripEmissive = door.vaultUnlocked
                ? glm::vec3(0.24f, 1.80f, 0.55f)
                : glm::vec3(1.55f, 0.12f, 0.08f);
            for (float faceSign : {-1.0f, 1.0f}) {
                glm::mat4 stripMat = glm::translate(doorModel, glm::vec3(0.0f, 1.90f, faceSign * 0.21f));
                stripMat = glm::scale(stripMat, glm::vec3(1.32f, 0.09f, 0.045f));
                drawLitMesh(m_unitBoxMesh, TextureId::CoreCrystal, stripMat, stripCol, stripEmissive);
            }
        } else {
            drawLitMesh(m_doorMesh, TextureId::DoorMetal, doorModel);
        }
    }

    // 2b. Co-op Dual Consoles (Exit Airlock & Supply Vault dual security terminals).
    for (const auto& dc : session.interactables().dualConsoles()) {
        const bool exitCoresMissing = dc.isExit && (session.coresCollected() < session.coresRequired());
        for (int side = 0; side < 2; ++side) {
            const bool isA = (side == 0);
            const glm::vec3& cPos = isA ? dc.posA : dc.posB;
            const glm::vec3& cFacing = isA ? dc.facingA : dc.facingB;
            const bool thisActive = isA ? dc.consoleAActive : dc.consoleBActive;
            const bool anyActive = dc.consoleAActive || dc.consoleBActive;

            const glm::mat4 consoleMat = computeDualConsoleModel(cPos, cFacing);
            drawLitMesh(m_dualConsoleMesh, TextureId::DualConsolePanel, consoleMat);

            // Dynamic status color: green = unlocked, pulsing amber = active / solo override, red = locked.
            glm::vec3 statusCol(0.95f, 0.18f, 0.12f);
            glm::vec3 statusEmissive(1.35f, 0.14f, 0.10f);
            if (dc.unlocked) {
                statusCol = glm::vec3(0.18f, 1.0f, 0.44f);
                statusEmissive = statusCol * 2.15f;
            } else if (dc.soloOverrideActive) {
                const float pulse = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(m_renderTime * 12.0f));
                statusCol = glm::vec3(1.0f, 0.62f, 0.10f);
                statusEmissive = statusCol * (2.25f * pulse);
            } else if (thisActive) {
                const float pulse = 0.78f + 0.22f * std::sin(m_renderTime * 8.0f);
                statusCol = glm::vec3(1.0f, 0.78f, 0.18f);
                statusEmissive = statusCol * (2.10f * pulse);
            } else if (anyActive) {
                // Paired console is active -> fast amber blink invites the other player to sync!
                const float blink = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(m_renderTime * 10.5f));
                statusCol = glm::vec3(1.0f, 0.58f, 0.12f);
                statusEmissive = statusCol * (1.95f * blink);
            } else if (exitCoresMissing) {
                statusCol = glm::vec3(0.85f, 0.12f, 0.10f);
                statusEmissive = statusCol * 0.85f;
            } else {
                const float idlePulse = 0.80f + 0.20f * std::sin(m_renderTime * 3.0f);
                statusCol = glm::vec3(0.95f, 0.18f, 0.12f);
                statusEmissive = statusCol * (1.40f * idlePulse);
            }

            // Glowing upper status LED bar across top edge of console hood.
            glm::mat4 ledBar = glm::translate(consoleMat, glm::vec3(0.0f, 1.225f, -0.02f));
            ledBar = glm::scale(ledBar, glm::vec3(0.58f, 0.06f, 0.06f));
            drawLitMesh(m_unitBoxMesh, TextureId::CoreCrystal, ledBar, statusCol, statusEmissive);

            // Subtle glowing biometric hand-scanner pad accent on slanted face.
            glm::mat4 padMat = glm::translate(consoleMat, glm::vec3(-0.08f, 1.07f, 0.135f));
            padMat = glm::rotate(padMat, -0.58f, glm::vec3(1.0f, 0.0f, 0.0f));
            padMat = glm::scale(padMat, glm::vec3(0.24f, 0.22f, 0.015f));
            drawLitMesh(m_unitBoxMesh, TextureId::CoreCrystal, padMat, statusCol, statusEmissive * 0.42f);
        }
    }

    // 3. Exit Airlock Gate + Core Status LED Strip.
    {
        const auto& gate = session.interactables().exitGate();
        const TextureId gateTex = gate.unlocked ? TextureId::ExitGateOpen : TextureId::ExitGateLocked;
        const glm::vec3 gateEmissive = gate.unlocked
            ? glm::vec3(0.04f, 0.22f, 0.09f)
            : glm::vec3(0.14f, 0.02f, 0.02f);
        drawLitMesh(m_exitGateMesh, gateTex, computeExitGateModel(gate), glm::vec3(1.0f), gateEmissive);

        // Glowing emerald escape backing plate behind sliding airlock when unlocked.
        const glm::vec3 facing = (glm::length(gate.facingDir) > 1e-4f)
            ? glm::normalize(gate.facingDir)
            : glm::vec3(1.0f, 0.0f, 0.0f);
        const float yaw = std::atan2(facing.x, facing.z);
        glm::mat4 frameBase = glm::translate(glm::mat4(1.0f),
                                             gate.worldPos - facing * (TILE_SIZE * 0.5f - 0.05f));
        frameBase = glm::rotate(frameBase, yaw, glm::vec3(0.0f, 1.0f, 0.0f));

        if (gate.unlocked && gate.openAmount > 0.02f) {
            const float pulse = 0.75f + 0.25f * std::sin(m_renderTime * 5.4f);
            glm::mat4 portalMat = glm::translate(frameBase, glm::vec3(0.0f, 1.15f, 0.01f));
            portalMat = glm::scale(portalMat, glm::vec3(2.24f, 2.22f, 0.04f));
            drawLitMesh(m_unitBoxMesh, TextureId::Glowstick, portalMat,
                        glm::vec3(0.25f, 1.0f, 0.45f),
                        glm::vec3(0.22f, 1.35f, 0.52f) * pulse);
        }

        // Core progress status LEDs lined across the top of the airlock frame.
        const int totalLeds = std::max(1, gate.coresRequired);
        const float ledSpacing = 0.28f;
        const float startX = -0.5f * static_cast<float>(totalLeds - 1) * ledSpacing;
        for (int i = 0; i < totalLeds; ++i) {
            const bool lit = (i < gate.coresCollected);
            glm::mat4 ledMat = glm::translate(frameBase, glm::vec3(startX + static_cast<float>(i) * ledSpacing, 2.34f, 0.14f));
            ledMat = glm::scale(ledMat, glm::vec3(0.16f, 0.08f, 0.06f));
            const glm::vec3 ledCol = lit
                ? (gate.unlocked ? glm::vec3(0.20f, 1.0f, 0.45f) : glm::vec3(0.20f, 0.92f, 1.0f))
                : glm::vec3(0.85f, 0.12f, 0.10f);
            const glm::vec3 ledEmissive = lit ? (ledCol * 1.9f) : (ledCol * 0.45f);
            drawLitMesh(m_unitBoxMesh, TextureId::CoreCrystal, ledMat, ledCol, ledEmissive);
        }
    }

    // 4. Hiding Lockers (skip viewer's currently occupied locker to avoid interior near-clipping).
    for (const auto& locker : session.interactables().lockers()) {
        if (hiddenLockerId >= 0 && locker.id == hiddenLockerId) {
            continue;
        }
        const float yaw = std::atan2(locker.facingDir.x, locker.facingDir.z);
        glm::mat4 base = glm::translate(glm::mat4(1.0f), locker.worldPos);
        base = glm::rotate(base, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        drawLitMesh(m_lockerBodyMesh, TextureId::LockerSide, base);

        glm::mat4 doorMat = glm::translate(base, glm::vec3(-0.43f, 0.0f, 0.34f));
        doorMat = glm::rotate(doorMat, -locker.doorOpenAmount * (88.0f * DEG_TO_RAD), glm::vec3(0.0f, 1.0f, 0.0f));
        drawLitMesh(m_lockerDoorMesh, TextureId::LockerFront, doorMat);
    }

    // 5. Ceiling Light Fixtures & Real-Time Flickering Emissive Bulbs.
    const auto& ceilingLights = session.map().ceilingLights;
    for (std::size_t i = 0; i < ceilingLights.size(); ++i) {
        const auto& cl = ceilingLights[i];
        const float flicker = (i < m_ceilingFlickerCache.size()) ? m_ceilingFlickerCache[i] : 1.0f;
        glm::mat4 lampModel = glm::translate(glm::mat4(1.0f), glm::vec3(cl.pos.x, WALL_HEIGHT, cl.pos.z));
        drawLitMesh(m_lampFixtureMesh, TextureId::LockerSide, lampModel);

        const glm::vec3 bulbEmissive = cl.color * (0.12f + 1.85f * flicker * cl.intensity);
        drawLitMesh(m_lampBulbMesh, TextureId::Glowstick, lampModel, cl.color, bulbEmissive);
    }

    // 6. Pickups: Energy Cores (+ permanent pedestals), Batteries, Glowstick Packs.
    for (const auto& p : session.interactables().pickups()) {
        if (p.type == ItemType::EnergyCore) {
            // Pedestal remains visible after extraction as a spatial landmark.
            drawLitMesh(m_corePedestalMesh, TextureId::LockerSide, glm::translate(glm::mat4(1.0f), p.worldPos));
            if (!p.collected) {
                const float bob = std::sin(m_renderTime * 2.5f + p.bobPhase) * 0.09f;
                const float spin = m_renderTime * 1.45f + p.bobPhase;
                const float pulse = 0.78f + 0.22f * std::sin(m_renderTime * 3.4f + p.bobPhase);

                glm::mat4 coreModel = glm::translate(glm::mat4(1.0f),
                                                     p.worldPos + glm::vec3(0.0f, 1.12f + bob, 0.0f));
                coreModel = glm::rotate(coreModel, spin, glm::vec3(0.0f, 1.0f, 0.0f));
                coreModel = glm::rotate(coreModel, 0.22f * std::sin(m_renderTime * 1.7f + p.bobPhase),
                                        glm::vec3(1.0f, 0.0f, 0.0f));
                drawLitMesh(m_energyCoreMesh, TextureId::CoreCrystal, coreModel,
                            glm::vec3(1.0f), glm::vec3(0.20f, 0.92f, 1.10f) * pulse);
            }
        } else if (!p.collected && p.type == ItemType::Battery) {
            const float bob = std::sin(m_renderTime * 2.2f + p.bobPhase) * 0.035f;
            glm::mat4 batModel = glm::translate(glm::mat4(1.0f),
                                                p.worldPos + glm::vec3(0.0f, 0.08f + bob, 0.0f));
            batModel = glm::rotate(batModel, m_renderTime * 0.9f + p.bobPhase, glm::vec3(0.0f, 1.0f, 0.0f));
            drawLitMesh(m_batteryMesh, TextureId::BatteryPack, batModel,
                        glm::vec3(1.0f), glm::vec3(0.16f, 0.13f, 0.04f));
        } else if (!p.collected && p.type == ItemType::GlowstickPack) {
            const float bob = std::sin(m_renderTime * 2.4f + p.bobPhase) * 0.035f;
            glm::mat4 packBase = glm::translate(glm::mat4(1.0f),
                                                p.worldPos + glm::vec3(0.0f, 0.14f + bob, 0.0f));
            packBase = glm::rotate(packBase, m_renderTime * 0.85f + p.bobPhase, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::vec3 packEmissive(0.22f, 0.92f, 0.44f);
            for (int k = -1; k <= 1; ++k) {
                glm::mat4 stickMat = glm::translate(packBase, glm::vec3(0.0f, 0.0f, static_cast<float>(k) * 0.06f));
                stickMat = glm::rotate(stickMat, static_cast<float>(k) * 0.18f, glm::vec3(0.0f, 1.0f, 0.0f));
                drawLitMesh(m_glowstickMesh, TextureId::Glowstick, stickMat,
                            glm::vec3(0.65f, 1.0f, 0.72f), packEmissive);
            }
        }
    }

    // 6b. Gadget pickups reuse the battery mesh with distinct tints (decoy orange, flashbang steel).
    for (const auto& p : session.interactables().pickups()) {
        if (p.collected || (p.type != ItemType::NoiseDecoy && p.type != ItemType::Flashbang)) {
            continue;
        }
        const bool decoy = (p.type == ItemType::NoiseDecoy);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), p.worldPos + glm::vec3(0.0f, 0.10f, 0.0f));
        model = glm::rotate(model, m_renderTime * 0.8f + p.bobPhase, glm::vec3(0.0f, 1.0f, 0.0f));
        model = glm::scale(model, decoy ? glm::vec3(1.5f, 0.8f, 1.5f) : glm::vec3(0.8f, 1.4f, 0.8f));
        drawLitMesh(m_batteryMesh, TextureId::LockerSide, model,
                    decoy ? glm::vec3(1.0f, 0.45f, 0.15f) : glm::vec3(0.70f, 0.75f, 0.85f),
                    decoy ? glm::vec3(0.30f, 0.08f, 0.01f) : glm::vec3(0.08f, 0.10f, 0.14f));
    }

    // 7. Active Dropped Glowsticks resting/bouncing on the bunker floor.
    for (std::size_t i = 0; i < session.interactables().glowsticks().size(); ++i) {
        const auto& gs = session.interactables().glowsticks()[i];
        const float restingY = std::max(0.026f, gs.pos.y - 0.032f);
        const float yaw = static_cast<float>(i) * 1.73f + (gs.settled ? 0.0f : gs.age * 7.5f);
        const float pitch = gs.settled ? 0.0f : (gs.age * 5.2f);

        float fakeFlicker = 1.0f;
        if (gs.isFakeMimic) {
            const float t = m_renderTime * 11.5f + static_cast<float>(gs.id) * 2.37f;
            const float w = std::sin(t) * std::sin(t * 2.71f + 0.9f);
            fakeFlicker = (w > 0.58f) ? 0.24f : (0.80f + 0.20f * std::sin(t * 0.55f));
        }

        glm::mat4 gsModel = glm::translate(glm::mat4(1.0f), glm::vec3(gs.pos.x, restingY, gs.pos.z));
        gsModel = glm::rotate(gsModel, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        gsModel = glm::rotate(gsModel, pitch, glm::vec3(0.0f, 0.0f, 1.0f));
        if (gs.kind != ProjectileKind::Glowstick) {
            const bool blink = gs.kind == ProjectileKind::Decoy && gs.settled &&
                               std::fmod(gs.age, 0.9f) < 0.2f;
            drawLitMesh(m_batteryMesh, TextureId::LockerSide,
                        glm::scale(gsModel, glm::vec3(0.9f)), gs.color,
                        gs.color * (blink ? 1.6f : 0.12f));
            continue;
        }
        drawLitMesh(m_glowstickMesh, TextureId::Glowstick, gsModel,
                    gs.color, gs.color * (1.55f * fakeFlicker));
    }

    // 7a. Inspectable Environmental Lore Micro-Clue Props (BrokenTerminal, CassetteTape, IdBadge).
    //     (LockerScratch decals, wall graffiti, and visual Easter-egg props are batched in m_staticBatches.)
    for (const auto& clue : session.map().loreClues) {
        glm::mat4 clueModel = glm::translate(glm::mat4(1.0f), clue.pos);
        clueModel = glm::rotate(clueModel, clue.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

        switch (clue.propType) {
            case LorePropType::BrokenTerminal: {
                drawLitMesh(m_brokenTerminalMesh, TextureId::LockerSide, clueModel);

                // Subtle phosphor CRT glitch sputter (emissive screen tint only; zero dynamic point light!)
                const float fPhase = static_cast<float>(clue.id) * 2.17f;
                const float stutter = std::sin(m_renderTime * 15.7f + fPhase) *
                                      std::sin(m_renderTime * 27.3f + fPhase * 1.4f);
                const float crtFlicker = (stutter > 0.68f)
                    ? 0.08f
                    : (0.56f + 0.16f * std::sin(m_renderTime * 5.2f + fPhase));
                const glm::vec3 screenEmissive = ((clue.id % 2) == 0)
                    ? (glm::vec3(0.10f, 0.34f, 0.24f) * crtFlicker)
                    : (glm::vec3(0.36f, 0.22f, 0.06f) * crtFlicker);
                drawLitMesh(m_brokenTerminalScreenMesh, TextureId::LoreBrokenTerminal,
                            clueModel, glm::vec3(1.0f), screenEmissive);
                break;
            }
            case LorePropType::CassetteTape:
                drawLitMesh(m_cassetteTapeMesh, TextureId::LoreCassetteTape, clueModel);
                break;
            case LorePropType::IdBadge:
                drawLitMesh(m_idBadgeMesh, TextureId::LoreIdBadge, clueModel);
                break;
            case LorePropType::LockerScratch:
                break;
        }
    }

    // 7b. Remote Co-op Partner articulated 3D Survivor mesh (Host or Client suit).
    if (m_framePartner.visible) {
        for (const auto& part : m_framePartner.parts) {
            const Mesh& mesh = part.useBoxMesh ? m_unitBoxMesh : m_energyCoreMesh;
            drawLitMesh(mesh,
                        part.texture,
                        m_framePartner.rootTransform * part.localTransform,
                        part.tint,
                        part.emissive);
        }
    }

    // 8. Articulated 3D Horror Monsters (Sentinel "UNIT-01", Listener "SUBJECT-04", Mimic "UNIT-09").
    for (const auto& cm : m_frameMonsters) {
        for (const auto& part : cm.parts) {
            const Mesh& mesh = part.useBoxMesh ? m_unitBoxMesh : m_energyCoreMesh;
            drawLitMesh(mesh,
                        part.texture,
                        cm.rootTransform * part.localTransform,
                        part.tint,
                        part.emissive);
        }
    }

    // Cleanly unbind texture units before PostProcess Pass 3.
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_postProcess.endScenePass();
}

void Renderer::renderFrame(const GameSession& session,
                           const GameSettings& settings,
                           int windowW,
                           int windowH,
                           float dt) {
    if (!m_initialized || windowW <= 0 || windowH <= 0) {
        return;
    }

    const float clampedDt = clamp(dt, 0.0f, 0.1f);
    m_renderTime += clampedDt;
    m_postProcess.adaptToAspect(windowW, windowH, 270);
    ensureLevelGeometryMatches(session.map());

    const bool isCoop = session.isCoop();
    const Player& local = session.localPlayer();
    const Player& remote = session.remotePlayer();
    const bool isTitle = (session.state() == GameState::Title);
    const bool isJumpscare = (session.state() == GameState::Jumpscare);
    const bool isLocalCoopJumpscare = isCoop && session.isLocalCoopJumpscareActive();

    const std::vector<bool> closedDoorMask = isCoop
        ? session.interactables().buildClosedDoorMask()
        : std::vector<bool>{};

    // Camera setup: moody high-angle security camera in Title, FPS / Downed / Spectator / Jumpscare in run.
    glm::vec3 camPos = local.eyePosition();
    glm::vec3 camForward = local.forwardDir();
    glm::mat4 view = local.viewMatrix();

    bool spectatingPartner = false;
    bool spectatorFirstPerson = false;
    const Player* flashOwner = &local;
    const Player* lockerViewer = &local;

    if (isTitle) {
        // Subtle elevated security-cam sway down the showcase bunker corridor.
        const float sway = std::sin(m_renderTime * 0.35f) * 0.12f;
        const float bob = std::sin(m_renderTime * 0.55f) * 0.04f;
        camPos = local.eyePosition() + local.rightDir() * sway + glm::vec3(0.0f, 0.28f + bob, 0.0f);
        camPos.y = std::min(camPos.y, WALL_HEIGHT - 0.55f);
        camForward = glm::normalize(local.forwardDir() + glm::vec3(0.0f, -0.07f, 0.0f));
        view = glm::lookAt(camPos, camPos + camForward, safeUpVector(camForward));
        m_spectatorInitialized = false;
    } else if (isCoop && !isJumpscare &&
               local.lifeState() == PlayerLifeState::Downed &&
               session.state() == GameState::Playing) {
        // Low floor-level camera (~0.42m) with dramatic ~18 deg Dutch-angle roll tilt.
        camPos = local.eyePosition();
        camPos.y = std::min(camPos.y, local.position().y + PLAYER_EYE_HEIGHT_DOWNED + 0.08f);
        camForward = local.forwardDir();

        const float rollRad = (18.0f + 1.2f * std::sin(m_renderTime * 2.2f)) * DEG_TO_RAD;
        const glm::vec3 baseUp = safeUpVector(camForward);
        const glm::vec3 camRight = glm::normalize(glm::cross(camForward, baseUp));
        const glm::vec3 camUp = glm::normalize(glm::cross(camRight, camForward));
        const glm::vec3 rolledUp = glm::normalize(camUp * std::cos(rollRad) + camRight * std::sin(rollRad));
        view = glm::lookAt(camPos, camPos + camForward, rolledUp);
        m_spectatorInitialized = false;
    } else if (isCoop && !isJumpscare &&
               local.lifeState() == PlayerLifeState::DeadSpectator &&
               remote.lifeState() != PlayerLifeState::DeadSpectator) {
        // Smooth Spectator camera tracking the surviving Co-op partner without wall clipping.
        spectatingPartner = true;
        flashOwner = &remote;
        lockerViewer = &remote;

        const glm::vec3 partnerEye = remote.eyePosition();
        const glm::vec3 partnerFwd = remote.forwardDir();
        const glm::vec3 partnerFwdXZ = remote.forwardDirXZ();
        const glm::vec3 partnerRight = remote.rightDir();

        if (remote.inLocker()) {
            spectatorFirstPerson = true;
            camPos = partnerEye;
            camForward = partnerFwd;
            view = remote.viewMatrix();
            m_spectatorInitialized = false;
        } else {
            const glm::vec3 anchor = partnerEye + glm::vec3(0.0f, remote.isDowned() ? 0.55f : 0.14f, 0.0f);
            const glm::vec3 desiredOffsetXZ = -partnerFwdXZ * 1.45f + partnerRight * 0.24f;
            const float desiredDistXZ = std::hypot(desiredOffsetXZ.x, desiredOffsetXZ.z);
            const glm::vec3 offsetDirXZ = (desiredDistXZ > 1e-4f)
                ? (desiredOffsetXZ / desiredDistXZ)
                : -partnerFwdXZ;

            const float wallHit = Pathfinder::raycastWallDistance(
                session.map(), closedDoorMask, anchor, offsetDirXZ, desiredDistXZ + 0.34f);
            const float safePullback = std::max(0.0f, wallHit - 0.34f);

            if (safePullback < 0.45f) {
                // Tight backing wall -> crisp partner bodycam POV so camera never clips into partner head.
                spectatorFirstPerson = true;
                camPos = partnerEye;
                camForward = partnerFwd;
                view = remote.viewMatrix();
                m_spectatorInitialized = false;
            } else {
                const glm::vec3 desiredCamPos(
                    anchor.x + offsetDirXZ.x * safePullback,
                    clamp(anchor.y + 0.16f, 0.35f, WALL_HEIGHT - 0.32f),
                    anchor.z + offsetDirXZ.z * safePullback);
                const glm::vec3 desiredLookAt = partnerEye + partnerFwd * 3.5f;

                if (!m_spectatorInitialized || glm::length(desiredCamPos - m_spectatorCamPos) > 6.0f) {
                    m_spectatorCamPos = desiredCamPos;
                    m_spectatorLookAt = desiredLookAt;
                    m_spectatorInitialized = true;
                } else {
                    const float smooth = 1.0f - std::exp(-10.0f * clampedDt);
                    m_spectatorCamPos = lerp(m_spectatorCamPos, desiredCamPos, smooth);
                    m_spectatorLookAt = lerp(m_spectatorLookAt, desiredLookAt, smooth);
                    // Post-lerp wall clamp so smoothing around tight corners never clips into geometry.
                    const glm::vec3 toSmooth(m_spectatorCamPos.x - anchor.x, 0.0f, m_spectatorCamPos.z - anchor.z);
                    const float smoothLen = std::hypot(toSmooth.x, toSmooth.z);
                    if (smoothLen > 0.05f) {
                        const glm::vec3 smoothDir = toSmooth / smoothLen;
                        const float maxSmooth = std::max(
                            0.0f,
                            Pathfinder::raycastWallDistance(
                                session.map(), closedDoorMask, anchor, smoothDir, smoothLen + 0.30f) - 0.30f);
                        if (smoothLen > maxSmooth) {
                            m_spectatorCamPos.x = anchor.x + smoothDir.x * maxSmooth;
                            m_spectatorCamPos.z = anchor.z + smoothDir.z * maxSmooth;
                        }
                    }
                    m_spectatorCamPos.y = clamp(m_spectatorCamPos.y, 0.35f, WALL_HEIGHT - 0.32f);
                }

                camPos = m_spectatorCamPos;
                const glm::vec3 lookDelta = m_spectatorLookAt - camPos;
                camForward = (glm::length(lookDelta) > 1e-4f) ? glm::normalize(lookDelta) : partnerFwd;
                view = glm::lookAt(camPos, camPos + camForward, safeUpVector(camForward));
            }
        }
    } else {
        m_spectatorInitialized = false;
    }

    const float aspect = static_cast<float>(windowW) / static_cast<float>(windowH);
    const float fovDeg = (isJumpscare || isLocalCoopJumpscare)
        ? clamp(settings.fovDegrees - 8.0f * session.jumpscareProgress(), 52.0f, 95.0f)
        : clamp(settings.fovDegrees, 55.0f, 100.0f);
    const float nearPlane = (isJumpscare || isLocalCoopJumpscare) ? 0.06f : 0.08f;
    const glm::mat4 proj = glm::perspective(glm::radians(fovDeg), aspect, nearPlane, 42.0f);

    // Prepare articulated monsters & Co-op remote partner first so flashlight emitter positions are exact.
    prepareMonstersForFrame(session);
    prepareRemotePartnerForFrame(session, clampedDt, spectatorFirstPerson);

    // Primary shadowed Flashlight Spotlight & Shadow Frustum.
    const BalanceProfile& balance = session.balanceProfile();
    const bool flashEnabled = flashOwner->flashlightOn() && !flashOwner->inLocker() &&
                              session.state() != GameState::Dead &&
                              flashOwner->lifeState() != PlayerLifeState::DeadSpectator;
    const bool emergencyActive = !isTitle && flashEnabled && flashOwner->emergencyLightActive();
    glm::vec3 flashPos = isTitle ? (camPos - glm::vec3(0.0f, 0.10f, 0.0f)) : flashOwner->flashlightOrigin();
    glm::vec3 flashDir = isTitle ? camForward : flashOwner->flashlightDir();
    if (spectatingPartner && !spectatorFirstPerson && m_framePartner.flashlightOn) {
        flashPos = m_framePartner.flashlightWorldPos;
        flashDir = m_framePartner.flashlightWorldDir;
    }

    float flashIntensity = 0.0f;
    if (flashEnabled) {
        if (emergencyActive) {
            const float subtleFlicker = 0.88f + 0.12f * std::sin(m_renderTime * 11.0f) *
                                                    std::sin(m_renderTime * 19.3f + 0.7f);
            flashIntensity = 2.35f * balance.emergencyLightIntensity *
                             clamp(flashOwner->flashlightFlicker(), 0.55f, 1.0f) *
                             subtleFlicker;
        } else {
            flashIntensity = 2.35f * clamp(flashOwner->flashlightFlicker(), 0.0f, 1.0f);
        }

        // Subtle wake-up lamp flicker/ramp during the first 1.3s of the VHS cold-open.
        if (!isTitle && session.isIntroActive() && session.introElapsed() < 1.3f) {
            const float t = clamp(session.introElapsed() / 1.3f, 0.0f, 1.0f);
            const float ramp = lerp(0.15f, 1.0f, smoothstep(0.0f, 1.0f, t));
            const float sputterWave = std::sin(m_renderTime * 37.0f) *
                                      std::sin(m_renderTime * 61.0f + 0.8f);
            const float sputter = (t < 0.82f && sputterWave > 0.52f) ? 0.55f : 1.0f;
            flashIntensity *= clamp(ramp * sputter, 0.15f, 1.0f);
        }
    }

    const float activeFlashRange = emergencyActive ? balance.emergencyLightRange : balance.flashRange;
    const float shadowFar = std::max(8.0f, activeFlashRange + 2.0f);
    const float shadowFovDeg = std::max(65.0f, balance.flashOuterDeg * 2.0f + 4.0f);
    const glm::mat4 lightProj = glm::perspective(glm::radians(shadowFovDeg), 1.0f, 0.25f, shadowFar);
    const glm::mat4 lightView = glm::lookAt(flashPos, flashPos + flashDir, safeUpVector(flashDir));
    const glm::mat4 lightSpaceMatrix = lightProj * lightView;

    // Select 2nd dynamic flashlight spotlight (remote Co-op partner or disguised Mimic UNIT-09).
    selectSecondarySpotlight(session, closedDoorMask, camPos, spectatingPartner);

    // Prepare flickering ceiling bulbs and top-16 dynamic point lights.
    computeCeilingFlickers(session);
    collectPointLights(session, camPos, camForward);

    const int hiddenLockerId = lockerViewer->inLocker() ? lockerViewer->activeLockerId() : -1;

    // PASS 1: Flashlight Depth Shadow Map (1024x1024).
    if (flashEnabled && flashIntensity > 0.001f) {
        renderShadowPass(session, lightSpaceMatrix, hiddenLockerId);
    } else {
        // Clear depth map cleanly to 1.0 (unshadowed) when flashlight is off.
        m_postProcess.beginShadowPass();
        m_postProcess.endShadowPass();
    }

    // PASS 2: Low-Res PS1 3D Lit Scene (~480x270).
    renderScenePass(session,
                    settings,
                    view,
                    proj,
                    camPos,
                    lightSpaceMatrix,
                    flashEnabled,
                    flashPos,
                    flashDir,
                    flashIntensity,
                    hiddenLockerId);

    // PASS 3: Fullscreen VHS / CRT / Bayer Dithering + Locker Slit Mask Post-Process.
    PostProcessParams postParams;
    postParams.time = m_renderTime;
    postParams.fearLevel = session.fearLevel();
    postParams.vhsIntensity = settings.vhsIntensity;
    postParams.jumpscareFlash = session.jumpscareFlash();
    postParams.damageVignette = session.damageVignette();
    postParams.lockerMask = lockerViewer->lockerMask();

    if (!isTitle && session.isIntroActive()) {
        const float bootStatic = 1.0f - smoothstep(0.0f, 0.85f, session.introElapsed());
        if (bootStatic > 0.001f) {
            postParams.vhsIntensity = clamp(postParams.vhsIntensity + bootStatic * 0.55f, 0.0f, 2.0f);
        }
    }

    if (isCoop) {
        // Blend subtle Mimic UNIT-09 uncanny VHS interference when looking straight at disguised Mimic.
        const float mimicGlitch = clamp(session.mimicGlitchFactor(), 0.0f, 1.0f);
        if (mimicGlitch > 0.001f) {
            postParams.fearLevel = clamp(std::max(postParams.fearLevel, mimicGlitch * 0.72f), 0.0f, 1.0f);
            postParams.vhsIntensity = clamp(postParams.vhsIntensity + mimicGlitch * 0.65f, 0.0f, 2.0f);
        }

        // Dramatic pulsing crimson edge vignette while Downed on the bunker floor.
        if (local.isDowned() && session.state() == GameState::Playing) {
            const float downPulse = 0.5f + 0.5f * std::sin(m_renderTime * 3.8f);
            postParams.damageVignette = clamp(std::max(postParams.damageVignette, 0.72f + 0.24f * downPulse), 0.0f, 1.0f);
        }
    }

    m_postProcess.renderToScreen(windowW, windowH, postParams);
}

} // namespace horror
