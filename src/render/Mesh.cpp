#include "render/Mesh.hpp"

#include "core/Math.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace horror {

namespace {

void appendTriangle(std::vector<Vertex>& dst,
                    const Vertex& a,
                    const Vertex& b,
                    const Vertex& c) {
    dst.push_back(a);
    dst.push_back(b);
    dst.push_back(c);
}

// Appends a CCW quad (p00 bottom-left -> p10 bottom-right -> p11 top-right -> p01 top-left)
// with outward normal = normalize(cross(p10 - p00, p01 - p00)).
void appendQuad(std::vector<Vertex>& dst,
                const glm::vec3& p00,
                const glm::vec3& p10,
                const glm::vec3& p11,
                const glm::vec3& p01,
                const glm::vec3& normal,
                const glm::vec2& uv00,
                const glm::vec2& uv10,
                const glm::vec2& uv11,
                const glm::vec2& uv01,
                const glm::vec3& c00,
                const glm::vec3& c10,
                const glm::vec3& c11,
                const glm::vec3& c01) {
    const Vertex v00{p00, normal, uv00, c00};
    const Vertex v10{p10, normal, uv10, c10};
    const Vertex v11{p11, normal, uv11, c11};
    const Vertex v01{p01, normal, uv01, c01};
    appendTriangle(dst, v00, v10, v11);
    appendTriangle(dst, v00, v11, v01);
}

void appendQuadUniform(std::vector<Vertex>& dst,
                       const glm::vec3& p00,
                       const glm::vec3& p10,
                       const glm::vec3& p11,
                       const glm::vec3& p01,
                       const glm::vec3& normal,
                       const glm::vec2& uvMin,
                       const glm::vec2& uvMax,
                       const glm::vec3& color) {
    appendQuad(dst,
               p00, p10, p11, p01,
               normal,
               glm::vec2(uvMin.x, uvMin.y),
               glm::vec2(uvMax.x, uvMin.y),
               glm::vec2(uvMax.x, uvMax.y),
               glm::vec2(uvMin.x, uvMax.y),
               color, color, color, color);
}

void appendTransformedQuad(std::vector<Vertex>& dst,
                           const glm::mat4& xform,
                           const glm::mat3& normalMat,
                           const glm::vec3& p00,
                           const glm::vec3& p10,
                           const glm::vec3& p11,
                           const glm::vec3& p01,
                           const glm::vec3& localNormal,
                           const glm::vec2& uvMin,
                           const glm::vec2& uvMax,
                           const glm::vec3& color) {
    const glm::vec3 w00 = glm::vec3(xform * glm::vec4(p00, 1.0f));
    const glm::vec3 w10 = glm::vec3(xform * glm::vec4(p10, 1.0f));
    const glm::vec3 w11 = glm::vec3(xform * glm::vec4(p11, 1.0f));
    const glm::vec3 w01 = glm::vec3(xform * glm::vec4(p01, 1.0f));
    const glm::vec3 wn = glm::normalize(normalMat * localNormal);
    appendQuadUniform(dst, w00, w10, w11, w01, wn, uvMin, uvMax, color);
}

// Appends a 6-face CCW box [minP, maxP] transformed by xform.
// If frontBucket is non-null, the +Z face goes into frontBucket with frontTint.
void appendBox(std::vector<Vertex>& defaultBucket,
               const glm::vec3& minP,
               const glm::vec3& maxP,
               const glm::mat4& xform,
               const glm::vec3& tint = glm::vec3(1.0f),
               std::vector<Vertex>* frontBucket = nullptr,
               const glm::vec3& frontTint = glm::vec3(1.0f),
               const glm::vec2& sideUvScale = glm::vec2(1.0f)) {
    const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(xform)));
    const float x0 = minP.x;
    const float x1 = maxP.x;
    const float y0 = minP.y;
    const float y1 = maxP.y;
    const float z0 = minP.z;
    const float z1 = maxP.z;

    const glm::vec2 uv0(0.0f, 0.0f);

    // +Z Front
    std::vector<Vertex>& frontDst = (frontBucket != nullptr) ? *frontBucket : defaultBucket;
    const glm::vec3 frontCol = (frontBucket != nullptr) ? frontTint : tint;
    appendTransformedQuad(frontDst, xform, normalMat,
                          {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
                          {0.0f, 0.0f, 1.0f}, uv0,
                          (frontBucket != nullptr) ? glm::vec2(1.0f) : sideUvScale,
                          frontCol);

    // -Z Back
    appendTransformedQuad(defaultBucket, xform, normalMat,
                          {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0},
                          {0.0f, 0.0f, -1.0f}, uv0, sideUvScale, tint);

    // +X Right
    appendTransformedQuad(defaultBucket, xform, normalMat,
                          {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1},
                          {1.0f, 0.0f, 0.0f}, uv0, sideUvScale, tint);

    // -X Left
    appendTransformedQuad(defaultBucket, xform, normalMat,
                          {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0},
                          {-1.0f, 0.0f, 0.0f}, uv0, sideUvScale, tint);

    // +Y Top
    appendTransformedQuad(defaultBucket, xform, normalMat,
                          {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0},
                          {0.0f, 1.0f, 0.0f}, uv0, glm::vec2(1.0f), tint * 0.92f);

    // -Y Bottom
    appendTransformedQuad(defaultBucket, xform, normalMat,
                          {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
                          {0.0f, -1.0f, 0.0f}, uv0, glm::vec2(1.0f), tint * 0.85f);
}

// Appends a faceted horizontal cylinder along local Z in [z0, z1] with radius r.
void appendCylinderZ(std::vector<Vertex>& dst,
                     float radius,
                     float z0,
                     float z1,
                     int sides,
                     const glm::mat4& xform,
                     const glm::vec3& tint,
                     float uvVRepeat = 2.0f) {
    const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(xform)));
    for (int i = 0; i < sides; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(sides);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(sides);
        const float c0 = std::cos(a0);
        const float s0 = std::sin(a0);
        const float c1 = std::cos(a1);
        const float s1 = std::sin(a1);

        const glm::vec3 p00(radius * c0, radius * s0, z0);
        const glm::vec3 p10(radius * c1, radius * s1, z0);
        const glm::vec3 p11(radius * c1, radius * s1, z1);
        const glm::vec3 p01(radius * c0, radius * s0, z1);

        const float midA = 0.5f * (a0 + a1);
        const glm::vec3 nLocal(std::cos(midA), std::sin(midA), 0.0f);

        const float u0 = static_cast<float>(i) / static_cast<float>(sides);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(sides);

        const glm::vec3 w00 = glm::vec3(xform * glm::vec4(p00, 1.0f));
        const glm::vec3 w10 = glm::vec3(xform * glm::vec4(p10, 1.0f));
        const glm::vec3 w11 = glm::vec3(xform * glm::vec4(p11, 1.0f));
        const glm::vec3 w01 = glm::vec3(xform * glm::vec4(p01, 1.0f));
        const glm::vec3 wn = glm::normalize(normalMat * nLocal);

        appendQuad(dst,
                   w00, w10, w11, w01,
                   wn,
                   {u0, 0.0f}, {u1, 0.0f}, {u1, uvVRepeat}, {u0, uvVRepeat},
                   tint, tint, tint, tint);
    }
}

// Appends a faceted vertical cylinder along local Y in [y0, y1] with radius rBottom..rTop.
void appendCylinderY(std::vector<Vertex>& dst,
                     float rBottom,
                     float rTop,
                     float y0,
                     float y1,
                     int sides,
                     const glm::vec3& tint,
                     bool capTop = true,
                     bool capBottom = true) {
    for (int i = 0; i < sides; ++i) {
        // Sweep clockwise in XZ so (p10 - p00) x (p01 - p00) points radially outward.
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(sides);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(sides);
        const float c0 = std::cos(a0);
        const float s0 = std::sin(a0);
        const float c1 = std::cos(a1);
        const float s1 = std::sin(a1);

        // Angle increases from +X toward -Z so cross(p10-p00, +Y) points radially outward.
        const glm::vec3 p00(rBottom * c0, y0, -rBottom * s0);
        const glm::vec3 p10(rBottom * c1, y0, -rBottom * s1);
        const glm::vec3 p11(rTop * c1, y1, -rTop * s1);
        const glm::vec3 p01(rTop * c0, y1, -rTop * s0);

        const glm::vec3 n = glm::normalize(glm::cross(p10 - p00, p01 - p00));
        const float u0 = static_cast<float>(i) / static_cast<float>(sides);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(sides);

        appendQuad(dst, p00, p10, p11, p01, n,
                   {u0, 0.0f}, {u1, 0.0f}, {u1, 1.0f}, {u0, 1.0f},
                   tint, tint, tint, tint);

        if (capTop && rTop > 1e-4f) {
            const Vertex center{{0.0f, y1, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}, tint};
            const Vertex vA{p01, {0.0f, 1.0f, 0.0f}, {0.5f + 0.5f * c0, 0.5f + 0.5f * s0}, tint};
            const Vertex vB{p11, {0.0f, 1.0f, 0.0f}, {0.5f + 0.5f * c1, 0.5f + 0.5f * s1}, tint};
            appendTriangle(dst, center, vA, vB);
        }

        if (capBottom && rBottom > 1e-4f) {
            const Vertex center{{0.0f, y0, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.5f, 0.5f}, tint * 0.85f};
            const Vertex vA{p10, {0.0f, -1.0f, 0.0f}, {0.5f + 0.5f * c1, 0.5f + 0.5f * s1}, tint * 0.85f};
            const Vertex vB{p00, {0.0f, -1.0f, 0.0f}, {0.5f + 0.5f * c0, 0.5f + 0.5f * s0}, tint * 0.85f};
            appendTriangle(dst, center, vA, vB);
        }
    }
}

glm::vec3 floorCornerAo(const BunkerMap& map, int gx, int gz, int dx, int dz) noexcept {
    int wallCount = 0;
    if (map.isWall(gx + dx, gz)) {
        ++wallCount;
    }
    if (map.isWall(gx, gz + dz)) {
        ++wallCount;
    }
    if (wallCount == 0 && map.isWall(gx + dx, gz + dz)) {
        return glm::vec3(0.90f);
    }
    if (wallCount == 1) {
        return glm::vec3(0.84f);
    }
    if (wallCount >= 2) {
        return glm::vec3(0.75f);
    }
    return glm::vec3(1.0f);
}

void pushBoxPart(std::vector<MonsterVisualPart>& parts,
                 const glm::mat4& jointTransform,
                 const glm::vec3& localOffset,
                 const glm::vec3& size,
                 TextureId tex,
                 const glm::vec3& tint = glm::vec3(1.0f),
                 const glm::vec3& emissive = glm::vec3(0.0f),
                 bool useBox = true) {
    glm::mat4 m = glm::translate(jointTransform, localOffset);
    m = glm::scale(m, size);
    parts.push_back(MonsterVisualPart{m, tex, tint, emissive, useBox});
}

// Helper for building Sentinel ("UNIT-01"): tall (~2.35m) gaunt cybernetic AI stalker.
std::vector<MonsterVisualPart> buildSentinelParts(const MonsterPoseParams& pose,
                                                  glm::vec3* outEyeLocalPos) {
    std::vector<MonsterVisualPart> parts;
    parts.reserve(30);

    const bool chasing = (pose.state == MonsterState::Chase);
    const bool alerting = (pose.state == MonsterState::Alert);
    const bool breaking = (pose.state == MonsterState::BreakDoor);
    const bool searching = (pose.state == MonsterState::Search);

    const float phase = pose.animPhase;
    const float stride = std::sin(phase);
    const float strideCos = std::cos(phase);

    float legAmp = chasing ? 0.58f : (searching ? 0.28f : 0.34f);
    float armAmp = chasing ? 0.62f : 0.24f;
    float bobY = std::abs(strideCos) * (chasing ? 0.08f : 0.04f);
    float torsoLean = chasing ? 0.26f : (alerting ? 0.10f : 0.14f);
    float torsoTwist = stride * (chasing ? 0.14f : 0.06f);

    if (breaking || alerting) {
        legAmp = 0.08f;
        bobY = 0.0f;
    }

    float lungeZ = 0.0f;
    float lungeY = 0.0f;
    if (pose.isJumpscare) {
        const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
        legAmp = 0.20f;
        torsoLean = 0.34f + 0.14f * std::sin(jp * 22.0f);
        torsoTwist = std::sin(jp * 38.0f) * 0.18f;
        lungeZ = 0.18f * jp;
        lungeY = -0.10f * jp;
    }

    const TextureId bodyTex = TextureId::SentinelBody;
    const glm::vec3 darkArmor(0.74f, 0.76f, 0.80f);
    const glm::vec3 jointMetal(0.42f, 0.44f, 0.48f);
    const glm::vec3 clawSteel(0.88f, 0.86f, 0.84f);

    // Pelvis / hip core at y = 1.14m
    glm::mat4 pelvis = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.14f + bobY + lungeY, lungeZ));
    pelvis = glm::rotate(pelvis, torsoTwist * 0.35f, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, pelvis, {0.0f, 0.0f, 0.0f}, {0.38f, 0.16f, 0.24f}, bodyTex, jointMetal);

    // Articulated gaunt legs (Left = +X, Right = -X in monster +Z facing space)
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        const float hipSwing = stride * legAmp * s;
        const float kneeBend = std::max(0.12f, (chasing ? 0.55f : 0.32f) - hipSwing * 0.65f);

        glm::mat4 hip = glm::translate(pelvis, glm::vec3(s * 0.17f, -0.06f, 0.0f));
        hip = glm::rotate(hip, hipSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        // Upper thigh
        pushBoxPart(parts, hip, {0.0f, -0.28f, 0.0f}, {0.11f, 0.56f, 0.13f}, bodyTex, darkArmor);

        // Knee piston joint
        glm::mat4 knee = glm::translate(hip, glm::vec3(0.0f, -0.56f, 0.02f));
        pushBoxPart(parts, knee, {0.0f, 0.0f, 0.02f}, {0.13f, 0.11f, 0.14f}, bodyTex, jointMetal);
        knee = glm::rotate(knee, kneeBend, glm::vec3(1.0f, 0.0f, 0.0f));

        // Elongated mechanical shin
        pushBoxPart(parts, knee, {0.0f, -0.29f, -0.02f}, {0.09f, 0.58f, 0.11f}, bodyTex, darkArmor);

        // Heavy clawed industrial foot
        glm::mat4 ankle = glm::translate(knee, glm::vec3(0.0f, -0.56f, 0.05f));
        ankle = glm::rotate(ankle, -kneeBend * 0.5f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, ankle, {0.0f, -0.03f, 0.04f}, {0.14f, 0.08f, 0.28f}, bodyTex, jointMetal);
    }

    // Lower spine stalk -> hunched angular armored torso
    glm::mat4 spine = glm::translate(pelvis, glm::vec3(0.0f, 0.08f, 0.0f));
    spine = glm::rotate(spine, torsoLean, glm::vec3(1.0f, 0.0f, 0.0f));
    spine = glm::rotate(spine, torsoTwist, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, spine, {0.0f, 0.16f, 0.0f}, {0.20f, 0.34f, 0.18f}, bodyTex, jointMetal);

    // Upper armored chassis / ribcage
    glm::mat4 chest = glm::translate(spine, glm::vec3(0.0f, 0.48f, 0.02f));
    pushBoxPart(parts, chest, {0.0f, 0.0f, 0.0f}, {0.54f, 0.44f, 0.30f}, bodyTex, darkArmor);
    // Faint glowing crimson core slit embedded in chest
    const float chestPulse = 0.65f + 0.35f * std::sin(phase * 2.3f);
    pushBoxPart(parts, chest, {0.0f, 0.04f, 0.155f}, {0.12f, 0.06f, 0.03f}, bodyTex,
                {1.0f, 0.2f, 0.15f}, glm::vec3(1.6f, 0.08f, 0.05f) * chestPulse);

    // Back spine generator pack + twin protruding antenna rods (distinctive silhouette!)
    pushBoxPart(parts, chest, {0.0f, 0.04f, -0.19f}, {0.32f, 0.36f, 0.14f}, bodyTex, jointMetal);
    pushBoxPart(parts, chest, {-0.12f, 0.36f, -0.20f}, {0.03f, 0.38f, 0.03f}, bodyTex, clawSteel);
    pushBoxPart(parts, chest, {0.14f, 0.30f, -0.20f}, {0.025f, 0.28f, 0.025f}, bodyTex, clawSteel);

    // Hydraulic neck + twitching surveillance camera-head (~2.22m..2.38m)
    glm::mat4 neck = glm::translate(chest, glm::vec3(0.0f, 0.27f, 0.06f));
    pushBoxPart(parts, neck, {0.0f, 0.06f, 0.0f}, {0.11f, 0.16f, 0.11f}, bodyTex, jointMetal);

    const float headYaw = pose.isJumpscare
        ? std::sin(pose.jumpscareProgress * 46.0f) * 0.12f
        : (pose.headTwitch * 0.55f + (searching ? std::sin(phase * 0.9f) * 0.45f : 0.0f));
    const float headRoll = pose.headTwitch * 0.38f + (alerting ? 0.22f : 0.0f);
    const float headPitch = pose.isJumpscare ? -0.18f : (-torsoLean * 0.65f + (chasing ? -0.08f : 0.05f));

    glm::mat4 head = glm::translate(neck, glm::vec3(0.0f, 0.17f, 0.04f));
    head = glm::rotate(head, headYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    head = glm::rotate(head, headPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    head = glm::rotate(head, headRoll, glm::vec3(0.0f, 0.0f, 1.0f));

    // Angular surveillance camera housing + protective top visor hood
    pushBoxPart(parts, head, {0.0f, 0.02f, 0.02f}, {0.26f, 0.22f, 0.30f}, bodyTex, darkArmor);
    pushBoxPart(parts, head, {0.0f, 0.13f, 0.08f}, {0.28f, 0.04f, 0.26f}, bodyTex, jointMetal);

    // BRIGHT EMISSIVE CRIMSON OPTIC EYE (unlit!)
    const float eyeIntensity = pose.isJumpscare ? 5.0f : (chasing ? 3.8f : (alerting ? 4.2f : 2.8f));
    pushBoxPart(parts, head, {0.0f, 0.01f, 0.175f}, {0.11f, 0.09f, 0.05f}, bodyTex,
                {1.0f, 0.18f, 0.12f}, glm::vec3(1.0f, 0.07f, 0.05f) * eyeIntensity, false);
    // Secondary tiny laser rangefinder dot beside main lens
    pushBoxPart(parts, head, {0.09f, -0.05f, 0.165f}, {0.035f, 0.035f, 0.03f}, bodyTex,
                {1.0f, 0.3f, 0.15f}, glm::vec3(1.8f, 0.16f, 0.08f));

    if (outEyeLocalPos != nullptr) {
        *outEyeLocalPos = glm::vec3(head * glm::vec4(0.0f, 0.01f, 0.24f, 1.0f));
    }

    // Hunched hydraulic shoulders + long jointed arms with claws
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 shoulder = glm::translate(chest, glm::vec3(s * 0.35f, 0.18f, 0.02f));
        // Armored shoulder pauldron
        pushBoxPart(parts, shoulder, {s * 0.02f, 0.04f, 0.0f}, {0.20f, 0.16f, 0.24f}, bodyTex, darkArmor);

        float armPitch = -stride * armAmp * s - 0.18f;
        float elbowPitch = -0.45f;
        float armRoll = s * 0.10f;

        if (chasing) {
            armPitch = -0.55f - stride * 0.45f * s;
            elbowPitch = -0.65f;
            armRoll = s * 0.16f;
        } else if (breaking) {
            // Alternating heavy door-bashing slams!
            const float slam = std::sin(phase * 2.2f + (side > 0 ? 0.0f : PI));
            armPitch = -1.25f + 0.55f * slam;
            elbowPitch = -0.55f - 0.35f * std::max(0.0f, slam);
        } else if (pose.isJumpscare) {
            const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
            armPitch = -1.45f - 0.25f * std::sin(jp * 30.0f * s);
            elbowPitch = -0.35f;
            armRoll = s * (0.28f - 0.16f * jp);
        }

        glm::mat4 upperArm = glm::rotate(shoulder, armPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        upperArm = glm::rotate(upperArm, armRoll, glm::vec3(0.0f, 0.0f, 1.0f));
        pushBoxPart(parts, upperArm, {0.0f, -0.28f, 0.0f}, {0.10f, 0.56f, 0.11f}, bodyTex, darkArmor);

        glm::mat4 elbow = glm::translate(upperArm, glm::vec3(0.0f, -0.56f, 0.0f));
        pushBoxPart(parts, elbow, {0.0f, 0.0f, 0.0f}, {0.11f, 0.10f, 0.11f}, bodyTex, jointMetal);
        elbow = glm::rotate(elbow, elbowPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, elbow, {0.0f, -0.30f, 0.0f}, {0.085f, 0.60f, 0.095f}, bodyTex, darkArmor);

        // Wrist + 3 sharp splayed industrial claws
        glm::mat4 wrist = glm::translate(elbow, glm::vec3(0.0f, -0.60f, 0.0f));
        pushBoxPart(parts, wrist, {0.0f, -0.04f, 0.0f}, {0.10f, 0.09f, 0.10f}, bodyTex, jointMetal);
        for (int c = -1; c <= 1; ++c) {
            glm::mat4 claw = glm::translate(wrist, glm::vec3(static_cast<float>(c) * 0.042f, -0.07f, 0.02f));
            claw = glm::rotate(claw, -0.28f, glm::vec3(1.0f, 0.0f, 0.0f));
            claw = glm::rotate(claw, static_cast<float>(c) * 0.16f, glm::vec3(0.0f, 0.0f, 1.0f));
            pushBoxPart(parts, claw, {0.0f, -0.10f, 0.0f}, {0.022f, 0.22f, 0.030f}, bodyTex, clawSteel);
        }
    }

    return parts;
}

// Helper for building Listener ("SUBJECT-04"): hunched (~1.55m) pale/charred blind crawler.
std::vector<MonsterVisualPart> buildListenerParts(const MonsterPoseParams& pose,
                                                  glm::vec3* outEyeLocalPos) {
    std::vector<MonsterVisualPart> parts;
    parts.reserve(30);

    const bool chasing = (pose.state == MonsterState::Chase);
    const bool alerting = (pose.state == MonsterState::Alert);
    const bool breaking = (pose.state == MonsterState::BreakDoor);

    const float phase = pose.animPhase;
    const float stride = std::sin(phase);
    const float strideCos = std::cos(phase);

    float legAmp = chasing ? 0.72f : (alerting ? 0.04f : 0.36f);
    float bobY = std::abs(strideCos) * (chasing ? 0.09f : 0.04f);
    float hunchPitch = chasing ? 0.62f : (alerting ? 0.42f : 0.54f);
    float spineSway = stride * (chasing ? 0.18f : 0.08f);
    float jumpLift = 0.0f;

    if (pose.isJumpscare) {
        const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
        hunchPitch = 0.56f + 0.08f * jp;
        jumpLift = -0.10f * jp;
        spineSway = std::sin(jp * 44.0f) * 0.16f;
        legAmp = 0.22f;
    }

    const TextureId fleshTex = TextureId::ListenerBody;
    const glm::vec3 paleFlesh(0.95f, 0.92f, 0.88f);
    const glm::vec3 charredSinew(0.54f, 0.44f, 0.42f);
    const glm::vec3 darkCavity(0.14f, 0.04f, 0.05f);

    // Low crouched pelvis (~0.76m)
    glm::mat4 pelvis = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.76f + bobY + jumpLift, 0.0f));
    pelvis = glm::rotate(pelvis, spineSway * 0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, pelvis, {0.0f, 0.0f, -0.04f}, {0.34f, 0.18f, 0.24f}, fleshTex, charredSinew);

    // Deeply bent digitigrade feral legs
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        const float hipSwing = -0.58f + stride * legAmp * s;
        const float kneeAngle = 1.15f - stride * legAmp * 0.45f * s;

        glm::mat4 hip = glm::translate(pelvis, glm::vec3(s * 0.17f, -0.04f, -0.04f));
        hip = glm::rotate(hip, hipSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, hip, {0.0f, -0.22f, 0.0f}, {0.10f, 0.46f, 0.12f}, fleshTex, paleFlesh);

        glm::mat4 knee = glm::translate(hip, glm::vec3(0.0f, -0.44f, 0.0f));
        knee = glm::rotate(knee, kneeAngle, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, knee, {0.0f, -0.24f, 0.0f}, {0.075f, 0.48f, 0.09f}, fleshTex, charredSinew);

        glm::mat4 foot = glm::translate(knee, glm::vec3(0.0f, -0.46f, 0.04f));
        foot = glm::rotate(foot, -0.52f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, foot, {0.0f, -0.02f, 0.05f}, {0.11f, 0.06f, 0.24f}, fleshTex, paleFlesh);
    }

    // Curved 2-segment hunched spine torso with protruding bony vertebrae
    glm::mat4 lowerBack = glm::translate(pelvis, glm::vec3(0.0f, 0.08f, 0.0f));
    lowerBack = glm::rotate(lowerBack, hunchPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    lowerBack = glm::rotate(lowerBack, spineSway, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, lowerBack, {0.0f, 0.18f, 0.0f}, {0.26f, 0.36f, 0.22f}, fleshTex, paleFlesh);
    pushBoxPart(parts, lowerBack, {0.0f, 0.18f, -0.13f}, {0.07f, 0.26f, 0.08f}, fleshTex, charredSinew);

    glm::mat4 upperBack = glm::translate(lowerBack, glm::vec3(0.0f, 0.34f, 0.02f));
    upperBack = glm::rotate(upperBack, 0.28f, glm::vec3(1.0f, 0.0f, 0.0f));
    pushBoxPart(parts, upperBack, {0.0f, 0.16f, 0.0f}, {0.42f, 0.36f, 0.28f}, fleshTex, paleFlesh);
    // Hunched spine dorsal ridge
    pushBoxPart(parts, upperBack, {0.0f, 0.20f, -0.16f}, {0.11f, 0.30f, 0.10f}, fleshTex, charredSinew);

    // Oversized twitching acoustic head (no eyes, gaping dark recessed ear-dish/maw!)
    const float twitchAmp = alerting ? 0.95f : (chasing ? 0.65f : 0.45f);
    const float headYaw = pose.isJumpscare
        ? std::sin(pose.jumpscareProgress * 52.0f) * 0.18f
        : (pose.headTwitch * twitchAmp);
    const float headRoll = pose.headTwitch * (alerting ? 0.62f : 0.40f);
    const float headPitch = pose.isJumpscare ? -0.35f : -(hunchPitch + 0.18f);

    glm::mat4 head = glm::translate(upperBack, glm::vec3(0.0f, 0.34f, 0.14f));
    head = glm::rotate(head, headYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    head = glm::rotate(head, headPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    head = glm::rotate(head, headRoll, glm::vec3(0.0f, 0.0f, 1.0f));

    // Gaunt elongated eyeless cranium
    pushBoxPart(parts, head, {0.0f, 0.08f, 0.04f}, {0.28f, 0.32f, 0.28f}, fleshTex, paleFlesh);

    // Flaring acoustic ear-dish plates flanking the head (twitch with alertness!)
    const float earFlare = 0.28f + 0.22f * pose.alertIntensity + 0.12f * std::abs(pose.headTwitch);
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 ear = glm::translate(head, glm::vec3(s * 0.16f, 0.10f, 0.03f));
        ear = glm::rotate(ear, s * earFlare, glm::vec3(0.0f, 1.0f, 0.0f));
        pushBoxPart(parts, ear, {s * 0.05f, 0.0f, 0.02f}, {0.14f, 0.26f, 0.04f}, fleshTex, charredSinew);
    }

    // Dark recessed acoustic maw / hollow cavity across lower face
    const float jawOpen = pose.isJumpscare ? 0.14f : (chasing ? 0.09f : (alerting ? 0.06f : 0.03f));
    pushBoxPart(parts, head, {0.0f, 0.02f, 0.175f}, {0.19f, 0.16f + jawOpen, 0.05f}, fleshTex, darkCavity);

    // Subtle pulsing acoustic vocal organ deep inside maw (faint crimson glow when shrieking/chasing)
    const float vocalPulse = 0.5f + 0.5f * std::sin(phase * 3.8f);
    const float organGlow = pose.isJumpscare ? 2.4f : ((chasing || alerting) ? (0.45f + 0.75f * pose.alertIntensity) * vocalPulse : 0.08f);
    pushBoxPart(parts, head, {0.0f, 0.01f, 0.185f}, {0.08f, 0.07f, 0.03f}, fleshTex,
                {0.85f, 0.16f, 0.18f}, glm::vec3(0.85f, 0.08f, 0.10f) * organGlow, false);

    if (outEyeLocalPos != nullptr) {
        *outEyeLocalPos = glm::vec3(head * glm::vec4(0.0f, 0.04f, 0.22f, 1.0f));
    }

    // Hyper-elongated pale arms dragging/whipping wildly as it crawls/sprints!
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 shoulder = glm::translate(upperBack, glm::vec3(s * 0.27f, 0.22f, 0.04f));

        float armPitch = -0.78f - stride * (chasing ? 0.85f : 0.35f) * s;
        float elbowPitch = chasing ? -0.45f : -0.25f;
        float armRoll = s * (chasing ? 0.24f : 0.14f);

        if (alerting) {
            armPitch = -0.62f;
            elbowPitch = -0.35f;
            armRoll = s * 0.22f;
        } else if (breaking) {
            const float slash = std::sin(phase * 2.8f + (side > 0 ? 0.0f : PI));
            armPitch = -1.55f + 0.65f * slash;
            elbowPitch = -0.40f;
        } else if (pose.isJumpscare) {
            const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
            armPitch = -1.65f + 0.25f * std::sin(jp * 36.0f * s);
            elbowPitch = -0.32f;
            armRoll = s * (0.34f - 0.18f * jp);
        }

        glm::mat4 upperArm = glm::rotate(shoulder, armPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        upperArm = glm::rotate(upperArm, armRoll, glm::vec3(0.0f, 0.0f, 1.0f));
        pushBoxPart(parts, upperArm, {0.0f, -0.29f, 0.0f}, {0.075f, 0.58f, 0.08f}, fleshTex, paleFlesh);

        glm::mat4 elbow = glm::translate(upperArm, glm::vec3(0.0f, -0.58f, 0.0f));
        elbow = glm::rotate(elbow, elbowPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, elbow, {0.0f, -0.36f, 0.0f}, {0.062f, 0.72f, 0.068f}, fleshTex, charredSinew);

        // Long splayed pale bone claws
        glm::mat4 hand = glm::translate(elbow, glm::vec3(0.0f, -0.72f, 0.0f));
        for (int c = -1; c <= 1; ++c) {
            glm::mat4 claw = glm::translate(hand, glm::vec3(static_cast<float>(c) * 0.036f, -0.02f, 0.01f));
            claw = glm::rotate(claw, -0.35f, glm::vec3(1.0f, 0.0f, 0.0f));
            claw = glm::rotate(claw, static_cast<float>(c) * 0.20f, glm::vec3(0.0f, 0.0f, 1.0f));
            pushBoxPart(parts, claw, {0.0f, -0.11f, 0.0f}, {0.018f, 0.24f, 0.022f}, fleshTex, paleFlesh);
        }
    }

    return parts;
}

// Helper for building Revealed Mimic ("UNIT-09"): grotesquely twisted ex-operative
// with snapped-angle skull, elongated split crimson jaw, torn ribcage, and stretched claws.
std::vector<MonsterVisualPart> buildMimicRevealedParts(const MonsterPoseParams& pose,
                                                       glm::vec3* outEyeLocalPos) {
    std::vector<MonsterVisualPart> parts;
    parts.reserve(34);

    const bool revealing = (pose.state == MonsterState::MimicReveal);
    const bool chasing = (pose.state == MonsterState::Chase);
    const bool breaking = (pose.state == MonsterState::BreakDoor);
    const bool searching = (pose.state == MonsterState::Search);

    const float revealT = revealing ? clamp(pose.mimicRevealProgress, 0.0f, 1.0f) : 1.0f;
    const float phase = pose.animPhase;
    const float stride = std::sin(phase);
    const float strideCos = std::cos(phase);

    float legAmp = chasing ? 0.68f : (searching ? 0.30f : (revealing ? 0.06f : 0.38f));
    float bobY = std::abs(strideCos) * (chasing ? 0.09f : 0.04f);
    float hunchPitch = lerp(0.14f, chasing ? 0.42f : 0.30f, revealT);
    float spineTwist = stride * (chasing ? 0.18f : 0.07f);
    float lungeZ = 0.0f;
    float lungeY = 0.0f;

    if (revealing) {
        const float spasm = std::sin(revealT * 34.0f);
        hunchPitch += 0.14f * spasm;
        spineTwist = spasm * 0.24f;
        bobY = 0.0f;
    } else if (breaking) {
        legAmp = 0.10f;
        bobY = 0.0f;
    }

    if (pose.isJumpscare) {
        const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
        legAmp = 0.18f;
        hunchPitch = 0.36f + 0.12f * std::sin(jp * 26.0f);
        spineTwist = std::sin(jp * 44.0f) * 0.22f;
        lungeZ = 0.20f * jp;
        lungeY = -0.08f * jp;
    }

    const TextureId mimicTex = TextureId::MimicRevealed;
    const glm::vec3 tornSuit(0.84f, 0.80f, 0.78f);
    const glm::vec3 rawSinew(0.76f, 0.26f, 0.28f);
    const glm::vec3 paleBone(0.95f, 0.90f, 0.84f);
    const glm::vec3 darkVoid(0.14f, 0.03f, 0.04f);

    // Elongated predatory pelvis (~1.02m)
    const float pelvisY = lerp(0.92f, 1.02f, revealT) + bobY + lungeY;
    glm::mat4 pelvis = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, pelvisY, lungeZ));
    pelvis = glm::rotate(pelvis, spineTwist * 0.4f, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, pelvis, {0.0f, 0.0f, 0.0f}, {0.36f, 0.16f, 0.24f}, mimicTex, tornSuit);

    // Lanky gnarled legs in torn hazmat boots
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        const float hipSwing = stride * legAmp * s - 0.12f * revealT;
        const float kneeBend = std::max(0.16f, (chasing ? 0.62f : 0.38f) - hipSwing * 0.6f);

        glm::mat4 hip = glm::translate(pelvis, glm::vec3(s * 0.15f, -0.05f, 0.0f));
        hip = glm::rotate(hip, hipSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, hip, {0.0f, -0.25f, 0.0f}, {0.11f, 0.50f, 0.13f}, mimicTex, tornSuit);

        glm::mat4 knee = glm::translate(hip, glm::vec3(0.0f, -0.49f, 0.01f));
        knee = glm::rotate(knee, kneeBend, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, knee, {0.0f, -0.26f, -0.01f}, {0.09f, 0.52f, 0.11f}, mimicTex, rawSinew);

        glm::mat4 foot = glm::translate(knee, glm::vec3(0.0f, -0.50f, 0.04f));
        foot = glm::rotate(foot, -kneeBend * 0.45f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, foot, {0.0f, -0.03f, 0.04f}, {0.13f, 0.08f, 0.27f}, mimicTex, tornSuit * 0.72f);
    }

    // Ruptured hunched torso with glowing crimson inner core & torn backpack cables
    glm::mat4 spine = glm::translate(pelvis, glm::vec3(0.0f, 0.07f, 0.0f));
    spine = glm::rotate(spine, hunchPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    spine = glm::rotate(spine, spineTwist, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, spine, {0.0f, 0.16f, 0.0f}, {0.24f, 0.34f, 0.20f}, mimicTex, rawSinew);

    glm::mat4 chest = glm::translate(spine, glm::vec3(0.0f, 0.45f, 0.03f));
    // Torn outer rib-halves flanking a pulsing crimson split cavity
    pushBoxPart(parts, chest, {-0.14f, 0.0f, 0.0f}, {0.20f, 0.46f, 0.26f}, mimicTex, tornSuit);
    pushBoxPart(parts, chest, {0.14f, 0.0f, 0.0f}, {0.20f, 0.46f, 0.26f}, mimicTex, tornSuit);
    const float corePulse = 0.70f + 0.30f * std::sin(phase * 3.4f);
    pushBoxPart(parts, chest, {0.0f, 0.01f, 0.06f}, {0.14f, 0.32f, 0.16f}, mimicTex,
                {1.0f, 0.16f, 0.18f}, glm::vec3(1.65f, 0.08f, 0.12f) * corePulse * revealT);

    // Corrupted shattered backpack + jagged bent antenna rod
    pushBoxPart(parts, chest, {0.0f, 0.03f, -0.18f}, {0.28f, 0.34f, 0.14f}, mimicTex, tornSuit * 0.75f);
    glm::mat4 bentAnt = glm::translate(chest, glm::vec3(-0.11f, 0.24f, -0.19f));
    bentAnt = glm::rotate(bentAnt, 0.38f * revealT, glm::vec3(0.0f, 0.0f, 1.0f));
    pushBoxPart(parts, bentAnt, {0.0f, 0.18f, 0.0f}, {0.025f, 0.36f, 0.025f}, mimicTex, paleBone);

    // Unnaturally snapped / violently twisted neck & split-jaw horror head (~1.92..2.02m)
    glm::mat4 neck = glm::translate(chest, glm::vec3(0.0f, 0.27f, 0.06f));
    pushBoxPart(parts, neck, {0.0f, 0.07f, 0.0f}, {0.10f, 0.18f, 0.10f}, mimicTex, rawSinew);

    const float snapRoll = (0.44f * revealT) + pose.headTwitch * 0.75f;
    const float headYaw = pose.isJumpscare
        ? std::sin(pose.jumpscareProgress * 54.0f) * 0.22f
        : (pose.headTwitch * 0.85f + (revealing ? std::sin(revealT * 28.0f) * 0.35f : 0.0f));
    const float headPitch = pose.isJumpscare ? -0.26f : (-hunchPitch * 0.72f - 0.10f * revealT);

    glm::mat4 head = glm::translate(neck, glm::vec3(0.0f, 0.18f, 0.05f));
    head = glm::rotate(head, headYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    head = glm::rotate(head, headPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    head = glm::rotate(head, snapRoll, glm::vec3(0.0f, 0.0f, 1.0f));

    // Upper distorted cranium / cracked visor helmet shell
    pushBoxPart(parts, head, {0.0f, 0.09f, 0.01f}, {0.25f, 0.20f, 0.27f}, mimicTex, paleBone);

    // Unhinged elongated split lower jaw opening wide into a glowing crimson void!
    const float jawDrop = lerp(0.04f, pose.isJumpscare ? 0.22f : (chasing ? 0.17f : 0.14f), revealT);
    glm::mat4 lowerJaw = glm::translate(head, glm::vec3(0.0f, -0.04f - jawDrop * 0.45f, 0.04f));
    lowerJaw = glm::rotate(lowerJaw, 0.35f + jawDrop * 1.4f, glm::vec3(1.0f, 0.0f, 0.0f));
    pushBoxPart(parts, lowerJaw, {0.0f, -0.05f, 0.05f}, {0.20f, 0.12f, 0.24f}, mimicTex, paleBone * 0.90f);

    // Split lateral mandible cheeks flanking the gaping crimson mouth
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 mandible = glm::translate(head, glm::vec3(s * (0.10f + 0.04f * revealT), -0.02f - jawDrop * 0.25f, 0.09f));
        mandible = glm::rotate(mandible, s * (0.28f * revealT), glm::vec3(0.0f, 1.0f, 0.0f));
        pushBoxPart(parts, mandible, {0.0f, 0.0f, 0.04f}, {0.055f, 0.16f + jawDrop * 0.5f, 0.14f}, mimicTex, rawSinew);
    }

    // Deep dark maw recess + intense emissive crimson void core inside the split jaw!
    const float mawGlow = pose.isJumpscare ? 5.2f : (revealing ? 4.4f : (chasing ? 3.8f : 2.6f));
    pushBoxPart(parts, head, {0.0f, -0.01f - jawDrop * 0.22f, 0.125f},
                {0.15f, 0.12f + jawDrop * 0.85f, 0.08f}, mimicTex, darkVoid);
    pushBoxPart(parts, head, {0.0f, -0.01f - jawDrop * 0.22f, 0.155f},
                {0.10f, 0.09f + jawDrop * 0.55f, 0.05f}, mimicTex,
                {1.0f, 0.12f, 0.14f}, glm::vec3(1.0f, 0.06f, 0.09f) * mawGlow * revealT, false);

    // Twin asymmetric pinprick glowing crimson eyes behind shattered visor
    pushBoxPart(parts, head, {-0.058f, 0.105f, 0.148f}, {0.036f, 0.024f, 0.025f}, mimicTex,
                {1.0f, 0.3f, 0.25f}, glm::vec3(2.8f, 0.22f, 0.18f) * revealT);
    pushBoxPart(parts, head, {0.062f, 0.092f, 0.148f}, {0.038f, 0.028f, 0.025f}, mimicTex,
                {1.0f, 0.3f, 0.25f}, glm::vec3(2.8f, 0.22f, 0.18f) * revealT);

    if (outEyeLocalPos != nullptr) {
        *outEyeLocalPos = glm::vec3(head * glm::vec4(0.0f, 0.01f, 0.22f, 1.0f));
    }

    // Stretched grotesque clawed arms (~1.35m reach when revealed!)
    const float upperLen = lerp(0.38f, 0.56f, revealT);
    const float foreLen = lerp(0.36f, 0.68f, revealT);
    const float clawLen = lerp(0.06f, 0.26f, revealT);

    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 shoulder = glm::translate(chest, glm::vec3(s * 0.29f, 0.18f, 0.03f));

        float armPitch = -0.50f - stride * (chasing ? 0.72f : 0.32f) * s;
        float elbowPitch = chasing ? -0.58f : -0.40f;
        float armRoll = s * (0.18f + 0.14f * revealT);

        if (revealing) {
            armPitch = -0.95f - 0.35f * revealT;
            elbowPitch = -0.35f;
            armRoll = s * (0.45f * revealT);
        } else if (breaking) {
            const float slam = std::sin(phase * 2.6f + (side > 0 ? 0.0f : PI));
            armPitch = -1.42f + 0.60f * slam;
            elbowPitch = -0.45f;
        } else if (pose.isJumpscare) {
            const float jp = clamp(pose.jumpscareProgress, 0.0f, 1.0f);
            armPitch = -1.60f + 0.26f * std::sin(jp * 38.0f * s);
            elbowPitch = -0.30f;
            armRoll = s * (0.36f - 0.18f * jp);
        }

        glm::mat4 upperArm = glm::rotate(shoulder, armPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        upperArm = glm::rotate(upperArm, armRoll, glm::vec3(0.0f, 0.0f, 1.0f));
        pushBoxPart(parts, upperArm, {0.0f, -upperLen * 0.5f, 0.0f},
                    {0.088f, upperLen, 0.095f}, mimicTex, tornSuit);

        glm::mat4 elbow = glm::translate(upperArm, glm::vec3(0.0f, -upperLen, 0.0f));
        elbow = glm::rotate(elbow, elbowPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, elbow, {0.0f, -foreLen * 0.5f, 0.0f},
                    {0.070f, foreLen, 0.078f}, mimicTex, rawSinew);

        glm::mat4 wrist = glm::translate(elbow, glm::vec3(0.0f, -foreLen, 0.0f));
        for (int c = -1; c <= 1; ++c) {
            glm::mat4 claw = glm::translate(wrist, glm::vec3(static_cast<float>(c) * 0.036f, -0.02f, 0.015f));
            claw = glm::rotate(claw, -0.34f, glm::vec3(1.0f, 0.0f, 0.0f));
            claw = glm::rotate(claw, static_cast<float>(c) * 0.22f, glm::vec3(0.0f, 0.0f, 1.0f));
            pushBoxPart(parts, claw, {0.0f, -clawLen * 0.5f, 0.0f},
                        {0.020f, clawLen, 0.026f}, mimicTex, paleBone);
        }
    }

    return parts;
}

// Helper for building the Watcher ("UNIT-13"): pale eyeless statue with over-long arms.
std::vector<MonsterVisualPart> buildWatcherParts(const MonsterPoseParams& pose,
                                                 glm::vec3* outEyeLocalPos) {
    std::vector<MonsterVisualPart> parts;
    parts.reserve(16);

    const TextureId stone = TextureId::FloorConcrete;
    const glm::vec3 pale(1.55f, 1.52f, 1.45f);
    const glm::vec3 shade(0.95f, 0.94f, 0.92f);
    const glm::vec3 hollow(0.02f, 0.02f, 0.02f);

    const float lunge = pose.isJumpscare ? clamp(pose.jumpscareProgress, 0.0f, 1.0f) : 0.0f;
    // The pose only changes while it moves, so it looks different every time you turn around.
    const float armPose = pose.isJumpscare ? 1.55f : 0.35f + 0.85f * std::abs(std::sin(pose.animPhase * 0.37f));
    const float headTilt = 0.28f * std::sin(pose.animPhase * 0.23f);

    const glm::mat4 root = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.22f * lunge));

    pushBoxPart(parts, root, {0.0f, 0.05f, 0.0f}, {0.52f, 0.10f, 0.40f}, stone, shade);
    pushBoxPart(parts, root, {0.0f, 0.62f, 0.0f}, {0.36f, 1.06f, 0.24f}, stone, pale);
    pushBoxPart(parts, root, {0.0f, 1.45f, 0.0f}, {0.46f, 0.66f, 0.26f}, stone, pale);
    pushBoxPart(parts, root, {0.0f, 1.86f, 0.0f}, {0.12f, 0.18f, 0.12f}, stone, shade);

    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        glm::mat4 shoulder = glm::translate(root, glm::vec3(s * 0.31f, 1.72f, 0.0f));
        shoulder = glm::rotate(shoulder, -armPose * (side < 0 ? 1.0f : 0.75f), glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, shoulder, {0.0f, -0.48f, 0.0f}, {0.10f, 0.96f, 0.10f}, stone, pale);
        pushBoxPart(parts, shoulder, {0.0f, -1.06f, 0.02f}, {0.15f, 0.22f, 0.08f}, stone, shade);
    }

    glm::mat4 head = glm::translate(root, glm::vec3(0.0f, 2.16f, 0.0f));
    head = glm::rotate(head, headTilt + pose.headTwitch, glm::vec3(0.0f, 0.0f, 1.0f));
    pushBoxPart(parts, head, {0.0f, 0.0f, 0.0f}, {0.28f, 0.44f, 0.26f}, stone, pale);
    for (int side = -1; side <= 1; side += 2) {
        pushBoxPart(parts, head, {static_cast<float>(side) * 0.068f, 0.05f, 0.132f},
                    {0.07f, 0.09f, 0.012f}, stone, hollow);
    }
    pushBoxPart(parts, head, {0.0f, -0.12f, 0.132f}, {0.06f, 0.10f + 0.12f * lunge, 0.012f}, stone, hollow);

    if (outEyeLocalPos != nullptr) {
        *outEyeLocalPos = glm::vec3(0.0f, 2.20f, 0.14f);
    }
    return parts;
}

} // namespace

// ============================================================================
// Mesh
// ============================================================================

Mesh::~Mesh() {
    destroy();
}

Mesh::Mesh(Mesh&& other) noexcept
    : m_vao(std::exchange(other.m_vao, 0)),
      m_vbo(std::exchange(other.m_vbo, 0)),
      m_vertexCount(std::exchange(other.m_vertexCount, 0)) {}

Mesh& Mesh::operator=(Mesh&& other) noexcept {
    if (this != &other) {
        destroy();
        m_vao = std::exchange(other.m_vao, 0);
        m_vbo = std::exchange(other.m_vbo, 0);
        m_vertexCount = std::exchange(other.m_vertexCount, 0);
    }
    return *this;
}

void Mesh::upload(const std::vector<Vertex>& vertices) {
    if (vertices.empty()) {
        destroy();
        return;
    }

    if (m_vao == 0) {
        glGenVertexArrays(1, &m_vao);
    }
    if (m_vbo == 0) {
        glGenBuffers(1, &m_vbo);
    }

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
                 vertices.data(),
                 GL_STATIC_DRAW);

    const auto stride = static_cast<GLsizei>(sizeof(Vertex));

    // location 0: position (vec3)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(offsetof(Vertex, pos)));

    // location 1: normal (vec3)
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(offsetof(Vertex, normal)));

    // location 2: uv (vec2)
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(offsetof(Vertex, uv)));

    // location 3: vertex color (vec3)
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(offsetof(Vertex, color)));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    m_vertexCount = static_cast<GLsizei>(vertices.size());
}

void Mesh::draw() const {
    if (m_vao == 0 || m_vertexCount <= 0) {
        return;
    }
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, m_vertexCount);
    glBindVertexArray(0);
}

void Mesh::destroy() noexcept {
    if (m_vbo != 0) {
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
    }
    if (m_vao != 0) {
        glDeleteVertexArrays(1, &m_vao);
        m_vao = 0;
    }
    m_vertexCount = 0;
}

// ============================================================================
// BunkerMeshBuilder
// ============================================================================

TextureId BunkerMeshBuilder::sectorWallTexture(SectorId sector) noexcept {
    switch (sector) {
        case SectorId::SectorA: return TextureId::WallSectorA;
        case SectorId::SectorB: return TextureId::WallSectorB;
        case SectorId::SectorC: return TextureId::WallSectorC;
        case SectorId::SectorD: return TextureId::WallSectorD;
    }
    return TextureId::WallSectorA;
}

TextureId BunkerMeshBuilder::sectorSignTexture(SectorId sector) noexcept {
    switch (sector) {
        case SectorId::SectorA: return TextureId::SignSectorA;
        case SectorId::SectorB: return TextureId::SignSectorB;
        case SectorId::SectorC: return TextureId::SignSectorC;
        case SectorId::SectorD: return TextureId::SignSectorD;
    }
    return TextureId::SignSectorA;
}

TextureId BunkerMeshBuilder::loreGraffitiTexture(LoreGraffitiType type) noexcept {
    switch (type) {
        case LoreGraffitiType::DontAnswer:    return TextureId::GraffitiDontAnswer;
        case LoreGraffitiType::TallyMarks:    return TextureId::GraffitiTallyMarks;
        case LoreGraffitiType::NotHisVoice:   return TextureId::GraffitiNotHisVoice;
        case LoreGraffitiType::NoExit:        return TextureId::GraffitiNoExit;
        case LoreGraffitiType::TwoSignatures: return TextureId::GraffitiTwoSignatures;
        case LoreGraffitiType::CountSteps:    return TextureId::GraffitiCountSteps;
    }
    return TextureId::GraffitiDontAnswer;
}

std::vector<TexturedBatch> BunkerMeshBuilder::buildStaticBunker(const BunkerMap& map) {
    std::array<std::vector<Vertex>, TEXTURE_COUNT> buckets;
    auto bucketOf = [&](TextureId id) -> std::vector<Vertex>& {
        return buckets[static_cast<std::size_t>(id)];
    };

    const float H = WALL_HEIGHT;

    // 1. Walkable cells: floors, ceilings, and culled boundary walls.
    for (int gz = 0; gz < map.height; ++gz) {
        for (int gx = 0; gx < map.width; ++gx) {
            if (!map.isWalkable(gx, gz)) {
                continue;
            }

            const float x0 = static_cast<float>(gx) * TILE_SIZE;
            const float x1 = x0 + TILE_SIZE;
            const float z0 = static_cast<float>(gz) * TILE_SIZE;
            const float z1 = z0 + TILE_SIZE;

            const CellType ct = map.cellAt(gx, gz);
            const SectorId sec = map.getSector(gx, gz);

            // Floor (FloorGrate in rooms & exit airlock, FloorConcrete in corridors & doorways)
            const TextureId floorTex = (ct == CellType::RoomFloor || ct == CellType::ExitAirlock)
                ? TextureId::FloorGrate
                : TextureId::FloorConcrete;
            const glm::vec3 aoSW = floorCornerAo(map, gx, gz, -1, 1);
            const glm::vec3 aoSE = floorCornerAo(map, gx, gz, 1, 1);
            const glm::vec3 aoNE = floorCornerAo(map, gx, gz, 1, -1);
            const glm::vec3 aoNW = floorCornerAo(map, gx, gz, -1, -1);
            appendQuad(bucketOf(floorTex),
                       {x0, 0.0f, z1}, {x1, 0.0f, z1}, {x1, 0.0f, z0}, {x0, 0.0f, z0},
                       {0.0f, 1.0f, 0.0f},
                       {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                       aoSW, aoSE, aoNE, aoNW);

            // Ceiling panel
            const glm::vec3 ceilTint(0.84f, 0.85f, 0.87f);
            appendQuadUniform(bucketOf(TextureId::CeilingPanel),
                              {x0, H, z0}, {x1, H, z0}, {x1, H, z1}, {x0, H, z1},
                              {0.0f, -1.0f, 0.0f},
                              {0.0f, 0.0f}, {1.0f, 1.0f},
                              ceilTint);

            // Boundary wall faces ONLY where walkable meets wall.
            auto& wallBucket = bucketOf(sectorWallTexture(sec));
            const glm::vec3 wallBottom(0.94f, 0.94f, 0.94f);
            const glm::vec3 wallTop(0.92f, 0.92f, 0.94f);

            // North wall (gz - 1 is wall) -> normal +Z
            if (map.isWall(gx, gz - 1)) {
                appendQuad(wallBucket,
                           {x0, 0.0f, z0}, {x1, 0.0f, z0}, {x1, H, z0}, {x0, H, z0},
                           {0.0f, 0.0f, 1.0f},
                           {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                           wallBottom, wallBottom, wallTop, wallTop);
            }

            // South wall (gz + 1 is wall) -> normal -Z
            if (map.isWall(gx, gz + 1)) {
                appendQuad(wallBucket,
                           {x1, 0.0f, z1}, {x0, 0.0f, z1}, {x0, H, z1}, {x1, H, z1},
                           {0.0f, 0.0f, -1.0f},
                           {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                           wallBottom, wallBottom, wallTop, wallTop);
            }

            // West wall (gx - 1 is wall) -> normal +X
            if (map.isWall(gx - 1, gz)) {
                appendQuad(wallBucket,
                           {x0, 0.0f, z1}, {x0, 0.0f, z0}, {x0, H, z0}, {x0, H, z1},
                           {1.0f, 0.0f, 0.0f},
                           {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                           wallBottom, wallBottom, wallTop, wallTop);
            }

            // East wall (gx + 1 is wall) -> normal -X
            if (map.isWall(gx + 1, gz)) {
                appendQuad(wallBucket,
                           {x1, 0.0f, z0}, {x1, 0.0f, z1}, {x1, H, z1}, {x1, H, z0},
                           {-1.0f, 0.0f, 0.0f},
                           {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                           wallBottom, wallBottom, wallTop, wallTop);
            }
        }
    }

    // 2. Heavy steel blast doorframes around every DoorData cell.
    auto& metalBucket = bucketOf(TextureId::LockerSide);
    const glm::vec3 frameTint(0.56f, 0.58f, 0.62f);
    for (const auto& door : map.doors) {
        const float yaw = (door.orientation == DoorOrientation::NorthSouth) ? 0.0f : HALF_PI;
        glm::mat4 base = glm::translate(glm::mat4(1.0f), door.worldPos);
        base = glm::rotate(base, yaw, glm::vec3(0.0f, 1.0f, 0.0f));

        const float halfSpan = TILE_SIZE * 0.5f;
        const float jambW = 0.11f;
        const float frameHalfD = 0.18f;
        const float lintelH = 0.22f;

        // Left & right side jambs anchored against flanking walls
        appendBox(metalBucket,
                  {-halfSpan, 0.0f, -frameHalfD},
                  {-halfSpan + jambW, H - lintelH, frameHalfD},
                  base, frameTint);
        appendBox(metalBucket,
                  {halfSpan - jambW, 0.0f, -frameHalfD},
                  {halfSpan, H - lintelH, frameHalfD},
                  base, frameTint);
        // Overhead steel header lintel
        appendBox(metalBucket,
                  {-halfSpan, H - lintelH, -frameHalfD - 0.02f},
                  {halfSpan, H, frameHalfD + 0.02f},
                  base, frameTint * 0.92f);
    }

    // 3. Static architectural props: pillars, ceiling pipes, server racks, sector/exit signs.
    for (const auto& prop : map.props) {
        switch (prop.type) {
            case PropType::Pillar: {
                glm::mat4 base = glm::translate(glm::mat4(1.0f), prop.pos);
                base = glm::rotate(base, prop.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

                const float hx = std::max(0.10f, prop.scale.x * 0.5f);
                const float hz = std::max(0.10f, prop.scale.z * 0.5f);
                const float ph = (prop.scale.y > 0.1f) ? prop.scale.y : H;
                const float capH = 0.22f;

                // Main concrete pillar shaft
                appendBox(bucketOf(sectorWallTexture(prop.sector)),
                          {-hx, capH, -hz}, {hx, ph - capH, hz},
                          base, glm::vec3(0.84f, 0.85f, 0.86f),
                          nullptr, glm::vec3(1.0f), glm::vec2(0.5f, 1.0f));

                // Reinforced steel plinth & capital
                appendBox(bucketOf(TextureId::CeilingPanel),
                          {-(hx + 0.04f), 0.0f, -(hz + 0.04f)},
                          {hx + 0.04f, capH, hz + 0.04f},
                          base, glm::vec3(0.70f, 0.72f, 0.74f));
                appendBox(bucketOf(TextureId::CeilingPanel),
                          {-(hx + 0.04f), ph - capH, -(hz + 0.04f)},
                          {hx + 0.04f, ph, hz + 0.04f},
                          base, glm::vec3(0.70f, 0.72f, 0.74f));
                break;
            }

            case PropType::CeilingPipe: {
                glm::mat4 base = glm::translate(glm::mat4(1.0f), prop.pos);
                base = glm::rotate(base, prop.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

                const float len = (prop.scale.z > 0.1f) ? prop.scale.z : TILE_SIZE;
                const float radius = std::max(0.05f, prop.scale.x * 0.55f);
                auto& pipeBucket = bucketOf(TextureId::PipeRust);

                // Primary rusty octagonal conduit pipe along local Z
                appendCylinderZ(pipeBucket, radius, -len * 0.5f, len * 0.5f, 8,
                                base, glm::vec3(0.92f, 0.90f, 0.88f), 2.0f);

                // Companion thinner hydraulic line alongside primary pipe
                const glm::mat4 subPipe = glm::translate(base, glm::vec3(-0.22f, 0.03f, 0.0f));
                appendCylinderZ(pipeBucket, radius * 0.56f, -len * 0.5f, len * 0.5f, 6,
                                subPipe, glm::vec3(0.75f, 0.74f, 0.72f), 2.0f);

                // Ceiling clamp hangers anchoring pipe to ceiling
                const float topGap = std::max(0.10f, H - prop.pos.y);
                for (float zOff : {-len * 0.30f, len * 0.30f}) {
                    appendBox(metalBucket,
                              {-0.29f, -radius * 0.3f, zOff - 0.03f},
                              {radius + 0.03f, topGap, zOff + 0.03f},
                              base, glm::vec3(0.52f, 0.54f, 0.56f));
                }
                break;
            }

            case PropType::ServerRack: {
                glm::mat4 base = glm::translate(glm::mat4(1.0f), prop.pos);
                base = glm::rotate(base, prop.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

                const float hx = std::max(0.25f, prop.scale.x * 0.5f);
                const float sy = std::max(0.80f, prop.scale.y);
                const float hz = std::max(0.20f, prop.scale.z * 0.5f);

                // Front (+Z) gets LED mainframe ServerRack texture; sides/top get dark steel.
                appendBox(metalBucket,
                          {-hx, 0.0f, -hz}, {hx, sy, hz},
                          base, glm::vec3(0.46f, 0.48f, 0.52f),
                          &bucketOf(TextureId::ServerRack), glm::vec3(1.0f));
                break;
            }

            case PropType::SectorSign:
            case PropType::ExitSign: {
                const bool isExit = (prop.type == PropType::ExitSign);
                glm::vec3 signPos = prop.pos;
                float width = std::max(0.95f, prop.scale.x);
                float height = isExit ? 0.68f : 0.78f;

                if (isExit) {
                    // Position Exit sign cleanly above the 2.30m exit airlock gate.
                    signPos.y = std::clamp(std::max(signPos.y, 2.68f), 2.55f, H - height * 0.5f - 0.08f);
                }

                // Ensure at least +0.025m clearance from backing wall to eliminate z-fighting.
                glm::mat4 base = glm::translate(glm::mat4(1.0f), signPos + prop.normal * 0.01f);
                base = glm::rotate(base, prop.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

                const float hw = width * 0.5f;
                const float hh = height * 0.5f;
                const TextureId signTex = isExit ? TextureId::SignExit : sectorSignTexture(prop.sector);

                // Thin dark metal mounting plate with front textured sign face at z = +0.018m.
                appendBox(metalBucket,
                          {-hw, -hh, -0.015f}, {hw, hh, 0.018f},
                          base, glm::vec3(0.45f, 0.47f, 0.48f),
                          &bucketOf(signTex), glm::vec3(1.0f));
                break;
            }
        }
    }

    // 4. Wall Graffiti Decals (alpha-cutout quads offset +0.025m off backing wall).
    for (const auto& g : map.loreGraffiti) {
        glm::mat4 base = glm::translate(glm::mat4(1.0f), g.pos);
        base = glm::rotate(base, g.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(base)));
        const float hw = std::max(0.45f, g.width * 0.5f);
        const float hh = std::max(0.28f, g.height * 0.5f);

        appendTransformedQuad(bucketOf(loreGraffitiTexture(g.type)),
                              base, normalMat,
                              {-hw, -hh, 0.0f}, {hw, -hh, 0.0f},
                              {hw, hh, 0.0f}, {-hw, hh, 0.0f},
                              {0.0f, 0.0f, 1.0f},
                              {0.0f, 0.0f}, {1.0f, 1.0f},
                              glm::vec3(0.95f));
    }

    // 5. Static LockerScratch decals for LockerScratch micro-clues.
    for (const auto& clue : map.loreClues) {
        if (clue.propType != LorePropType::LockerScratch) {
            continue;
        }
        glm::mat4 base = glm::translate(glm::mat4(1.0f), clue.pos);
        base = glm::rotate(base, clue.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(base)));
        constexpr float hw = 0.24f;
        constexpr float hh = 0.14f;

        appendTransformedQuad(bucketOf(TextureId::LoreLockerScratch),
                              base, normalMat,
                              {-hw, -hh, 0.0f}, {hw, -hh, 0.0f},
                              {hw, hh, 0.0f}, {-hw, hh, 0.0f},
                              {0.0f, 0.0f, 1.0f},
                              {0.0f, 0.0f}, {1.0f, 1.0f},
                              glm::vec3(0.96f));
    }

    // 6. Pure-Visual Environmental Easter-Egg Props (zero collision, zero lights).
    for (const auto& vp : map.loreVisualProps) {
        glm::mat4 base = glm::translate(glm::mat4(1.0f), vp.pos);
        base = glm::rotate(base, vp.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

        switch (vp.type) {
            case LoreVisualPropType::CrackedVisor: {
                // Tilted shattered Operative helmet shell + fractured visor + scattered glass shards
                const TextureId suitTex = (vp.sector == SectorId::SectorC || vp.sector == SectorId::SectorD)
                    ? TextureId::SurvivorSuitClient
                    : TextureId::SurvivorSuitHost;
                glm::mat4 helmetMat = glm::translate(base, glm::vec3(0.0f, 0.11f, 0.0f));
                helmetMat = glm::rotate(helmetMat, 0.48f, glm::vec3(1.0f, 0.0f, 0.0f));
                helmetMat = glm::rotate(helmetMat, -0.22f, glm::vec3(0.0f, 0.0f, 1.0f));

                appendBox(bucketOf(suitTex),
                          {-0.13f, -0.105f, -0.14f}, {0.13f, 0.105f, 0.14f},
                          helmetMat, glm::vec3(0.58f, 0.60f, 0.58f));
                // Fractured dark visor plate mounted on front (+Z) of helmet
                appendBox(bucketOf(TextureId::LoreCrackedVisor),
                          {-0.095f, -0.050f, 0.132f}, {0.095f, 0.050f, 0.156f},
                          helmetMat, glm::vec3(0.86f, 0.90f, 0.92f));
                // Dead dark-crimson temple beacon nub (no point light, no emissive)
                appendBox(metalBucket,
                          {0.125f, 0.01f, 0.04f}, {0.149f, 0.034f, 0.064f},
                          helmetMat, glm::vec3(0.45f, 0.06f, 0.06f));

                // Two flat fractured glass visor shards resting nearby on the bunker floor
                glm::mat4 shard1 = glm::translate(base, glm::vec3(0.18f, 0.005f, 0.15f));
                shard1 = glm::rotate(shard1, 0.65f, glm::vec3(0.0f, 1.0f, 0.0f));
                appendBox(bucketOf(TextureId::LoreCrackedVisor),
                          {-0.035f, 0.0f, -0.022f}, {0.035f, 0.008f, 0.022f},
                          shard1, glm::vec3(0.75f, 0.80f, 0.84f));

                glm::mat4 shard2 = glm::translate(base, glm::vec3(-0.15f, 0.005f, 0.22f));
                shard2 = glm::rotate(shard2, -1.10f, glm::vec3(0.0f, 1.0f, 0.0f));
                appendBox(bucketOf(TextureId::LoreCrackedVisor),
                          {-0.028f, 0.0f, -0.018f}, {0.028f, 0.008f, 0.018f},
                          shard2, glm::vec3(0.72f, 0.78f, 0.82f));
                break;
            }

            case LoreVisualPropType::OilRustStain: {
                const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(base)));
                auto& stainBucket = bucketOf(TextureId::LoreOilRustStain);

                // Flush floor bio-oil / charred drag stain extending outward (+Z) from wall base
                appendTransformedQuad(stainBucket,
                                      base, normalMat,
                                      {-0.48f, 0.012f, 1.24f}, {0.48f, 0.012f, 1.24f},
                                      {0.48f, 0.012f, 0.02f}, {-0.48f, 0.012f, 0.02f},
                                      {0.0f, 1.0f, 0.0f},
                                      {0.0f, 0.0f}, {1.0f, 1.0f},
                                      glm::vec3(0.92f));

                // Vertical seepage smear along lower backing wall
                appendTransformedQuad(stainBucket,
                                      base, normalMat,
                                      {-0.34f, 0.04f, 0.024f}, {0.34f, 0.04f, 0.024f},
                                      {0.34f, 0.80f, 0.024f}, {-0.34f, 0.80f, 0.024f},
                                      {0.0f, 0.0f, 1.0f},
                                      {0.0f, 0.0f}, {1.0f, 1.0f},
                                      glm::vec3(0.92f));

                // Pried-open rusty lower wall vent frame with 2 bent steel louver bars
                auto& pipeBucket = bucketOf(TextureId::PipeRust);
                const glm::vec3 ventTint(0.72f, 0.68f, 0.64f);
                // Dark vent cavity plate flush on wall
                appendBox(metalBucket, {-0.24f, 0.11f, 0.004f}, {0.24f, 0.43f, 0.022f},
                          base, glm::vec3(0.08f, 0.09f, 0.10f));
                // Perimeter vent frame bars (top, bottom, left, right)
                appendBox(pipeBucket, {-0.26f, 0.42f, 0.005f}, {0.26f, 0.46f, 0.042f}, base, ventTint);
                appendBox(pipeBucket, {-0.26f, 0.08f, 0.005f}, {0.26f, 0.12f, 0.042f}, base, ventTint);
                appendBox(pipeBucket, {-0.26f, 0.12f, 0.005f}, {-0.22f, 0.42f, 0.042f}, base, ventTint);
                appendBox(pipeBucket, {0.22f, 0.12f, 0.005f}, {0.26f, 0.42f, 0.042f}, base, ventTint);

                // Two pried/bent steel louver bars angled outward into the corridor
                glm::mat4 bar1 = glm::translate(base, glm::vec3(-0.02f, 0.22f, 0.055f));
                bar1 = glm::rotate(bar1, 0.36f, glm::vec3(0.0f, 1.0f, 0.0f));
                bar1 = glm::rotate(bar1, 0.14f, glm::vec3(0.0f, 0.0f, 1.0f));
                appendBox(pipeBucket, {-0.22f, -0.016f, -0.014f}, {0.22f, 0.016f, 0.014f}, bar1, ventTint);

                glm::mat4 bar2 = glm::translate(base, glm::vec3(0.03f, 0.34f, 0.048f));
                bar2 = glm::rotate(bar2, -0.28f, glm::vec3(0.0f, 1.0f, 0.0f));
                bar2 = glm::rotate(bar2, -0.18f, glm::vec3(0.0f, 0.0f, 1.0f));
                appendBox(pipeBucket, {-0.21f, -0.016f, -0.014f}, {0.21f, 0.016f, 0.014f}, bar2, ventTint);
                break;
            }

            case LoreVisualPropType::DeadGlowstick: {
                // Spent, snapped glowstick in impossible pale cold blue-violet (zero light, zero emissive!)
                auto& gsBucket = bucketOf(TextureId::Glowstick);
                const glm::vec3 deadViolet(0.28f, 0.32f, 0.56f);
                const glm::vec3 capTint(0.18f, 0.20f, 0.22f);

                // Left snapped half (angled -7 deg)
                glm::mat4 leftHalf = glm::translate(base, glm::vec3(-0.060f, 0.022f, 0.004f));
                leftHalf = glm::rotate(leftHalf, -0.12f, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::mat4 leftCyl = glm::rotate(leftHalf, HALF_PI, glm::vec3(0.0f, 1.0f, 0.0f));
                appendCylinderZ(gsBucket, 0.021f, -0.058f, 0.058f, 6, leftCyl, deadViolet, 1.0f);
                appendBox(metalBucket, {-0.074f, -0.023f, -0.023f}, {-0.056f, 0.023f, 0.023f}, leftHalf, capTint);

                // Right snapped half (angled +7 deg, ~14 deg fracture kink)
                glm::mat4 rightHalf = glm::translate(base, glm::vec3(0.060f, 0.022f, -0.004f));
                rightHalf = glm::rotate(rightHalf, 0.12f, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::mat4 rightCyl = glm::rotate(rightHalf, HALF_PI, glm::vec3(0.0f, 1.0f, 0.0f));
                appendCylinderZ(gsBucket, 0.021f, -0.058f, 0.058f, 6, rightCyl, deadViolet, 1.0f);
                appendBox(metalBucket, {0.056f, -0.023f, -0.023f}, {0.074f, 0.023f, 0.023f}, rightHalf, capTint);
                break;
            }
        }
    }

    // Upload non-empty texture buckets into GPU batches.
    std::vector<TexturedBatch> batches;
    batches.reserve(TEXTURE_COUNT);
    for (std::size_t i = 0; i < TEXTURE_COUNT; ++i) {
        if (buckets[i].empty()) {
            continue;
        }
        TexturedBatch batch;
        batch.texture = static_cast<TextureId>(i);
        batch.mesh.upload(buckets[i]);
        batches.push_back(std::move(batch));
    }

    return batches;
}

Mesh BunkerMeshBuilder::buildBoxMesh(const glm::vec3& halfExtents, const glm::vec3& tint) {
    std::vector<Vertex> verts;
    verts.reserve(36);
    appendBox(verts, -halfExtents, halfExtents, glm::mat4(1.0f), tint);
    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildDoorMesh() {
    std::vector<Vertex> verts;
    verts.reserve(36);
    // Heavy metal blast door panel: TILE_SIZE x WALL_HEIGHT x 0.22
    // Slight vertical trim (-0.015m at top) prevents ceiling z-fighting while matching full height.
    const float hx = TILE_SIZE * 0.5f;
    const float hz = 0.11f;
    appendBox(verts,
              {-hx, 0.005f, -hz},
              {hx, WALL_HEIGHT - 0.015f, hz},
              glm::mat4(1.0f),
              glm::vec3(1.0f));
    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildVaultDoorMesh() {
    std::vector<Vertex> verts;
    verts.reserve(252);
    // Thick reinforced Co-op Supply Vault door panel (TILE_SIZE x WALL_HEIGHT x 0.34)
    // with heavy horizontal double locking bolt beams on both front (+Z) and back (-Z) faces.
    const float hx = TILE_SIZE * 0.5f;
    const float hz = 0.165f;
    const glm::mat4 identity(1.0f);
    appendBox(verts,
              {-hx, 0.005f, -hz},
              {hx, WALL_HEIGHT - 0.015f, hz},
              identity,
              glm::vec3(1.0f));

    // Twin protruding horizontal armor bolt ribs on both sides of the vault slab.
    const glm::vec3 boltTint(0.84f, 0.87f, 0.90f);
    for (float faceSign : {-1.0f, 1.0f}) {
        const float zInner = faceSign * hz;
        const float zOuter = faceSign * (hz + 0.055f);
        const float z0 = std::min(zInner, zOuter);
        const float z1 = std::max(zInner, zOuter);
        // Lower & upper locking bars
        appendBox(verts, {-hx + 0.12f, 0.88f, z0}, {hx - 0.12f, 1.12f, z1}, identity, boltTint);
        appendBox(verts, {-hx + 0.12f, 2.02f, z0}, {hx - 0.12f, 2.26f, z1}, identity, boltTint);
        // Central armored lock housing
        appendBox(verts, {-0.42f, 1.24f, z0}, {0.42f, 1.88f, z1}, identity, glm::vec3(0.76f, 0.78f, 0.82f));
    }

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildDualConsoleMesh() {
    std::vector<Vertex> verts;
    verts.reserve(252);

    const glm::mat4 identity(1.0f);
    const glm::vec3 plinthTint(0.42f, 0.46f, 0.50f);
    const glm::vec3 chassisTint(0.62f, 0.66f, 0.70f);
    const glm::vec3 cowlTint(0.48f, 0.52f, 0.56f);

    // Heavy bolted floor plinth base (y = 0.00..0.12)
    appendBox(verts, {-0.40f, 0.0f, -0.30f}, {0.40f, 0.12f, 0.30f}, identity, plinthTint);
    // Main waist-high steel pedestal body (y = 0.12..0.90)
    appendBox(verts, {-0.33f, 0.12f, -0.24f}, {0.33f, 0.90f, 0.22f}, identity, chassisTint);
    // Side protective cowls framing the angled scanner hood
    appendBox(verts, {-0.37f, 0.86f, -0.25f}, {-0.31f, 1.24f, 0.20f}, identity, cowlTint);
    appendBox(verts, {0.31f, 0.86f, -0.25f}, {0.37f, 1.24f, 0.20f}, identity, cowlTint);
    // Rear upper hood backing
    appendBox(verts, {-0.33f, 0.90f, -0.24f}, {0.33f, 1.22f, -0.10f}, identity, cowlTint);

    // Angled waist-high terminal console face tilted ~34 degrees toward +Z so DualConsolePanel
    // (biometric hand-scanner + keypad) faces cleanly upward toward approaching players!
    glm::mat4 deck = glm::translate(identity, glm::vec3(0.0f, 1.04f, 0.04f));
    deck = glm::rotate(deck, -0.58f, glm::vec3(1.0f, 0.0f, 0.0f));
    appendBox(verts, {-0.31f, -0.22f, -0.09f}, {0.31f, 0.22f, 0.09f}, deck, glm::vec3(1.0f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildExitGateMesh() {
    std::vector<Vertex> verts;
    verts.reserve(72);
    // Heavy recessed bulkhead airlock gate panel (2.36m wide x 2.30m tall x 0.22m deep)
    appendBox(verts,
              {-1.18f, 0.0f, -0.11f},
              {1.18f, 2.30f, 0.11f},
              glm::mat4(1.0f),
              glm::vec3(1.0f));
    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildLockerBodyMesh() {
    std::vector<Vertex> verts;
    verts.reserve(240);

    const float hw = 0.43f;
    const float h = 2.15f;
    const float hd = 0.34f;
    const float t = 0.045f; // wall thickness
    const glm::vec3 bodyTint(0.92f, 0.94f, 0.92f);

    // Back panel
    appendBox(verts, {-hw, 0.0f, -hd}, {hw, h, -hd + t}, glm::mat4(1.0f), bodyTint);
    // Left wall
    appendBox(verts, {-hw, 0.0f, -hd + t}, {-hw + t, h, hd}, glm::mat4(1.0f), bodyTint);
    // Right wall
    appendBox(verts, {hw - t, 0.0f, -hd + t}, {hw, h, hd}, glm::mat4(1.0f), bodyTint);
    // Top roof
    appendBox(verts, {-hw, h - t, -hd}, {hw, h, hd}, glm::mat4(1.0f), bodyTint * 0.92f);
    // Bottom plinth
    appendBox(verts, {-hw, 0.0f, -hd}, {hw, 0.06f, hd}, glm::mat4(1.0f), bodyTint * 0.85f);

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildLockerDoorMesh() {
    std::vector<Vertex> verts;
    verts.reserve(36);

    // Pivoted around left vertical hinge edge at x=0, z=0 so rotating around +Y
    // swings the front locker door smoothly outward into the room!
    const float w = 0.86f;
    const float h = 2.11f;
    const float d = 0.045f;
    appendBox(verts,
              {0.0f, 0.02f, -d * 0.5f},
              {w, h, d * 0.5f},
              glm::mat4(1.0f),
              glm::vec3(1.0f));
    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

std::vector<TexturedBatch> BunkerMeshBuilder::buildLockerMesh() {
    std::vector<Vertex> sideVerts;
    std::vector<Vertex> frontVerts;
    sideVerts.reserve(36);
    frontVerts.reserve(12);

    appendBox(sideVerts,
              {-0.43f, 0.0f, -0.34f},
              {0.43f, 2.15f, 0.34f},
              glm::mat4(1.0f),
              glm::vec3(0.92f, 0.94f, 0.92f),
              &frontVerts,
              glm::vec3(1.0f));

    std::vector<TexturedBatch> batches;
    batches.reserve(2);

    TexturedBatch sideBatch;
    sideBatch.texture = TextureId::LockerSide;
    sideBatch.mesh.upload(sideVerts);
    batches.push_back(std::move(sideBatch));

    TexturedBatch frontBatch;
    frontBatch.texture = TextureId::LockerFront;
    frontBatch.mesh.upload(frontVerts);
    batches.push_back(std::move(frontBatch));

    return batches;
}

Mesh BunkerMeshBuilder::buildEnergyCoreMesh() {
    std::vector<Vertex> verts;
    verts.reserve(144);

    // Faceted glowing crystal core: hexagonal double-pyramid + glowing waist cylinder.
    const int sides = 6;
    const float rMid = 0.22f;
    const float yBand = 0.14f;
    const float yTip = 0.42f;
    const glm::vec3 tint(1.0f);

    // Center crystal waist band
    appendCylinderY(verts, rMid, rMid, -yBand, yBand, sides, tint, false, false);

    // Upper & lower tapered crystal pyramids
    const glm::vec3 topApex(0.0f, yTip, 0.0f);
    const glm::vec3 botApex(0.0f, -yTip, 0.0f);
    for (int i = 0; i < sides; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(sides);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(sides);
        const float u0 = static_cast<float>(i) / static_cast<float>(sides);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(sides);

        const glm::vec3 t0(rMid * std::cos(a0), yBand, -rMid * std::sin(a0));
        const glm::vec3 t1(rMid * std::cos(a1), yBand, -rMid * std::sin(a1));
        const glm::vec3 nTop = glm::normalize(glm::cross(t1 - t0, topApex - t0));
        appendTriangle(verts,
                       {t0, nTop, {u0, 0.65f}, tint},
                       {t1, nTop, {u1, 0.65f}, tint},
                       {topApex, nTop, {0.5f * (u0 + u1), 1.0f}, tint});

        const glm::vec3 b0(rMid * std::cos(a0), -yBand, -rMid * std::sin(a0));
        const glm::vec3 b1(rMid * std::cos(a1), -yBand, -rMid * std::sin(a1));
        const glm::vec3 nBot = glm::normalize(glm::cross(b0 - b1, botApex - b1));
        appendTriangle(verts,
                       {b1, nBot, {u1, 0.35f}, tint},
                       {b0, nBot, {u0, 0.35f}, tint},
                       {botApex, nBot, {0.5f * (u0 + u1), 0.0f}, tint});
    }

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildCorePedestalMesh() {
    std::vector<Vertex> verts;
    verts.reserve(180);

    // Industrial octagonal containment pedestal sitting on y=0..0.60
    appendCylinderY(verts, 0.44f, 0.38f, 0.0f, 0.14f, 8, glm::vec3(0.56f, 0.60f, 0.64f));
    appendCylinderY(verts, 0.24f, 0.22f, 0.14f, 0.50f, 8, glm::vec3(0.46f, 0.50f, 0.54f));
    appendCylinderY(verts, 0.34f, 0.30f, 0.50f, 0.60f, 8, glm::vec3(0.62f, 0.68f, 0.72f));

    // Four small containment claw prongs rising around the hovering core socket
    for (int i = 0; i < 4; ++i) {
        const float angle = HALF_PI * static_cast<float>(i) + PI * 0.25f;
        glm::mat4 m = glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0.0f, 1.0f, 0.0f));
        m = glm::translate(m, glm::vec3(0.25f, 0.60f, 0.0f));
        appendBox(verts, {-0.03f, 0.0f, -0.04f}, {0.03f, 0.16f, 0.04f}, m, glm::vec3(0.70f, 0.74f, 0.78f));
    }

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildBatteryMesh() {
    std::vector<Vertex> verts;
    verts.reserve(108);

    // Heavy industrial rugged flashlight battery pack sitting on y=0
    appendBox(verts, {-0.13f, 0.0f, -0.09f}, {0.13f, 0.28f, 0.09f}, glm::mat4(1.0f), glm::vec3(1.0f));
    // Twin metallic terminal contact posts on top
    appendBox(verts, {-0.08f, 0.28f, -0.03f}, {-0.03f, 0.32f, 0.03f}, glm::mat4(1.0f), glm::vec3(0.85f, 0.88f, 0.90f));
    appendBox(verts, {0.03f, 0.28f, -0.03f}, {0.08f, 0.32f, 0.03f}, glm::mat4(1.0f), glm::vec3(0.95f, 0.75f, 0.25f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildGlowstickMesh() {
    std::vector<Vertex> verts;
    verts.reserve(120);

    // Slender hexagonal neon tube lying horizontally along X (length 0.30m, radius 0.022m)
    const glm::mat4 rotXToZ = glm::rotate(glm::mat4(1.0f), HALF_PI, glm::vec3(0.0f, 1.0f, 0.0f));
    appendCylinderZ(verts, 0.022f, -0.15f, 0.15f, 6, rotXToZ, glm::vec3(1.0f), 1.0f);

    // End caps
    appendBox(verts, {-0.165f, -0.024f, -0.024f}, {-0.145f, 0.024f, 0.024f},
              glm::mat4(1.0f), glm::vec3(0.25f, 0.30f, 0.28f));
    appendBox(verts, {0.145f, -0.024f, -0.024f}, {0.165f, 0.024f, 0.024f},
              glm::mat4(1.0f), glm::vec3(0.25f, 0.30f, 0.28f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildLampFixtureMesh() {
    std::vector<Vertex> verts;
    verts.reserve(72);

    // Industrial metal ceiling lamp shroud mounted flush to y=0 (ceiling) extending down to -0.11
    appendBox(verts, {-0.46f, -0.08f, -0.15f}, {0.46f, 0.0f, 0.15f},
              glm::mat4(1.0f), glm::vec3(0.38f, 0.40f, 0.42f));
    // Protective end brackets
    appendBox(verts, {-0.48f, -0.12f, -0.16f}, {-0.42f, 0.0f, 0.16f},
              glm::mat4(1.0f), glm::vec3(0.30f, 0.32f, 0.34f));
    appendBox(verts, {0.42f, -0.12f, -0.16f}, {0.48f, 0.0f, 0.16f},
              glm::mat4(1.0f), glm::vec3(0.30f, 0.32f, 0.34f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildLampBulbMesh() {
    std::vector<Vertex> verts;
    verts.reserve(36);

    // Emissive fluorescent / emergency strip nestled underneath the lamp housing
    appendBox(verts, {-0.40f, -0.115f, -0.08f}, {0.40f, -0.075f, 0.08f},
              glm::mat4(1.0f), glm::vec3(1.0f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildBrokenTerminalMesh() {
    std::vector<Vertex> verts;
    verts.reserve(180);

    const glm::mat4 id(1.0f);
    const glm::vec3 steelDark(0.42f, 0.45f, 0.47f);
    const glm::vec3 bezelTint(0.32f, 0.35f, 0.37f);
    const glm::vec3 wireTint(0.22f, 0.24f, 0.22f);

    // Wall-mounted CRT chassis box (0.50m x 0.38m x 0.24m), back flush at z=-0.12
    appendBox(verts, {-0.25f, -0.19f, -0.12f}, {0.25f, 0.19f, 0.09f}, id, steelDark);
    // Slightly protruding protective CRT hood bezel framing the front screen
    appendBox(verts, {-0.26f, 0.16f, 0.06f}, {0.26f, 0.20f, 0.145f}, id, bezelTint);
    appendBox(verts, {-0.26f, -0.20f, 0.06f}, {0.26f, -0.16f, 0.135f}, id, bezelTint);
    appendBox(verts, {-0.26f, -0.16f, 0.06f}, {-0.22f, 0.16f, 0.135f}, id, bezelTint);
    appendBox(verts, {0.22f, -0.16f, 0.06f}, {0.26f, 0.16f, 0.135f}, id, bezelTint);

    // Severed hanging cable stub dangling beneath the broken terminal
    glm::mat4 cable1 = glm::translate(id, glm::vec3(-0.12f, -0.26f, -0.04f));
    cable1 = glm::rotate(cable1, 0.18f, glm::vec3(0.0f, 0.0f, 1.0f));
    appendBox(verts, {-0.014f, -0.09f, -0.014f}, {0.014f, 0.09f, 0.014f}, cable1, wireTint);

    glm::mat4 cable2 = glm::translate(id, glm::vec3(-0.06f, -0.24f, -0.02f));
    cable2 = glm::rotate(cable2, -0.24f, glm::vec3(0.0f, 0.0f, 1.0f));
    appendBox(verts, {-0.010f, -0.065f, -0.010f}, {0.010f, 0.065f, 0.010f}, cable2, wireTint);

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildBrokenTerminalScreenMesh() {
    std::vector<Vertex> verts;
    verts.reserve(6);

    // Front CRT glass face at z = +0.105 facing +Z
    appendQuadUniform(verts,
                      {-0.22f, -0.16f, 0.105f},
                      {0.22f, -0.16f, 0.105f},
                      {0.22f, 0.16f, 0.105f},
                      {-0.22f, 0.16f, 0.105f},
                      {0.0f, 0.0f, 1.0f},
                      {0.0f, 0.0f}, {1.0f, 1.0f},
                      glm::vec3(1.0f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildCassetteTapeMesh() {
    std::vector<Vertex> verts;
    verts.reserve(108);

    const glm::mat4 id(1.0f);
    // Compact retro cassette shell (0.18m x 0.030m x 0.12m) resting cleanly on y = 0.004
    appendBox(verts, {-0.090f, 0.004f, -0.060f}, {0.090f, 0.034f, 0.060f}, id, glm::vec3(1.0f));

    // Tiny curled spilled brown magnetic tape ribbon loop beside cassette on floor
    glm::mat4 ribbon1 = glm::translate(id, glm::vec3(0.115f, 0.006f, 0.025f));
    ribbon1 = glm::rotate(ribbon1, 0.48f, glm::vec3(0.0f, 1.0f, 0.0f));
    appendBox(verts, {-0.048f, 0.0f, -0.008f}, {0.048f, 0.006f, 0.008f}, ribbon1, glm::vec3(0.26f, 0.18f, 0.12f));

    glm::mat4 ribbon2 = glm::translate(id, glm::vec3(0.135f, 0.006f, -0.020f));
    ribbon2 = glm::rotate(ribbon2, -0.75f, glm::vec3(0.0f, 1.0f, 0.0f));
    appendBox(verts, {-0.036f, 0.0f, -0.007f}, {0.036f, 0.006f, 0.007f}, ribbon2, glm::vec3(0.24f, 0.16f, 0.11f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

Mesh BunkerMeshBuilder::buildIdBadgeMesh() {
    std::vector<Vertex> verts;
    verts.reserve(108);

    const glm::mat4 id(1.0f);
    // Flat laminated security ID card (0.14m x 0.010m x 0.19m) resting cleanly on y = 0.004
    appendBox(verts, {-0.070f, 0.004f, -0.095f}, {0.070f, 0.014f, 0.095f}, id, glm::vec3(1.0f));

    // Small metal alligator clip & frayed lanyard cord stub at top edge (-Z)
    appendBox(verts, {-0.018f, 0.005f, -0.118f}, {0.018f, 0.018f, -0.092f}, id, glm::vec3(0.55f, 0.58f, 0.60f));
    glm::mat4 cord = glm::translate(id, glm::vec3(0.025f, 0.007f, -0.155f));
    cord = glm::rotate(cord, 0.42f, glm::vec3(0.0f, 1.0f, 0.0f));
    appendBox(verts, {-0.008f, 0.0f, -0.055f}, {0.008f, 0.006f, 0.055f}, cord, glm::vec3(0.22f, 0.26f, 0.28f));

    Mesh mesh;
    mesh.upload(verts);
    return mesh;
}

std::vector<MonsterVisualPart> BunkerMeshBuilder::buildSurvivorParts(
    const SurvivorPoseParams& pose,
    glm::vec3* outFlashlightLocalPos,
    glm::vec3* outFlashlightLocalDir) {

    std::vector<MonsterVisualPart> parts;
    parts.reserve(32);

    const TextureId suitTex = pose.suitTexture;
    const glm::vec3 suitBase(0.95f, 0.96f, 0.95f);
    const glm::vec3 darkGear(0.36f, 0.39f, 0.42f);
    const glm::vec3 bootTint(0.28f, 0.30f, 0.32f);
    const glm::vec3 visorTint(0.16f, 0.24f, 0.30f);
    const glm::vec3 stripeEmissive = pose.accentColor * 0.24f;
    const glm::vec3 torchBodyTint(0.26f, 0.28f, 0.30f);
    const glm::vec3 torchLensEmissive = pose.flashlightOn
        ? (pose.isMimicDisguise ? glm::vec3(1.35f, 1.85f, 1.15f) : glm::vec3(2.20f, 2.05f, 1.75f))
        : glm::vec3(0.0f);

    const float clampedPitch = clamp(pose.pitch, -1.25f, 1.25f);

    // --- DOWNED POSE: Slumped injured on the bunker floor (~y=0.22m) with pulsing red distress beacon ---
    if (pose.downed) {
        glm::mat4 body = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.22f, -0.10f));
        body = glm::rotate(body, -HALF_PI * 0.84f, glm::vec3(1.0f, 0.0f, 0.0f));
        body = glm::rotate(body, 0.22f, glm::vec3(0.0f, 0.0f, 1.0f));

        // Pelvis & torso slumped back onto the floor
        pushBoxPart(parts, body, {0.0f, -0.06f, 0.0f}, {0.36f, 0.18f, 0.22f}, suitTex, suitBase);
        pushBoxPart(parts, body, {0.0f, 0.26f, 0.0f}, {0.42f, 0.50f, 0.24f}, suitTex, suitBase);
        // Reflective chest/shoulder identification stripe
        pushBoxPart(parts, body, {0.0f, 0.34f, 0.125f}, {0.43f, 0.07f, 0.02f}, suitTex,
                    pose.accentColor, stripeEmissive);
        // Backpack flattened beneath torso
        pushBoxPart(parts, body, {0.0f, 0.26f, -0.16f}, {0.30f, 0.36f, 0.12f}, suitTex, darkGear);

        // Pulsing red emergency distress beacon on chest harness!
        const float pulse = 0.20f + 0.80f * clamp(pose.distressPulse, 0.0f, 1.0f);
        pushBoxPart(parts, body, {0.08f, 0.36f, 0.145f}, {0.075f, 0.075f, 0.055f}, TextureId::CoreCrystal,
                    {1.0f, 0.15f, 0.12f}, glm::vec3(3.6f, 0.16f, 0.10f) * pulse, false);

        // Propped weakly tilted head with visor
        glm::mat4 head = glm::translate(body, glm::vec3(0.0f, 0.62f, 0.06f));
        head = glm::rotate(head, 0.55f, glm::vec3(1.0f, 0.0f, 0.0f));
        head = glm::rotate(head, -0.25f, glm::vec3(0.0f, 1.0f, 0.0f));
        pushBoxPart(parts, head, {0.0f, 0.02f, 0.0f}, {0.22f, 0.24f, 0.24f}, suitTex, suitBase);
        pushBoxPart(parts, head, {0.0f, 0.03f, 0.122f}, {0.19f, 0.11f, 0.03f}, suitTex, visorTint,
                    pose.accentColor * 0.08f);

        // Bent injured legs sprawled forward along +Z
        for (int side = -1; side <= 1; side += 2) {
            const float s = static_cast<float>(side);
            glm::mat4 hip = glm::translate(body, glm::vec3(s * 0.12f, -0.14f, 0.02f));
            hip = glm::rotate(hip, (side > 0) ? -0.35f : -0.15f, glm::vec3(1.0f, 0.0f, 0.0f));
            hip = glm::rotate(hip, s * 0.16f, glm::vec3(0.0f, 0.0f, 1.0f));
            pushBoxPart(parts, hip, {0.0f, -0.20f, 0.0f}, {0.13f, 0.40f, 0.14f}, suitTex, suitBase);

            glm::mat4 knee = glm::translate(hip, glm::vec3(0.0f, -0.39f, 0.0f));
            knee = glm::rotate(knee, (side > 0) ? 0.65f : 0.32f, glm::vec3(1.0f, 0.0f, 0.0f));
            pushBoxPart(parts, knee, {0.0f, -0.20f, 0.0f}, {0.11f, 0.40f, 0.12f}, suitTex, suitBase);
            pushBoxPart(parts, knee, {0.0f, -0.41f, 0.05f}, {0.13f, 0.10f, 0.24f}, suitTex, bootTint);
        }

        // Left arm clutching torso; right arm sprawled out with flashlight
        glm::mat4 leftArm = glm::translate(body, glm::vec3(0.24f, 0.40f, 0.04f));
        leftArm = glm::rotate(leftArm, -0.75f, glm::vec3(0.0f, 0.0f, 1.0f));
        leftArm = glm::rotate(leftArm, -0.40f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, leftArm, {0.0f, -0.24f, 0.0f}, {0.10f, 0.48f, 0.10f}, suitTex, suitBase);

        glm::mat4 rightArm = glm::translate(body, glm::vec3(-0.24f, 0.38f, 0.03f));
        rightArm = glm::rotate(rightArm, -0.55f, glm::vec3(0.0f, 0.0f, 1.0f));
        rightArm = glm::rotate(rightArm, -0.85f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, rightArm, {0.0f, -0.24f, 0.0f}, {0.10f, 0.48f, 0.10f}, suitTex, suitBase);

        const glm::vec3 downedHandLocal = glm::vec3(rightArm * glm::vec4(0.0f, -0.46f, 0.02f, 1.0f));
        const glm::vec3 downedAimDir = glm::normalize(glm::vec3(-0.18f, 0.06f, 0.98f));
        glm::mat4 torch = glm::translate(glm::mat4(1.0f), downedHandLocal);
        torch = glm::rotate(torch, -0.18f, glm::vec3(0.0f, 1.0f, 0.0f));
        pushBoxPart(parts, torch, {0.0f, 0.0f, 0.05f}, {0.055f, 0.055f, 0.22f}, suitTex, torchBodyTint);
        pushBoxPart(parts, torch, {0.0f, 0.0f, 0.165f}, {0.060f, 0.060f, 0.025f}, TextureId::Glowstick,
                    pose.flashlightOn ? glm::vec3(1.0f) : darkGear, torchLensEmissive);

        if (outFlashlightLocalPos != nullptr) {
            *outFlashlightLocalPos = downedHandLocal + downedAimDir * 0.20f;
        }
        if (outFlashlightLocalDir != nullptr) {
            *outFlashlightLocalDir = downedAimDir;
        }
        return parts;
    }

    // --- UPRIGHT (~1.75m) OR CROUCHED (~1.25m) OPERATIVE POSE ---
    const float speedNorm = clamp(pose.moveSpeed / 4.2f, 0.0f, 1.35f);
    const float stride = std::sin(pose.animPhase) * clamp(speedNorm, 0.0f, 1.0f);
    const float strideCos = std::cos(pose.animPhase);
    const float bobY = (speedNorm > 0.08f)
        ? (std::abs(strideCos) * (pose.crouching ? 0.025f : 0.048f) * clamp(speedNorm, 0.0f, 1.15f))
        : (std::sin(pose.animPhase * 0.5f) * 0.008f);

    const float pelvisY = (pose.crouching ? 0.58f : 0.88f) + bobY;
    const float torsoLean = pose.crouching ? 0.34f : (0.04f + 0.10f * clamp(speedNorm, 0.0f, 1.2f));
    const float torsoTwist = stride * (pose.crouching ? 0.05f : 0.09f);

    glm::mat4 pelvis = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, pelvisY, 0.0f));
    pelvis = glm::rotate(pelvis, torsoTwist * 0.35f, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, pelvis, {0.0f, 0.0f, 0.0f}, {0.36f, 0.16f, 0.22f}, suitTex, suitBase);

    // Articulated boots & legs (Left = +X, Right = -X)
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        const float legAmp = pose.crouching ? 0.32f : (0.48f * clamp(speedNorm, 0.0f, 1.15f));
        const float baseHip = pose.crouching ? -0.84f : 0.0f;
        const float baseKnee = pose.crouching ? 1.44f : 0.08f;

        const float hipSwing = baseHip + stride * legAmp * s;
        const float kneeBend = std::max(0.06f, baseKnee - stride * legAmp * 0.55f * s);

        glm::mat4 hip = glm::translate(pelvis, glm::vec3(s * 0.115f, -0.05f, 0.0f));
        hip = glm::rotate(hip, hipSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, hip, {0.0f, -0.20f, 0.0f}, {0.135f, 0.42f, 0.145f}, suitTex, suitBase);

        glm::mat4 knee = glm::translate(hip, glm::vec3(0.0f, -0.40f, 0.01f));
        knee = glm::rotate(knee, kneeBend, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, knee, {0.0f, -0.20f, -0.01f}, {0.115f, 0.40f, 0.125f}, suitTex, suitBase);

        glm::mat4 ankle = glm::translate(knee, glm::vec3(0.0f, -0.39f, 0.03f));
        ankle = glm::rotate(ankle, -(hipSwing + kneeBend) * 0.85f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, ankle, {0.0f, -0.04f, 0.04f}, {0.135f, 0.10f, 0.25f}, suitTex, bootTint);
    }

    // Torso (hazmat/bunker jacket + harness + shoulder identification stripes + radio backpack)
    glm::mat4 torso = glm::translate(pelvis, glm::vec3(0.0f, 0.08f, 0.0f));
    torso = glm::rotate(torso, torsoLean, glm::vec3(1.0f, 0.0f, 0.0f));
    torso = glm::rotate(torso, torsoTwist, glm::vec3(0.0f, 1.0f, 0.0f));
    pushBoxPart(parts, torso, {0.0f, 0.25f, 0.0f}, {0.42f, 0.50f, 0.25f}, suitTex, suitBase);

    // High-contrast reflective shoulder/collar identification bands (Host cyan-green vs Client amber)
    pushBoxPart(parts, torso, {-0.215f, 0.43f, 0.0f}, {0.05f, 0.10f, 0.23f}, suitTex,
                pose.accentColor, stripeEmissive);
    pushBoxPart(parts, torso, {0.215f, 0.43f, 0.0f}, {0.05f, 0.10f, 0.23f}, suitTex,
                pose.accentColor, stripeEmissive);
    pushBoxPart(parts, torso, {0.0f, 0.34f, 0.132f}, {0.36f, 0.055f, 0.02f}, suitTex,
                pose.accentColor, stripeEmissive);

    // Industrial radio/life-support backpack + vertical whip antenna
    pushBoxPart(parts, torso, {0.0f, 0.27f, -0.185f}, {0.30f, 0.38f, 0.14f}, suitTex, darkGear);
    pushBoxPart(parts, torso, {0.09f, 0.40f, -0.26f}, {0.045f, 0.03f, 0.02f}, TextureId::Glowstick,
                pose.accentColor, pose.accentColor * 0.70f);
    pushBoxPart(parts, torso, {-0.11f, 0.62f, -0.20f}, {0.018f, 0.38f, 0.018f}, suitTex, glm::vec3(0.68f, 0.70f, 0.72f));

    // Neck + hazmat helmet with dark reflective visor (reaches ~1.75m upright / ~1.25m crouched!)
    glm::mat4 neck = glm::translate(torso, glm::vec3(0.0f, 0.52f, 0.01f));
    pushBoxPart(parts, neck, {0.0f, 0.03f, 0.0f}, {0.12f, 0.09f, 0.12f}, suitTex, darkGear);

    const float headPitch = clamp(-clampedPitch * 0.72f - torsoLean * 0.65f, -0.78f, 0.78f);
    const float headYaw = pose.isMimicDisguise ? (pose.headTwitch * 0.90f) : 0.0f;
    const float headRoll = pose.isMimicDisguise ? (pose.headTwitch * 1.45f) : 0.0f;

    glm::mat4 head = glm::translate(neck, glm::vec3(0.0f, 0.14f, 0.02f));
    head = glm::rotate(head, headYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    head = glm::rotate(head, headPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    head = glm::rotate(head, headRoll, glm::vec3(0.0f, 0.0f, 1.0f));

    // Helmet dome + brow brim + reflective visor
    pushBoxPart(parts, head, {0.0f, 0.03f, 0.0f}, {0.22f, 0.24f, 0.24f}, suitTex, suitBase);
    pushBoxPart(parts, head, {0.0f, 0.12f, 0.06f}, {0.23f, 0.04f, 0.18f}, suitTex, darkGear);
    pushBoxPart(parts, head, {0.0f, 0.03f, 0.124f}, {0.19f, 0.115f, 0.032f}, suitTex, visorTint,
                pose.accentColor * 0.10f);

    // Left arm (+X): natural counter-swinging arm
    {
        glm::mat4 lShoulder = glm::translate(torso, glm::vec3(0.255f, 0.43f, 0.0f));
        const float lArmPitch = stride * 0.52f * clamp(speedNorm, 0.0f, 1.1f) - 0.10f;
        glm::mat4 lUpper = glm::rotate(lShoulder, lArmPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        lUpper = glm::rotate(lUpper, 0.08f, glm::vec3(0.0f, 0.0f, 1.0f));
        pushBoxPart(parts, lUpper, {0.0f, -0.15f, 0.0f}, {0.105f, 0.30f, 0.11f}, suitTex, suitBase);

        glm::mat4 lElbow = glm::translate(lUpper, glm::vec3(0.0f, -0.29f, 0.0f));
        lElbow = glm::rotate(lElbow, -0.35f - std::max(0.0f, -stride) * 0.25f, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, lElbow, {0.0f, -0.14f, 0.0f}, {0.09f, 0.28f, 0.095f}, suitTex, suitBase);
        pushBoxPart(parts, lElbow, {0.0f, -0.30f, 0.0f}, {0.085f, 0.085f, 0.095f}, suitTex, darkGear);
    }

    // Right arm (-X): raised forward holding tactical flashlight cylinder aiming cleanly along pose.pitch!
    {
        glm::mat4 rShoulder = glm::translate(torso, glm::vec3(-0.255f, 0.43f, 0.02f));
        const float rUpperPitch = -0.52f - clampedPitch * 0.48f - torsoLean * 0.50f;
        glm::mat4 rUpper = glm::rotate(rShoulder, rUpperPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        rUpper = glm::rotate(rUpper, -0.06f, glm::vec3(0.0f, 0.0f, 1.0f));
        pushBoxPart(parts, rUpper, {0.0f, -0.15f, 0.0f}, {0.105f, 0.30f, 0.11f}, suitTex, suitBase);

        glm::mat4 rElbow = glm::translate(rUpper, glm::vec3(0.0f, -0.29f, 0.0f));
        const float rForePitch = -0.88f - clampedPitch * 0.42f;
        rElbow = glm::rotate(rElbow, rForePitch, glm::vec3(1.0f, 0.0f, 0.0f));
        pushBoxPart(parts, rElbow, {0.0f, -0.14f, 0.0f}, {0.09f, 0.28f, 0.095f}, suitTex, suitBase);
        pushBoxPart(parts, rElbow, {0.0f, -0.29f, 0.0f}, {0.088f, 0.088f, 0.095f}, suitTex, darkGear);

        // Compute exact hand position in survivor local space and mount flashlight aiming along aimDir!
        const glm::vec3 handLocalPos = glm::vec3(rElbow * glm::vec4(0.0f, -0.30f, 0.03f, 1.0f));
        glm::mat4 torchRoot = glm::translate(glm::mat4(1.0f), handLocalPos);
        torchRoot = glm::rotate(torchRoot, -clampedPitch, glm::vec3(1.0f, 0.0f, 0.0f));
        if (pose.isMimicDisguise) {
            torchRoot = glm::rotate(torchRoot, pose.headTwitch * 0.30f, glm::vec3(0.0f, 1.0f, 0.0f));
        }

        // Heavy cylindrical/octagonal flashlight body + flared bezel + emissive bulb lens
        pushBoxPart(parts, torchRoot, {0.0f, 0.0f, 0.04f}, {0.052f, 0.052f, 0.20f}, suitTex, torchBodyTint);
        pushBoxPart(parts, torchRoot, {0.0f, 0.0f, 0.145f}, {0.072f, 0.072f, 0.05f}, suitTex, darkGear);
        pushBoxPart(parts, torchRoot, {0.0f, 0.0f, 0.175f}, {0.058f, 0.058f, 0.02f}, TextureId::Glowstick,
                    pose.flashlightOn ? glm::vec3(1.0f) : darkGear, torchLensEmissive);

        if (outFlashlightLocalPos != nullptr) {
            *outFlashlightLocalPos = glm::vec3(torchRoot * glm::vec4(0.0f, 0.0f, 0.21f, 1.0f));
        }
        if (outFlashlightLocalDir != nullptr) {
            *outFlashlightLocalDir = glm::normalize(glm::vec3(torchRoot * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)));
        }
    }

    return parts;
}

std::vector<MonsterVisualPart> BunkerMeshBuilder::buildMonsterParts(
    const MonsterPoseParams& pose,
    glm::vec3* outEyeLocalPos,
    glm::vec3* outFlashlightLocalPos,
    glm::vec3* outFlashlightLocalDir) {

    if (pose.type == MonsterType::Sentinel) {
        return buildSentinelParts(pose, outEyeLocalPos);
    }
    if (pose.type == MonsterType::Watcher) {
        return buildWatcherParts(pose, outEyeLocalPos);
    }
    if (pose.type == MonsterType::Mimic) {
        if (pose.mimicDisguised && !pose.isJumpscare) {
            SurvivorPoseParams surv;
            const bool disguiseAsHost = (pose.mimicDisguisePlayerId == 0);
            surv.suitTexture = disguiseAsHost ? TextureId::SurvivorSuitHost : TextureId::SurvivorSuitClient;
            surv.accentColor = disguiseAsHost ? COOP_HOST_GLOWSTICK_COLOR : COOP_CLIENT_GLOWSTICK_COLOR;
            surv.animPhase = pose.animPhase;
            surv.moveSpeed = pose.moveSpeed;
            surv.pitch = -0.04f + 0.03f * std::sin(pose.animPhase * 0.35f);
            surv.headTwitch = pose.headTwitch * 1.45f;
            surv.crouching = false;
            surv.downed = false;
            surv.flashlightOn = pose.mimicFlashlightOn;
            surv.isMimicDisguise = true;
            if (outEyeLocalPos != nullptr) {
                *outEyeLocalPos = glm::vec3(0.0f, 1.62f, 0.18f);
            }
            return buildSurvivorParts(surv, outFlashlightLocalPos, outFlashlightLocalDir);
        }
        return buildMimicRevealedParts(pose, outEyeLocalPos);
    }
    return buildListenerParts(pose, outEyeLocalPos);
}

} // namespace horror
