#include <aoe2/renderer/gles_map_renderer.hpp>

#include <algorithm>
#include <vector>

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#include <GLES2/gl2.h>

#include "gles_functions.hpp"
#define AOE2_MAP_GL 1
#endif

namespace aoe2::renderer {

GlesMapRenderer::~GlesMapRenderer() { Teardown(); }

#if defined(AOE2_MAP_GL)
namespace {

// Pixel coordinates map straight to rows of glReadPixels, so list row y is target row y.
constexpr const char* kVertex = R"(
attribute vec2 a_pos;
attribute vec2 a_uv;
uniform vec2 u_size;
varying vec2 v_uv;
void main() {
    v_uv = a_uv;
    gl_Position = vec4(a_pos / u_size * 2.0 - 1.0, 0.0, 1.0);
})";

// Class 1 writes the index, class 2 adds the player base, anything else keeps the destination.
constexpr const char* kFragment = R"(
precision highp float;
uniform sampler2D u_tex;
uniform float u_player;
varying vec2 v_uv;
void main() {
    vec4 t = texture2D(u_tex, v_uv);
    float index = floor(t.r * 255.0 + 0.5);
    float texel_class = floor(t.a * 255.0 + 0.5);
    if (texel_class == 2.0) index = mod(index + u_player, 256.0);
    else if (texel_class != 1.0) discard;
    gl_FragColor = vec4(index / 255.0, 0.0, 0.0, 1.0);
})";

GLuint Compile(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    glDeleteShader(shader);
    return 0;
}

GLuint Link(GLuint vertex, GLuint fragment) {
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "a_pos");
    glBindAttribLocation(program, 1, "a_uv");
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok) return program;
    glDeleteProgram(program);
    return 0;
}

void Scissor(const ClipRect& clip, uint32_t width, uint32_t height) {
    const int32_t left = std::max(clip.left, 0), top = std::max(clip.top, 0);
    const int32_t right = std::min(clip.right, int32_t(width)), bottom = std::min(clip.bottom, int32_t(height));
    glScissor(left, top, std::max(right - left, 0), std::max(bottom - top, 0));
}

// Saves and restores the GL state Render/ReadIndices touch, so a caller sharing the
// context (the presenter) finds its framebuffer, viewport, program, bindings and
// vertex attributes unchanged.
class GlStateGuard {
public:
    GlStateGuard() {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer_);
        glGetIntegerv(GL_VIEWPORT, viewport_);
        glGetIntegerv(GL_SCISSOR_BOX, scissor_box_);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture_);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array_buffer_);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color_);
        glGetIntegerv(GL_PACK_ALIGNMENT, &pack_alignment_);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack_alignment_);
        scissor_ = glIsEnabled(GL_SCISSOR_TEST);
        blend_ = glIsEnabled(GL_BLEND);
        depth_ = glIsEnabled(GL_DEPTH_TEST);
        for (GLuint i = 0; i < 2; ++i) SaveAttribute(i);
    }
    ~GlStateGuard() {
        for (GLuint i = 0; i < 2; ++i) RestoreAttribute(i);
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(framebuffer_));
        glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
        glScissor(scissor_box_[0], scissor_box_[1], scissor_box_[2], scissor_box_[3]);
        glUseProgram(GLuint(program_));
        glBindTexture(GL_TEXTURE_2D, GLuint(texture_));
        glActiveTexture(GLenum(active_texture_));
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(array_buffer_));
        glClearColor(clear_color_[0], clear_color_[1], clear_color_[2], clear_color_[3]);
        glPixelStorei(GL_PACK_ALIGNMENT, pack_alignment_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, unpack_alignment_);
        Toggle(GL_SCISSOR_TEST, scissor_);
        Toggle(GL_BLEND, blend_);
        Toggle(GL_DEPTH_TEST, depth_);
    }

private:
    struct Attribute {
        GLint enabled = 0, size = 4, type = GL_FLOAT, normalized = 0, stride = 0, buffer = 0;
        void* pointer = nullptr;
    };
    static void Toggle(GLenum cap, GLboolean on) { on ? glEnable(cap) : glDisable(cap); }
    void SaveAttribute(GLuint i) {
        Attribute& a = attributes_[i];
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &a.enabled);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_SIZE, &a.size);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_TYPE, &a.type);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &a.normalized);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &a.stride);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &a.buffer);
        glGetVertexAttribPointerv(i, GL_VERTEX_ATTRIB_ARRAY_POINTER, &a.pointer);
    }
    void RestoreAttribute(GLuint i) {
        const Attribute& a = attributes_[i];
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(a.buffer));
        glVertexAttribPointer(i, a.size, GLenum(a.type), GLboolean(a.normalized), a.stride, a.pointer);
        a.enabled ? glEnableVertexAttribArray(i) : glDisableVertexAttribArray(i);
    }

    GLint framebuffer_ = 0, viewport_[4]{}, scissor_box_[4]{}, program_ = 0, active_texture_ = GL_TEXTURE0;
    GLint texture_ = 0, array_buffer_ = 0, pack_alignment_ = 4, unpack_alignment_ = 4;
    GLfloat clear_color_[4]{};
    GLboolean scissor_ = GL_FALSE, blend_ = GL_FALSE, depth_ = GL_FALSE;
    Attribute attributes_[2];
};

}  // namespace

bool GlesMapRenderer::Initialize() {
    if (program_) return true;
    if (!gl::LoadFunctions()) return false;
    const GlStateGuard guard;
    const GLuint vertex = Compile(GL_VERTEX_SHADER, kVertex);
    const GLuint fragment = Compile(GL_FRAGMENT_SHADER, kFragment);
    if (!vertex || !fragment) {
        if (vertex) glDeleteShader(vertex);
        if (fragment) glDeleteShader(fragment);
        return false;
    }
    program_ = Link(vertex, fragment);
    if (!program_) return false;
    size_location_ = glGetUniformLocation(program_, "u_size");
    player_location_ = glGetUniformLocation(program_, "u_player");
    texture_location_ = glGetUniformLocation(program_, "u_tex");
    glGenBuffers(1, &vertex_buffer_);
    glGenFramebuffers(1, &framebuffer_);
    return vertex_buffer_ && framebuffer_;
}

bool GlesMapRenderer::EnsureTarget(uint32_t width, uint32_t height) {
    if (target_texture_ && width == width_ && height == height_) return true;
    if (target_texture_) glDeleteTextures(1, &target_texture_);
    glGenTextures(1, &target_texture_);
    glBindTexture(GL_TEXTURE_2D, target_texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, GLsizei(width), GLsizei(height), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target_texture_, 0);
    width_ = width;
    height_ = height;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void GlesMapRenderer::DrawShape(const MapDrawCommand& command, const MapDrawList& list) {
    const auto image = list.ShareImage(command.image);
    const GLuint texture = cache_.Acquire(image);
    if (!texture) return;  // missing image: RasterizeReference counts it
    const float x0 = float(command.x), y0 = float(command.y);
    const float x1 = x0 + float(image->Width()), y1 = y0 + float(image->Height());
    const float u0 = command.mirror ? 1.0f : 0.0f, u1 = command.mirror ? 0.0f : 1.0f;
    const float quad[] = {x0, y0, u0, 0.0f, x1, y0, u1, 0.0f, x0, y1, u0, 1.0f,
                          x1, y0, u1, 0.0f, x1, y1, u1, 1.0f, x0, y1, u0, 1.0f};
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1f(player_location_, float(command.player_base));
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

bool GlesMapRenderer::Render(const MapDrawList& list) {
    if (!program_ || !list.Sealed()) return false;
    const GlStateGuard guard;
    if (!EnsureTarget(list.Width(), list.Height())) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glViewport(0, 0, GLsizei(width_), GLsizei(height_));
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(program_);
    glUniform2f(size_location_, float(width_), float(height_));
    glUniform1i(texture_location_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(2 * sizeof(float)));
    for (const MapDrawCommand& command : list.Commands()) {
        if (command.clip.Empty()) continue;
        Scissor(command.clip, width_, height_);
        if (command.kind == DrawKind::Fill) {
            glClearColor(float(command.fill_index) / 255.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            continue;
        }
        DrawShape(command, list);
    }
    glDisable(GL_SCISSOR_TEST);
    cache_.Collect();
    return glGetError() == GL_NO_ERROR;
}

bool GlesMapRenderer::ReadIndices(std::span<uint8_t> out) const {
    if (!target_texture_ || out.size() < size_t(width_) * height_) return false;
    const GlStateGuard guard;
    std::vector<uint8_t> rgba(size_t(width_) * height_ * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    for (size_t i = 0; i < size_t(width_) * height_; ++i) out[i] = rgba[i * 4];
    return glGetError() == GL_NO_ERROR;
}

void GlesMapRenderer::Teardown() {
    cache_.Clear();
    if (target_texture_) glDeleteTextures(1, &target_texture_);
    if (framebuffer_) glDeleteFramebuffers(1, &framebuffer_);
    if (vertex_buffer_) glDeleteBuffers(1, &vertex_buffer_);
    if (program_) glDeleteProgram(program_);
    target_texture_ = framebuffer_ = vertex_buffer_ = program_ = 0;
    width_ = height_ = 0;
}
#else
bool GlesMapRenderer::Initialize() { return false; }
bool GlesMapRenderer::EnsureTarget(uint32_t, uint32_t) { return false; }
void GlesMapRenderer::DrawShape(const MapDrawCommand&, const MapDrawList&) {}
bool GlesMapRenderer::Render(const MapDrawList&) { return false; }
bool GlesMapRenderer::ReadIndices(std::span<uint8_t>) const { return false; }
void GlesMapRenderer::Teardown() {}
#endif

}  // namespace aoe2::renderer
