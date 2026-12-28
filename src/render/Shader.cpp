#include "render/Shader.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <iostream>
#include <sstream>
#include <utility>
#include <vector>

namespace horror {

namespace {

std::string getShaderInfoLog(GLuint shader) {
    GLint logLen = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
    if (logLen <= 1) {
        return {};
    }
    std::vector<char> buffer(static_cast<size_t>(logLen), '\0');
    GLsizei written = 0;
    glGetShaderInfoLog(shader, logLen, &written, buffer.data());
    return std::string(buffer.data(), static_cast<size_t>(written));
}

std::string getProgramInfoLog(GLuint program) {
    GLint logLen = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
    if (logLen <= 1) {
        return {};
    }
    std::vector<char> buffer(static_cast<size_t>(logLen), '\0');
    GLsizei written = 0;
    glGetProgramInfoLog(program, logLen, &written, buffer.data());
    return std::string(buffer.data(), static_cast<size_t>(written));
}

GLuint compileStage(GLenum stage, const char* stageName, const char* src, std::string& errMsg) {
    if (src == nullptr || src[0] == '\0') {
        errMsg = std::string(stageName) + " shader source is empty.";
        return 0;
    }

    const GLuint shader = glCreateShader(stage);
    if (shader == 0) {
        errMsg = std::string("glCreateShader failed for ") + stageName + " shader.";
        return 0;
    }

    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        std::ostringstream oss;
        oss << stageName << " shader compilation failed:\n" << getShaderInfoLog(shader);
        errMsg = oss.str();
        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

void reportError(const std::string& msg, std::string* errOut) {
    if (errOut != nullptr) {
        *errOut = msg;
    } else {
        std::cerr << "[Shader] " << msg << '\n';
    }
}

} // namespace

Shader::~Shader() {
    destroy();
}

Shader::Shader(Shader&& other) noexcept
    : m_program(std::exchange(other.m_program, 0)),
      m_uniformCache(std::move(other.m_uniformCache)) {
    other.m_uniformCache.clear();
}

Shader& Shader::operator=(Shader&& other) noexcept {
    if (this != &other) {
        destroy();
        m_program = std::exchange(other.m_program, 0);
        m_uniformCache = std::move(other.m_uniformCache);
        other.m_uniformCache.clear();
    }
    return *this;
}

bool Shader::compile(const char* vertSrc, const char* fragSrc, std::string* errOut) {
    std::string errMsg;
    const GLuint vert = compileStage(GL_VERTEX_SHADER, "Vertex", vertSrc, errMsg);
    if (vert == 0) {
        reportError(errMsg, errOut);
        return false;
    }

    const GLuint frag = compileStage(GL_FRAGMENT_SHADER, "Fragment", fragSrc, errMsg);
    if (frag == 0) {
        glDeleteShader(vert);
        reportError(errMsg, errOut);
        return false;
    }

    const GLuint program = glCreateProgram();
    if (program == 0) {
        glDeleteShader(vert);
        glDeleteShader(frag);
        reportError("glCreateProgram failed.", errOut);
        return false;
    }

    glAttachShader(program, vert);
    glAttachShader(program, frag);
    glLinkProgram(program);

    glDetachShader(program, vert);
    glDetachShader(program, frag);
    glDeleteShader(vert);
    glDeleteShader(frag);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        std::ostringstream oss;
        oss << "Shader program link failed:\n" << getProgramInfoLog(program);
        glDeleteProgram(program);
        reportError(oss.str(), errOut);
        return false;
    }

    destroy();
    m_program = program;
    if (errOut != nullptr) {
        errOut->clear();
    }
    return true;
}

void Shader::destroy() noexcept {
    if (m_program != 0) {
        glDeleteProgram(m_program);
        m_program = 0;
    }
    m_uniformCache.clear();
}

void Shader::use() const {
    if (m_program != 0) {
        glUseProgram(m_program);
    }
}

GLint Shader::uniformLocation(const char* name) const {
    if (m_program == 0 || name == nullptr) {
        return -1;
    }
    const std::string key(name);
    const auto it = m_uniformCache.find(key);
    if (it != m_uniformCache.end()) {
        return it->second;
    }
    const GLint loc = glGetUniformLocation(m_program, name);
    m_uniformCache.emplace(key, loc);
    return loc;
}

void Shader::setInt(const char* name, int value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, value);
    }
}

void Shader::setFloat(const char* name, float value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform1f(loc, value);
    }
}

void Shader::setBool(const char* name, bool value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, value ? 1 : 0);
    }
}

void Shader::setVec2(const char* name, const glm::vec2& value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform2fv(loc, 1, glm::value_ptr(value));
    }
}

void Shader::setVec3(const char* name, const glm::vec3& value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform3fv(loc, 1, glm::value_ptr(value));
    }
}

void Shader::setVec4(const char* name, const glm::vec4& value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform4fv(loc, 1, glm::value_ptr(value));
    }
}

void Shader::setMat3(const char* name, const glm::mat3& value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniformMatrix3fv(loc, 1, GL_FALSE, glm::value_ptr(value));
    }
}

void Shader::setMat4(const char* name, const glm::mat4& value) const {
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniformMatrix4fv(loc, 1, GL_FALSE, glm::value_ptr(value));
    }
}

void Shader::setVec3Array(const char* name, const glm::vec3* data, int count) const {
    if (data == nullptr || count <= 0) {
        return;
    }
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform3fv(loc, count, glm::value_ptr(*data));
    }
}

void Shader::setFloatArray(const char* name, const float* data, int count) const {
    if (data == nullptr || count <= 0) {
        return;
    }
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform1fv(loc, count, data);
    }
}

void Shader::setIntArray(const char* name, const int* data, int count) const {
    if (data == nullptr || count <= 0) {
        return;
    }
    const GLint loc = uniformLocation(name);
    if (loc >= 0) {
        glUniform1iv(loc, count, data);
    }
}

} // namespace horror
