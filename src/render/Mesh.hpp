#pragma once

#include "core/Types.hpp"
#include "render/ProceduralTextures.hpp"
#include "world/BunkerMap.hpp"

#include "render/GlLoader.hpp"
#include <glm/glm.hpp>

#include <cstddef>
#include <vector>

namespace horror {

struct Vertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    glm::vec3 color{1.0f};
};

// Move-only RAII wrapper around an OpenGL 3.3 Core VAO + VBO storing Vertex data.
class Mesh {
public:
    Mesh() = default;
    ~Mesh();

    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    Mesh(Mesh&& other) noexcept;
    Mesh& operator=(Mesh&& other) noexcept;

    void upload(const std::vector<Vertex>& vertices);
    void draw() const;
    void destroy() noexcept;

    GLsizei vertexCount() const noexcept { return m_vertexCount; }
    bool valid() const noexcept { return m_vao != 0 && m_vertexCount > 0; }
    explicit operator bool() const noexcept { return valid(); }

private:
    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    GLsizei m_vertexCount = 0;
};

struct TexturedBatch {
    TextureId texture = TextureId::FloorConcrete;
    Mesh mesh;
};

// Articulated primitive transform for procedural 3D horror monsters.
// localTransform is relative to the monster root (origin at feet y=0, facing +Z).
// Drawn with either the unit box mesh ([-0.5, 0.5]^3) or faceted crystal mesh.
struct MonsterVisualPart {
    glm::mat4 localTransform{1.0f};
    TextureId texture = TextureId::SentinelBody;
    glm::vec3 tint{1.0f};
    glm::vec3 emissive{0.0f};
    bool useBoxMesh = true;
};

struct MonsterPoseParams {
    MonsterType type = MonsterType::Sentinel;
    MonsterState state = MonsterState::Patrol;
    float animPhase = 0.0f;
    float headTwitch = 0.0f;
    float alertIntensity = 0.0f;
    bool isJumpscare = false;
    float jumpscareProgress = 0.0f; // 0..1 during jumpscare lunge
    // Mimic UNIT-09 extensions (defaults preserve Singleplayer Sentinel/Listener callers):
    bool mimicDisguised = false;
    bool mimicFlashlightOn = false;
    uint8_t mimicDisguisePlayerId = 1;
    float mimicRevealProgress = 0.0f; // 0..1 during MimicReveal transformation
    float moveSpeed = 3.1f;
};

// Pose parameters for articulated 3D PS1 Low-Poly Survivor (Co-op partner & disguised Mimic UNIT-09).
// Origin at feet y=0, facing +Z, left = +X, right = -X.
struct SurvivorPoseParams {
    TextureId suitTexture = TextureId::SurvivorSuitHost;
    glm::vec3 accentColor = COOP_HOST_GLOWSTICK_COLOR;
    float animPhase = 0.0f;
    float moveSpeed = 0.0f;       // m/s horizontal speed (0 = idle, ~3.4 = walk, ~6.0 = sprint)
    float pitch = 0.0f;           // Aim/look pitch in radians (+up, -down)
    float headTwitch = 0.0f;      // Subtle eerie micro head-tilt/jitter for disguised Mimic
    bool crouching = false;
    bool downed = false;          // Slumped on floor near y=0.22m with pulsing red distress beacon
    bool flashlightOn = true;
    bool isMimicDisguise = false; // Sickly pale-greenish torch lens tint & subtle unnatural twitch
    float distressPulse = 0.0f;   // 0..1 pulsing intensity for downed emergency chest beacon
};

class BunkerMeshBuilder {
public:
    // Builds static bunker geometry batched by TextureId:
    // culled corridor/room walls with sector accents, concrete/grate floors,
    // ceiling panels, doorway steel frames, pillars, rusty ceiling pipes,
    // server racks, and offset sector/exit wall signs.
    static std::vector<TexturedBatch> buildStaticBunker(const BunkerMap& map);

    // Axis-aligned box centered at origin with given half-extents and vertex tint.
    static Mesh buildBoxMesh(const glm::vec3& halfExtents,
                             const glm::vec3& tint = glm::vec3(1.0f));

    // Heavy metal blast door panel (TILE_SIZE x WALL_HEIGHT x 0.22),
    // resting on y=0, centered in X/Z, faces along +/-Z (span along X).
    static Mesh buildDoorMesh();

    // Thick reinforced Co-op Supply Vault door panel (TILE_SIZE x WALL_HEIGHT x 0.34),
    // with raised double locking bolt ribs, resting on y=0, faces along +/-Z.
    static Mesh buildVaultDoorMesh();

    // Angled waist-high Co-op Dual-Console security terminal pedestal,
    // resting on y=0, centered in X/Z, terminal face oriented toward +Z.
    static Mesh buildDualConsoleMesh();

    // Heavy airlock exit gate panel (2.36m x 2.30m x 0.22m),
    // resting on y=0, front face at +Z.
    static Mesh buildExitGateMesh();

    // Complete static locker batched into LockerSide (body) + LockerFront (front door),
    // resting on y=0, front facing +Z.
    static std::vector<TexturedBatch> buildLockerMesh();

    // Split locker meshes allowing smooth hinged door animation:
    // - Body shell (sides, top, bottom, back, dark interior cavity), resting on y=0.
    // - Hinged front door pivoted around its left edge at x=0, z=0 (attach at (-0.43, 0, +0.34)).
    static Mesh buildLockerBodyMesh();
    static Mesh buildLockerDoorMesh();

    // Glowing octahedral/faceted crystal energy core centered at origin.
    static Mesh buildEnergyCoreMesh();

    // Metallic floor pedestal base for uncollected/collected energy core stations (y=0..0.62).
    static Mesh buildCorePedestalMesh();

    // Industrial battery cell resting on y=0.
    static Mesh buildBatteryMesh();

    // Slender hexagonal chemiluminescent glowstick tube centered at origin along X axis.
    static Mesh buildGlowstickMesh();

    // Industrial ceiling light housing and separate emissive light strip (origin at ceiling y=0).
    static Mesh buildLampFixtureMesh();
    static Mesh buildLampBulbMesh();

    // Environmental Lore inspectable low-poly micro-prop meshes:
    // - BrokenTerminal: wall-mounted dark steel CRT box + hanging wire stub (back at z=-0.12, front at z=+0.12).
    // - BrokenTerminalScreen: front recessed phosphor screen face at z=+0.122 facing +Z.
    // - CassetteTape: compact VHS/audio cassette shell + curled tape ribbon resting on y=0.
    // - IdBadge: flat laminated operative badge card + lanyard clip resting on y=0.
    static Mesh buildBrokenTerminalMesh();
    static Mesh buildBrokenTerminalScreenMesh();
    static Mesh buildCassetteTapeMesh();
    static Mesh buildIdBadgeMesh();

    // Generates articulated 3D PS1 Low-Poly hazmat/bunker operative parts (~1.75m upright,
    // ~1.25m crouched, or slumped on floor near y=0.22m when downed) used for both the remote
    // Co-op partner and the disguised Mimic UNIT-09. Optionally outputs local-space flashlight
    // emitter tip position and aim direction.
    static std::vector<MonsterVisualPart> buildSurvivorParts(const SurvivorPoseParams& pose,
                                                             glm::vec3* outFlashlightLocalPos = nullptr,
                                                             glm::vec3* outFlashlightLocalDir = nullptr);

    // Generates articulated 3D limb/torso/head/claw transforms for Sentinel ("UNIT-01"),
    // Listener ("SUBJECT-04"), or Mimic ("UNIT-09" disguised or revealed). Optionally writes
    // the monster's glowing eye/organ local-space position (and flashlight emitter for disguised Mimic).
    static std::vector<MonsterVisualPart> buildMonsterParts(const MonsterPoseParams& pose,
                                                            glm::vec3* outEyeLocalPos = nullptr,
                                                            glm::vec3* outFlashlightLocalPos = nullptr,
                                                            glm::vec3* outFlashlightLocalDir = nullptr);

    static TextureId sectorWallTexture(SectorId sector) noexcept;
    static TextureId sectorSignTexture(SectorId sector) noexcept;
    static TextureId loreGraffitiTexture(LoreGraffitiType type) noexcept;
};

} // namespace horror
