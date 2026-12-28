#pragma once

// Minimal, zero-dependency OpenGL 3.3 Core function loader resolved at runtime
// through SDL_GL_GetProcAddress(). Avoids linking against libepoxy.so or
// libOpenGL.so directly so portable Linux binaries remain distro-independent.

#include <cstddef>
#include <cstdint>
#include <string>

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLvoid = void;
using GLbyte = signed char;
using GLubyte = unsigned char;
using GLshort = short;
using GLushort = unsigned short;
using GLint = int;
using GLuint = unsigned int;
using GLsizei = int;
using GLfloat = float;
using GLdouble = double;
using GLchar = char;
using GLintptr = std::ptrdiff_t;
using GLsizeiptr = std::ptrdiff_t;

// OpenGL 3.3 Core constants used across SECTOR NULL.
inline constexpr GLboolean GL_FALSE = 0;
inline constexpr GLboolean GL_TRUE = 1;
inline constexpr GLenum GL_NO_ERROR = 0;
inline constexpr GLenum GL_NONE = 0;

inline constexpr GLenum GL_TRIANGLES = 0x0004;

inline constexpr GLbitfield GL_DEPTH_BUFFER_BIT = 0x00000100;
inline constexpr GLbitfield GL_COLOR_BUFFER_BIT = 0x00004000;

inline constexpr GLenum GL_SRC_ALPHA = 0x0302;
inline constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
inline constexpr GLenum GL_BACK = 0x0405;
inline constexpr GLenum GL_CCW = 0x0901;

inline constexpr GLenum GL_CULL_FACE = 0x0B44;
inline constexpr GLenum GL_DEPTH_TEST = 0x0B71;
inline constexpr GLenum GL_BLEND = 0x0BE2;

inline constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;
inline constexpr GLenum GL_PACK_ALIGNMENT = 0x0D05;
inline constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
inline constexpr GLenum GL_TEXTURE_BORDER_COLOR = 0x1004;

inline constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
inline constexpr GLenum GL_FLOAT = 0x1406;

inline constexpr GLenum GL_DEPTH_COMPONENT = 0x1902;
inline constexpr GLenum GL_RGBA = 0x1908;

inline constexpr GLenum GL_VENDOR = 0x1F00;
inline constexpr GLenum GL_RENDERER = 0x1F01;
inline constexpr GLenum GL_VERSION = 0x1F02;

inline constexpr GLenum GL_NEAREST = 0x2600;
inline constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
inline constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
inline constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
inline constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
inline constexpr GLenum GL_REPEAT = 0x2901;

inline constexpr GLenum GL_POLYGON_OFFSET_FILL = 0x8037;
inline constexpr GLenum GL_RGBA8 = 0x8058;
inline constexpr GLenum GL_CLAMP_TO_BORDER = 0x812D;
inline constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
inline constexpr GLenum GL_DEPTH_COMPONENT24 = 0x81A6;
inline constexpr GLenum GL_DEPTH_STENCIL_ATTACHMENT = 0x821A;

inline constexpr GLenum GL_TEXTURE0 = 0x84C0;
inline constexpr GLenum GL_TEXTURE1 = 0x84C1;

inline constexpr GLenum GL_TEXTURE_COMPARE_MODE = 0x884C;
inline constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
inline constexpr GLenum GL_STREAM_DRAW = 0x88E0;
inline constexpr GLenum GL_STATIC_DRAW = 0x88E4;
inline constexpr GLenum GL_DEPTH24_STENCIL8 = 0x88F0;

inline constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
inline constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
inline constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
inline constexpr GLenum GL_LINK_STATUS = 0x8B82;
inline constexpr GLenum GL_INFO_LOG_LENGTH = 0x8B84;

inline constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
inline constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0;
inline constexpr GLenum GL_DEPTH_ATTACHMENT = 0x8D00;
inline constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
inline constexpr GLenum GL_RENDERBUFFER = 0x8D41;

#define HORROR_GL_FUNCTIONS(X)                                                                      \
    X(void, glActiveTexture, (GLenum texture))                                                      \
    X(void, glAttachShader, (GLuint program, GLuint shader))                                        \
    X(void, glBindBuffer, (GLenum target, GLuint buffer))                                           \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer))                                 \
    X(void, glBindRenderbuffer, (GLenum target, GLuint renderbuffer))                               \
    X(void, glBindTexture, (GLenum target, GLuint texture))                                         \
    X(void, glBindVertexArray, (GLuint array))                                                      \
    X(void, glBlendFunc, (GLenum sfactor, GLenum dfactor))                                          \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage))         \
    X(void, glBufferSubData, (GLenum target, GLintptr offset, GLsizeiptr size, const void* data))   \
    X(GLenum, glCheckFramebufferStatus, (GLenum target))                                            \
    X(void, glClear, (GLbitfield mask))                                                             \
    X(void, glClearColor, (GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha))                \
    X(void, glColorMask, (GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha))         \
    X(void, glCompileShader, (GLuint shader))                                                       \
    X(GLuint, glCreateProgram, (void))                                                              \
    X(GLuint, glCreateShader, (GLenum type))                                                        \
    X(void, glCullFace, (GLenum mode))                                                              \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint* buffers))                                    \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint* framebuffers))                          \
    X(void, glDeleteProgram, (GLuint program))                                                      \
    X(void, glDeleteRenderbuffers, (GLsizei n, const GLuint* renderbuffers))                        \
    X(void, glDeleteShader, (GLuint shader))                                                        \
    X(void, glDeleteTextures, (GLsizei n, const GLuint* textures))                                  \
    X(void, glDeleteVertexArrays, (GLsizei n, const GLuint* arrays))                                \
    X(void, glDepthMask, (GLboolean flag))                                                          \
    X(void, glDetachShader, (GLuint program, GLuint shader))                                        \
    X(void, glDisable, (GLenum cap))                                                                \
    X(void, glDrawArrays, (GLenum mode, GLint first, GLsizei count))                                \
    X(void, glDrawBuffer, (GLenum buf))                                                             \
    X(void, glEnable, (GLenum cap))                                                                 \
    X(void, glEnableVertexAttribArray, (GLuint index))                                              \
    X(void, glFinish, (void))                                                                       \
    X(void, glFramebufferRenderbuffer, (GLenum target, GLenum attachment, GLenum rbTarget, GLuint rb)) \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum attachment, GLenum texTarget, GLuint tex, GLint level)) \
    X(void, glFrontFace, (GLenum mode))                                                             \
    X(void, glGenBuffers, (GLsizei n, GLuint* buffers))                                             \
    X(void, glGenFramebuffers, (GLsizei n, GLuint* framebuffers))                                   \
    X(void, glGenRenderbuffers, (GLsizei n, GLuint* renderbuffers))                                 \
    X(void, glGenTextures, (GLsizei n, GLuint* textures))                                           \
    X(void, glGenVertexArrays, (GLsizei n, GLuint* arrays))                                         \
    X(GLenum, glGetError, (void))                                                                   \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glGetProgramiv, (GLuint program, GLenum pname, GLint* params))                          \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void, glGetShaderiv, (GLuint shader, GLenum pname, GLint* params))                            \
    X(const GLubyte*, glGetString, (GLenum name))                                                   \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar* name))                            \
    X(void, glLinkProgram, (GLuint program))                                                        \
    X(void, glPixelStorei, (GLenum pname, GLint param))                                             \
    X(void, glPolygonOffset, (GLfloat factor, GLfloat units))                                       \
    X(void, glReadBuffer, (GLenum src))                                                             \
    X(void, glReadPixels, (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels)) \
    X(void, glRenderbufferStorage, (GLenum target, GLenum internalformat, GLsizei width, GLsizei height)) \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length)) \
    X(void, glTexImage2D, (GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels)) \
    X(void, glTexParameterfv, (GLenum target, GLenum pname, const GLfloat* params))                 \
    X(void, glTexParameteri, (GLenum target, GLenum pname, GLint param))                            \
    X(void, glUniform1f, (GLint location, GLfloat v0))                                              \
    X(void, glUniform1fv, (GLint location, GLsizei count, const GLfloat* value))                    \
    X(void, glUniform1i, (GLint location, GLint v0))                                                \
    X(void, glUniform1iv, (GLint location, GLsizei count, const GLint* value))                      \
    X(void, glUniform2fv, (GLint location, GLsizei count, const GLfloat* value))                    \
    X(void, glUniform3fv, (GLint location, GLsizei count, const GLfloat* value))                    \
    X(void, glUniform4fv, (GLint location, GLsizei count, const GLfloat* value))                    \
    X(void, glUniformMatrix3fv, (GLint location, GLsizei count, GLboolean transpose, const GLfloat* value)) \
    X(void, glUniformMatrix4fv, (GLint location, GLsizei count, GLboolean transpose, const GLfloat* value)) \
    X(void, glUseProgram, (GLuint program))                                                         \
    X(void, glVertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)) \
    X(void, glViewport, (GLint x, GLint y, GLsizei width, GLsizei height))

namespace horror::gl {

#define HORROR_GL_DECLARE(RET, NAME, PARAMS) \
    using PFN_##NAME = RET(*) PARAMS;        \
    extern PFN_##NAME pfn_##NAME;

HORROR_GL_FUNCTIONS(HORROR_GL_DECLARE)

#undef HORROR_GL_DECLARE

// Resolves all required OpenGL 3.3 Core entry points via SDL_GL_GetProcAddress().
// Must be called after an OpenGL 3.3 Core context has been made current.
bool loadOpenGlFunctions(std::string* errOut = nullptr);

} // namespace horror::gl

#define glActiveTexture            ::horror::gl::pfn_glActiveTexture
#define glAttachShader             ::horror::gl::pfn_glAttachShader
#define glBindBuffer               ::horror::gl::pfn_glBindBuffer
#define glBindFramebuffer          ::horror::gl::pfn_glBindFramebuffer
#define glBindRenderbuffer         ::horror::gl::pfn_glBindRenderbuffer
#define glBindTexture              ::horror::gl::pfn_glBindTexture
#define glBindVertexArray          ::horror::gl::pfn_glBindVertexArray
#define glBlendFunc                ::horror::gl::pfn_glBlendFunc
#define glBufferData               ::horror::gl::pfn_glBufferData
#define glBufferSubData            ::horror::gl::pfn_glBufferSubData
#define glCheckFramebufferStatus   ::horror::gl::pfn_glCheckFramebufferStatus
#define glClear                    ::horror::gl::pfn_glClear
#define glClearColor               ::horror::gl::pfn_glClearColor
#define glColorMask                ::horror::gl::pfn_glColorMask
#define glCompileShader            ::horror::gl::pfn_glCompileShader
#define glCreateProgram            ::horror::gl::pfn_glCreateProgram
#define glCreateShader             ::horror::gl::pfn_glCreateShader
#define glCullFace                 ::horror::gl::pfn_glCullFace
#define glDeleteBuffers            ::horror::gl::pfn_glDeleteBuffers
#define glDeleteFramebuffers       ::horror::gl::pfn_glDeleteFramebuffers
#define glDeleteProgram            ::horror::gl::pfn_glDeleteProgram
#define glDeleteRenderbuffers      ::horror::gl::pfn_glDeleteRenderbuffers
#define glDeleteShader             ::horror::gl::pfn_glDeleteShader
#define glDeleteTextures           ::horror::gl::pfn_glDeleteTextures
#define glDeleteVertexArrays       ::horror::gl::pfn_glDeleteVertexArrays
#define glDepthMask                ::horror::gl::pfn_glDepthMask
#define glDetachShader             ::horror::gl::pfn_glDetachShader
#define glDisable                  ::horror::gl::pfn_glDisable
#define glDrawArrays               ::horror::gl::pfn_glDrawArrays
#define glDrawBuffer               ::horror::gl::pfn_glDrawBuffer
#define glEnable                   ::horror::gl::pfn_glEnable
#define glEnableVertexAttribArray  ::horror::gl::pfn_glEnableVertexAttribArray
#define glFinish                   ::horror::gl::pfn_glFinish
#define glFramebufferRenderbuffer  ::horror::gl::pfn_glFramebufferRenderbuffer
#define glFramebufferTexture2D     ::horror::gl::pfn_glFramebufferTexture2D
#define glFrontFace                ::horror::gl::pfn_glFrontFace
#define glGenBuffers               ::horror::gl::pfn_glGenBuffers
#define glGenFramebuffers          ::horror::gl::pfn_glGenFramebuffers
#define glGenRenderbuffers         ::horror::gl::pfn_glGenRenderbuffers
#define glGenTextures              ::horror::gl::pfn_glGenTextures
#define glGenVertexArrays          ::horror::gl::pfn_glGenVertexArrays
#define glGetError                 ::horror::gl::pfn_glGetError
#define glGetProgramInfoLog        ::horror::gl::pfn_glGetProgramInfoLog
#define glGetProgramiv             ::horror::gl::pfn_glGetProgramiv
#define glGetShaderInfoLog         ::horror::gl::pfn_glGetShaderInfoLog
#define glGetShaderiv              ::horror::gl::pfn_glGetShaderiv
#define glGetString                ::horror::gl::pfn_glGetString
#define glGetUniformLocation       ::horror::gl::pfn_glGetUniformLocation
#define glLinkProgram              ::horror::gl::pfn_glLinkProgram
#define glPixelStorei              ::horror::gl::pfn_glPixelStorei
#define glPolygonOffset            ::horror::gl::pfn_glPolygonOffset
#define glReadBuffer               ::horror::gl::pfn_glReadBuffer
#define glReadPixels               ::horror::gl::pfn_glReadPixels
#define glRenderbufferStorage      ::horror::gl::pfn_glRenderbufferStorage
#define glShaderSource             ::horror::gl::pfn_glShaderSource
#define glTexImage2D               ::horror::gl::pfn_glTexImage2D
#define glTexParameterfv           ::horror::gl::pfn_glTexParameterfv
#define glTexParameteri            ::horror::gl::pfn_glTexParameteri
#define glUniform1f                ::horror::gl::pfn_glUniform1f
#define glUniform1fv               ::horror::gl::pfn_glUniform1fv
#define glUniform1i                ::horror::gl::pfn_glUniform1i
#define glUniform1iv               ::horror::gl::pfn_glUniform1iv
#define glUniform2fv               ::horror::gl::pfn_glUniform2fv
#define glUniform3fv               ::horror::gl::pfn_glUniform3fv
#define glUniform4fv               ::horror::gl::pfn_glUniform4fv
#define glUniformMatrix3fv         ::horror::gl::pfn_glUniformMatrix3fv
#define glUniformMatrix4fv         ::horror::gl::pfn_glUniformMatrix4fv
#define glUseProgram               ::horror::gl::pfn_glUseProgram
#define glVertexAttribPointer      ::horror::gl::pfn_glVertexAttribPointer
#define glViewport                 ::horror::gl::pfn_glViewport
