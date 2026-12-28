#pragma once

#include "render/GlLoader.hpp"
#include <glm/glm.hpp>

#include <string>
#include <unordered_map>

namespace horror {

// Move-only RAII wrapper around an OpenGL 3.3 Core GLSL shader program.
// Call use() before invoking uniform setters.
class Shader {
public:
    Shader() = default;
    ~Shader();

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    // Compiles vertex and fragment shaders and links them into a program.
    // On failure, writes detailed diagnostics to *errOut (or std::cerr if null)
    // and leaves the previously compiled program (if any) intact.
    bool compile(const char* vertSrc, const char* fragSrc, std::string* errOut = nullptr);

    void destroy() noexcept;

    void use() const;

    GLuint id() const noexcept { return m_program; }
    bool valid() const noexcept { return m_program != 0; }
    explicit operator bool() const noexcept { return valid(); }

    GLint uniformLocation(const char* name) const;

    void setInt(const char* name, int value) const;
    void setFloat(const char* name, float value) const;
    void setBool(const char* name, bool value) const;
    void setVec2(const char* name, const glm::vec2& value) const;
    void setVec3(const char* name, const glm::vec3& value) const;
    void setVec4(const char* name, const glm::vec4& value) const;
    void setMat3(const char* name, const glm::mat3& value) const;
    void setMat4(const char* name, const glm::mat4& value) const;
    void setVec3Array(const char* name, const glm::vec3* data, int count) const;
    void setFloatArray(const char* name, const float* data, int count) const;
    void setIntArray(const char* name, const int* data, int count) const;

private:
    GLuint m_program = 0;
    mutable std::unordered_map<std::string, GLint> m_uniformCache;
};

} // namespace horror
