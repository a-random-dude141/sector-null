#pragma once

#include "core/Settings.hpp"
#include "gameplay/GameSession.hpp"
#include "render/Mesh.hpp"
#include "render/PostProcess.hpp"
#include "render/ProceduralTextures.hpp"
#include "render/Shader.hpp"
#include "world/BunkerMap.hpp"

#include "render/GlLoader.hpp"
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace horror {

inline constexpr int MAX_DYNAMIC_POINT_LIGHTS = 16;

// Orchestrates Passes 1-3 of SECTOR NULL's OpenGL 3.3 Core retro horror pipeline:
//   Pass 1: Flashlight Depth Shadow Map (1024x1024)
//   Pass 2: Low-Res PS1 3D Lit Scene (~480x270) with optional vertex snapping,
//           PCF flashlight spotlight, up to 16 sorted dynamic point lights,
//           emissive accents, and dense exp2 corridor darkness fog.
//   Pass 3: Fullscreen VHS/CRT/Bayer-dithering + locker vent mask post-process.
// Pass 4 (2D Camcorder HUD & Menus) is rendered by UiOverlay immediately after renderFrame().
class Renderer {
public:
    Renderer() = default;
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool init(int windowW, int windowH, std::string* errOut = nullptr);
    void shutdown() noexcept;

    // Rebuilds static bunker geometry batches whenever a new seed/map starts.
    void rebuildLevelGeometry(const BunkerMap& map);

    // Renders Passes 1, 2, and 3 for the current frame.
    void renderFrame(const GameSession& session,
                     const GameSettings& settings,
                     int windowW,
                     int windowH,
                     float dt);

    bool isInitialized() const noexcept { return m_initialized; }
    int lastActivePointLightCount() const noexcept { return m_lastActivePointLightCount; }
    int lowResWidth() const noexcept { return m_postProcess.lowResWidth(); }
    int lowResHeight() const noexcept { return m_postProcess.lowResHeight(); }

private:
    struct PointLightData {
        glm::vec3 pos{0.0f};
        glm::vec3 color{1.0f};
        float radius = 6.0f;
        float intensity = 1.0f;
        float sortScore = 0.0f;
    };

    struct CachedMonsterRender {
        int monsterId = -1;
        glm::mat4 rootTransform{1.0f};
        glm::vec3 eyeWorldPos{0.0f};
        MonsterType type = MonsterType::Sentinel;
        MonsterState state = MonsterState::Patrol;
        float alertIntensity = 0.0f;
        bool mimicDisguised = false;
        bool mimicFlashlightOn = false;
        glm::vec3 flashlightWorldPos{0.0f};
        glm::vec3 flashlightWorldDir{0.0f, 0.0f, 1.0f};
        std::vector<MonsterVisualPart> parts;
    };

    struct CachedPartnerRender {
        bool visible = false;
        bool downed = false;
        bool flashlightOn = false;
        float flashlightIntensity = 0.0f;
        glm::mat4 rootTransform{1.0f};
        glm::vec3 distressBeaconWorldPos{0.0f};
        float distressPulse = 0.0f;
        glm::vec3 flashlightWorldPos{0.0f};
        glm::vec3 flashlightWorldDir{0.0f, 0.0f, 1.0f};
        std::vector<MonsterVisualPart> parts;
    };

    struct SecondarySpotLight {
        bool enabled = false;
        glm::vec3 pos{0.0f};
        glm::vec3 dir{0.0f, 0.0f, 1.0f};
        glm::vec3 color{1.0f, 0.94f, 0.84f};
        float intensity = 0.0f;
        float innerCos = 0.96f;
        float outerCos = 0.86f;
        float range = 18.5f;
        bool hasBouncePoint = false;
        glm::vec3 bouncePos{0.0f};
        bool isMimic = false;
    };

    bool uploadProceduralTextures();
    void destroyTextures() noexcept;
    void ensureLevelGeometryMatches(const BunkerMap& map);

    void prepareMonstersForFrame(const GameSession& session);
    void prepareRemotePartnerForFrame(const GameSession& session,
                                      float dt,
                                      bool hidePartnerMesh);
    void selectSecondarySpotlight(const GameSession& session,
                                  const std::vector<bool>& closedDoorMask,
                                  const glm::vec3& camPos,
                                  bool excludeRemotePartner);
    void computeCeilingFlickers(const GameSession& session);
    void collectPointLights(const GameSession& session,
                            const glm::vec3& camPos,
                            const glm::vec3& camForward);

    void renderShadowPass(const GameSession& session,
                          const glm::mat4& lightSpaceMatrix,
                          int hiddenLockerId);
    void renderScenePass(const GameSession& session,
                         const GameSettings& settings,
                         const glm::mat4& view,
                         const glm::mat4& proj,
                         const glm::vec3& camPos,
                         const glm::mat4& lightSpaceMatrix,
                         bool flashEnabled,
                         const glm::vec3& flashPos,
                         const glm::vec3& flashDir,
                         float flashIntensity,
                         int hiddenLockerId);

    void drawShadowMesh(const Mesh& mesh, const glm::mat4& model) const;
    void drawLitMesh(const Mesh& mesh,
                     TextureId texture,
                     const glm::mat4& model,
                     const glm::vec3& tint = glm::vec3(1.0f),
                     const glm::vec3& emissive = glm::vec3(0.0f)) const;

    glm::mat4 computeDoorModel(const DoorRuntime& door) const noexcept;
    glm::mat4 computeExitGateModel(const ExitGateRuntime& gate) const noexcept;
    glm::mat4 computeDualConsoleModel(const glm::vec3& pos,
                                      const glm::vec3& facingDir) const noexcept;

    PostProcess m_postProcess;
    Shader m_shadowShader;
    Shader m_sceneShader;

    std::array<GLuint, TEXTURE_COUNT> m_textures{};

    // Static bunker batches rebuilt per level/seed.
    std::vector<TexturedBatch> m_staticBatches;
    uint64_t m_builtSeed = 0;
    Difficulty m_builtDifficulty = Difficulty::Medium;
    int m_builtWidth = 0;
    int m_builtHeight = 0;
    bool m_builtIsCoop = false;

    // Shared procedural dynamic prop & articulated monster/survivor meshes.
    Mesh m_unitBoxMesh;
    Mesh m_doorMesh;
    Mesh m_vaultDoorMesh;
    Mesh m_dualConsoleMesh;
    Mesh m_exitGateMesh;
    Mesh m_lockerBodyMesh;
    Mesh m_lockerDoorMesh;
    Mesh m_energyCoreMesh;
    Mesh m_corePedestalMesh;
    Mesh m_batteryMesh;
    Mesh m_glowstickMesh;
    Mesh m_lampFixtureMesh;
    Mesh m_lampBulbMesh;
    Mesh m_brokenTerminalMesh;
    Mesh m_brokenTerminalScreenMesh;
    Mesh m_cassetteTapeMesh;
    Mesh m_idBadgeMesh;

    // Per-frame transient render caches.
    std::vector<CachedMonsterRender> m_frameMonsters;
    CachedPartnerRender m_framePartner;
    SecondarySpotLight m_spot2;
    std::vector<float> m_ceilingFlickerCache;
    std::vector<PointLightData> m_activePointLights;

    // Co-op remote partner locomotion & spectator camera smoothing state.
    glm::vec3 m_prevRemotePos{0.0f};
    bool m_hasPrevRemotePos = false;
    float m_remoteAnimPhase = 0.0f;
    float m_remoteSmoothedSpeed = 0.0f;
    glm::vec3 m_spectatorCamPos{0.0f};
    glm::vec3 m_spectatorLookAt{0.0f};
    bool m_spectatorInitialized = false;

    float m_renderTime = 0.0f;
    int m_lastActivePointLightCount = 0;
    bool m_initialized = false;
};

} // namespace horror
