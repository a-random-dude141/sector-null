#include "render/GlLoader.hpp"

#include <SDL3/SDL_video.h>

namespace horror::gl {

#define HORROR_GL_DEFINE(RET, NAME, PARAMS) PFN_##NAME pfn_##NAME = nullptr;
HORROR_GL_FUNCTIONS(HORROR_GL_DEFINE)
#undef HORROR_GL_DEFINE

bool loadOpenGlFunctions(std::string* errOut) {
    bool ok = true;
    std::string missing;

#define HORROR_GL_LOAD(RET, NAME, PARAMS)                                \
    do {                                                                 \
        SDL_FunctionPointer fp = SDL_GL_GetProcAddress(#NAME);           \
        pfn_##NAME = reinterpret_cast<PFN_##NAME>(fp);                   \
        if (pfn_##NAME == nullptr) {                                     \
            ok = false;                                                  \
            if (!missing.empty()) {                                      \
                missing += ", ";                                         \
            }                                                            \
            missing += #NAME;                                            \
        }                                                                \
    } while (false);

    HORROR_GL_FUNCTIONS(HORROR_GL_LOAD)

#undef HORROR_GL_LOAD

    if (!ok && errOut != nullptr) {
        *errOut = "Failed to load OpenGL 3.3 Core functions: " + missing;
    }
    return ok;
}

} // namespace horror::gl
