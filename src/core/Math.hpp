#pragma once

#include "core/Types.hpp"

#include <cmath>
#include <cstdint>
#include <glm/vec3.hpp>
#include <random>
#include <utility>
#include <vector>

namespace horror {

inline constexpr float PI = 3.14159265358979323846f;
inline constexpr float TWO_PI = 6.28318530717958647692f;
inline constexpr float HALF_PI = 1.57079632679489661923f;
inline constexpr float DEG_TO_RAD = PI / 180.0f;
inline constexpr float RAD_TO_DEG = 180.0f / PI;

template <typename T>
constexpr T clamp(T value, T lo, T hi) noexcept {
    return (value < lo) ? lo : ((value > hi) ? hi : value);
}

template <typename T>
constexpr T lerp(const T& a, const T& b, float t) noexcept {
    return a + (b - a) * t;
}

inline constexpr float smoothstep(float edge0, float edge1, float x) noexcept {
    if (edge1 <= edge0) {
        return (x < edge0) ? 0.0f : 1.0f;
    }
    const float t = clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline glm::vec3 tileToWorld(int gx, int gz, float y = 0.0f) noexcept {
    return glm::vec3(
        (static_cast<float>(gx) + 0.5f) * TILE_SIZE,
        y,
        (static_cast<float>(gz) + 0.5f) * TILE_SIZE
    );
}

inline glm::vec3 tileToWorld(GridCoord c, float y = 0.0f) noexcept {
    return tileToWorld(c.x, c.z, y);
}

inline GridCoord worldToTile(const glm::vec3& pos) noexcept {
    return GridCoord{
        static_cast<int>(std::floor(pos.x / TILE_SIZE)),
        static_cast<int>(std::floor(pos.z / TILE_SIZE))
    };
}

inline float distXZSq(const glm::vec3& a, const glm::vec3& b) noexcept {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return dx * dx + dz * dz;
}

inline float distXZ(const glm::vec3& a, const glm::vec3& b) noexcept {
    return std::sqrt(distXZSq(a, b));
}

inline int manhattanDist(GridCoord a, GridCoord b) noexcept {
    const int dx = (a.x >= b.x) ? (a.x - b.x) : (b.x - a.x);
    const int dz = (a.z >= b.z) ? (a.z - b.z) : (b.z - a.z);
    return dx + dz;
}

// Wraps an angle in radians into (-PI, PI].
inline float normalizeAngle(float radians) noexcept {
    float a = std::fmod(radians + PI, TWO_PI);
    if (a < 0.0f) {
        a += TWO_PI;
    }
    return a - PI;
}

// Deterministic pseudo-random generator wrapping std::mt19937_64 with
// library-independent integer/float mapping and Fisher-Yates shuffle.
class Rng {
public:
    explicit Rng(uint64_t seedValue = 0x5EC70240ULL) noexcept
        : seed_(seedValue), engine_(seedValue) {}

    uint64_t seed() const noexcept { return seed_; }

    void reseed(uint64_t seedValue) noexcept {
        seed_ = seedValue;
        engine_.seed(seedValue);
    }

    uint64_t nextU64() noexcept { return engine_(); }

    uint32_t nextU32() noexcept { return static_cast<uint32_t>(engine_() >> 32); }

    // Unbiased integer in [minInclusive, maxInclusive].
    int rangeInt(int minInclusive, int maxInclusive) noexcept {
        if (maxInclusive <= minInclusive) {
            return minInclusive;
        }
        const uint64_t span = static_cast<uint64_t>(
            static_cast<int64_t>(maxInclusive) - static_cast<int64_t>(minInclusive)
        ) + 1ULL;
        const uint64_t threshold = (0ULL - span) % span;
        uint64_t r = 0;
        do {
            r = engine_();
        } while (r < threshold);
        return static_cast<int>(static_cast<int64_t>(minInclusive) + static_cast<int64_t>(r % span));
    }

    // Uniform float in [0.0f, 1.0f).
    float nextFloat() noexcept {
        constexpr float kInv24 = 1.0f / 16777216.0f;
        return static_cast<float>(engine_() >> 40) * kInv24;
    }

    float rangeFloat(float minVal, float maxVal) noexcept {
        if (maxVal <= minVal) {
            return minVal;
        }
        return minVal + (maxVal - minVal) * nextFloat();
    }

    bool chance(float probability) noexcept {
        if (probability <= 0.0f) return false;
        if (probability >= 1.0f) return true;
        return nextFloat() < probability;
    }

    template <typename T>
    void shuffle(std::vector<T>& items) noexcept {
        if (items.size() <= 1) {
            return;
        }
        for (std::size_t i = items.size() - 1; i > 0; --i) {
            const std::size_t j = static_cast<std::size_t>(rangeInt(0, static_cast<int>(i)));
            std::swap(items[i], items[j]);
        }
    }

    template <typename T>
    const T& pick(const std::vector<T>& items) noexcept {
        const std::size_t idx = static_cast<std::size_t>(
            rangeInt(0, static_cast<int>(items.size()) - 1)
        );
        return items[idx];
    }

private:
    uint64_t seed_;
    std::mt19937_64 engine_;
};

} // namespace horror
