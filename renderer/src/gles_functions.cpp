#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#define AOE2_GL_NO_REMAP 1  // this file fills the table: keep gl* as plain names
#include "gles_functions.hpp"

#include <EGL/egl.h>

namespace aoe2::renderer::gl {

FunctionTable& Functions() {
    static FunctionTable table;
    return table;
}

bool LoadFunctions() {
    FunctionTable& table = Functions();
    if (table.glViewport) return true;
    FunctionTable loaded;
    bool complete = true;
#define AOE2_GL_LOAD(type, name)                                                     \
    loaded.name = reinterpret_cast<type>(eglGetProcAddress(#name));                  \
    complete = complete && loaded.name != nullptr;
    AOE2_GL_FUNCTIONS(AOE2_GL_LOAD)
#undef AOE2_GL_LOAD
    if (complete) table = loaded;
    return complete;
}

}  // namespace aoe2::renderer::gl

#endif
