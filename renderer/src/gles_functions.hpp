#pragma once
// GL entry points used by the map renderer, resolved at runtime with eglGetProcAddress
// instead of linked directly. On Switch, Mesa is linked statically: referencing new GL
// entry points from here pulled extra Mesa archive members into the NRO and broke the
// presenter's first shader compile at boot. Resolving through EGL adds no link-time
// references. Include this after <GLES2/gl2.h>; the gl* names below become table calls.

#include <GLES2/gl2.h>

#define AOE2_GL_FUNCTIONS(X) \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) \
    X(PFNGLBINDBUFFERPROC, glBindBuffer) \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLBINDTEXTUREPROC, glBindTexture) \
    X(PFNGLBUFFERDATAPROC, glBufferData) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLBLENDFUNCPROC, glBlendFunc) \
    X(PFNGLCLEARPROC, glClear) \
    X(PFNGLCOPYTEXSUBIMAGE2DPROC, glCopyTexSubImage2D) \
    X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D) \
    X(PFNGLUNIFORM4FPROC, glUniform4f) \
    X(PFNGLCLEARCOLORPROC, glClearColor) \
    X(PFNGLCOLORMASKPROC, glColorMask) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) \
    X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLCREATESHADERPROC, glCreateShader) \
    X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
    X(PFNGLDELETESHADERPROC, glDeleteShader) \
    X(PFNGLDELETETEXTURESPROC, glDeleteTextures) \
    X(PFNGLDISABLEPROC, glDisable) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray) \
    X(PFNGLDRAWARRAYSPROC, glDrawArrays) \
    X(PFNGLENABLEPROC, glEnable) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLGENBUFFERSPROC, glGenBuffers) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
    X(PFNGLGENTEXTURESPROC, glGenTextures) \
    X(PFNGLGETERRORPROC, glGetError) \
    X(PFNGLGETFLOATVPROC, glGetFloatv) \
    X(PFNGLGETINTEGERVPROC, glGetIntegerv) \
    X(PFNGLGETSTRINGPROC, glGetString) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLGETVERTEXATTRIBIVPROC, glGetVertexAttribiv) \
    X(PFNGLGETVERTEXATTRIBPOINTERVPROC, glGetVertexAttribPointerv) \
    X(PFNGLISENABLEDPROC, glIsEnabled) \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLPIXELSTOREIPROC, glPixelStorei) \
    X(PFNGLREADPIXELSPROC, glReadPixels) \
    X(PFNGLSCISSORPROC, glScissor) \
    X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLTEXIMAGE2DPROC, glTexImage2D) \
    X(PFNGLTEXPARAMETERIPROC, glTexParameteri) \
    X(PFNGLUNIFORM1FPROC, glUniform1f) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) \
    X(PFNGLUNIFORM2FPROC, glUniform2f) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLVIEWPORTPROC, glViewport)

namespace aoe2::renderer::gl {

struct FunctionTable {
#define AOE2_GL_DECLARE(type, name) type name = nullptr;
    AOE2_GL_FUNCTIONS(AOE2_GL_DECLARE)
#undef AOE2_GL_DECLARE
};

FunctionTable& Functions();
/// Resolves every entry point with eglGetProcAddress; needs a current context.
/// Returns false (and leaves the table unusable) if any entry point is missing.
bool LoadFunctions();

}  // namespace aoe2::renderer::gl

#if !defined(AOE2_GL_NO_REMAP)
#define glGetString ::aoe2::renderer::gl::Functions().glGetString
#define glCopyTexSubImage2D ::aoe2::renderer::gl::Functions().glCopyTexSubImage2D
#define glTexSubImage2D ::aoe2::renderer::gl::Functions().glTexSubImage2D
#define glUniform4f ::aoe2::renderer::gl::Functions().glUniform4f
#define glActiveTexture ::aoe2::renderer::gl::Functions().glActiveTexture
#define glAttachShader ::aoe2::renderer::gl::Functions().glAttachShader
#define glBindAttribLocation ::aoe2::renderer::gl::Functions().glBindAttribLocation
#define glBindBuffer ::aoe2::renderer::gl::Functions().glBindBuffer
#define glBindFramebuffer ::aoe2::renderer::gl::Functions().glBindFramebuffer
#define glBindTexture ::aoe2::renderer::gl::Functions().glBindTexture
#define glBufferData ::aoe2::renderer::gl::Functions().glBufferData
#define glCheckFramebufferStatus ::aoe2::renderer::gl::Functions().glCheckFramebufferStatus
#define glBlendFunc ::aoe2::renderer::gl::Functions().glBlendFunc
#define glClear ::aoe2::renderer::gl::Functions().glClear
#define glColorMask ::aoe2::renderer::gl::Functions().glColorMask
#define glClearColor ::aoe2::renderer::gl::Functions().glClearColor
#define glCompileShader ::aoe2::renderer::gl::Functions().glCompileShader
#define glCreateProgram ::aoe2::renderer::gl::Functions().glCreateProgram
#define glCreateShader ::aoe2::renderer::gl::Functions().glCreateShader
#define glDeleteBuffers ::aoe2::renderer::gl::Functions().glDeleteBuffers
#define glDeleteFramebuffers ::aoe2::renderer::gl::Functions().glDeleteFramebuffers
#define glDeleteProgram ::aoe2::renderer::gl::Functions().glDeleteProgram
#define glDeleteShader ::aoe2::renderer::gl::Functions().glDeleteShader
#define glDeleteTextures ::aoe2::renderer::gl::Functions().glDeleteTextures
#define glDisable ::aoe2::renderer::gl::Functions().glDisable
#define glDisableVertexAttribArray ::aoe2::renderer::gl::Functions().glDisableVertexAttribArray
#define glDrawArrays ::aoe2::renderer::gl::Functions().glDrawArrays
#define glEnable ::aoe2::renderer::gl::Functions().glEnable
#define glEnableVertexAttribArray ::aoe2::renderer::gl::Functions().glEnableVertexAttribArray
#define glFramebufferTexture2D ::aoe2::renderer::gl::Functions().glFramebufferTexture2D
#define glGenBuffers ::aoe2::renderer::gl::Functions().glGenBuffers
#define glGenFramebuffers ::aoe2::renderer::gl::Functions().glGenFramebuffers
#define glGenTextures ::aoe2::renderer::gl::Functions().glGenTextures
#define glGetError ::aoe2::renderer::gl::Functions().glGetError
#define glGetFloatv ::aoe2::renderer::gl::Functions().glGetFloatv
#define glGetIntegerv ::aoe2::renderer::gl::Functions().glGetIntegerv
#define glGetProgramiv ::aoe2::renderer::gl::Functions().glGetProgramiv
#define glGetShaderiv ::aoe2::renderer::gl::Functions().glGetShaderiv
#define glGetUniformLocation ::aoe2::renderer::gl::Functions().glGetUniformLocation
#define glGetVertexAttribiv ::aoe2::renderer::gl::Functions().glGetVertexAttribiv
#define glGetVertexAttribPointerv ::aoe2::renderer::gl::Functions().glGetVertexAttribPointerv
#define glIsEnabled ::aoe2::renderer::gl::Functions().glIsEnabled
#define glLinkProgram ::aoe2::renderer::gl::Functions().glLinkProgram
#define glPixelStorei ::aoe2::renderer::gl::Functions().glPixelStorei
#define glReadPixels ::aoe2::renderer::gl::Functions().glReadPixels
#define glScissor ::aoe2::renderer::gl::Functions().glScissor
#define glShaderSource ::aoe2::renderer::gl::Functions().glShaderSource
#define glTexImage2D ::aoe2::renderer::gl::Functions().glTexImage2D
#define glTexParameteri ::aoe2::renderer::gl::Functions().glTexParameteri
#define glUniform1f ::aoe2::renderer::gl::Functions().glUniform1f
#define glUniform1i ::aoe2::renderer::gl::Functions().glUniform1i
#define glUniform2f ::aoe2::renderer::gl::Functions().glUniform2f
#define glUseProgram ::aoe2::renderer::gl::Functions().glUseProgram
#define glVertexAttribPointer ::aoe2::renderer::gl::Functions().glVertexAttribPointer
#define glViewport ::aoe2::renderer::gl::Functions().glViewport
#endif
