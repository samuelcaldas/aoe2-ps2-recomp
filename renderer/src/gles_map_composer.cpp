#include <aoe2/renderer/gles_map_composer.hpp>

#include <algorithm>
#include <vector>

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#include <GLES2/gl2.h>

#include "gles_functions.hpp"
#include "gles_internal.hpp"
#define AOE2_MAP_GL 1
#endif

namespace aoe2::renderer {

GlesMapComposer::~GlesMapComposer() { Teardown(); }

#if defined(AOE2_MAP_GL)
namespace {

enum Uniform { kSize, kTex, kPalette, kResolve, kUniformCount };
constexpr const char* kUniformNames[kUniformCount] = {"u_size", "u_tex", "u_palette", "u_resolve"};

constexpr const char* kVertex = R"(
attribute vec2 a_pos;
attribute vec2 a_uv;
uniform vec2 u_size;
varying vec2 v_uv;
void main() {
    v_uv = a_uv;
    gl_Position = vec4(a_pos / u_size * 2.0 - 1.0, 0.0, 1.0);
})";

// Resolve: palette lookup, effective alpha pre-applied by the CPU upload, composited over black.
// Passthrough: the HUD texture with its own alpha for the blend stage.
constexpr const char* kFragment = R"(
precision highp float;
uniform sampler2D u_tex;
uniform sampler2D u_palette;
uniform float u_resolve;
varying vec2 v_uv;
void main() {
    vec4 t = texture2D(u_tex, v_uv);
    if (u_resolve > 0.5) {
        float index = floor(t.r * 255.0 + 0.5);
        vec4 c = texture2D(u_palette, vec2((index + 0.5) / 256.0, 0.5));
        gl_FragColor = vec4(c.rgb * c.a, 1.0);
    } else {
        gl_FragColor = t;
    }
})";

GLuint NewTexture(GLsizei width, GLsizei height, const void* data) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    return texture;
}

}  // namespace

bool GlesMapComposer::Initialize() {
    if (program_) return true;
    if (!gl::LoadFunctions()) return false;
    const gles::GlStateGuard guard;
    const GLuint vertex = gles::Compile(GL_VERTEX_SHADER, kVertex);
    const GLuint fragment = gles::Compile(GL_FRAGMENT_SHADER, kFragment);
    if (!vertex || !fragment) {
        if (vertex) glDeleteShader(vertex);
        if (fragment) glDeleteShader(fragment);
        return false;
    }
    program_ = gles::Link(vertex, fragment);
    if (!program_) return false;
    for (int i = 0; i < kUniformCount; ++i) uniforms_[i] = glGetUniformLocation(program_, kUniformNames[i]);
    glGenBuffers(1, &vertex_buffer_);
    glGenFramebuffers(1, &framebuffer_);
    return true;
}

bool GlesMapComposer::EnsureTargets(uint32_t width, uint32_t height) {
    if (output_texture_ && width == width_ && height == height_) return true;
    if (output_texture_) glDeleteTextures(1, &output_texture_);
    if (hud_texture_) glDeleteTextures(1, &hud_texture_);
    output_texture_ = NewTexture(GLsizei(width), GLsizei(height), nullptr);
    hud_texture_ = 0;
    if (!palette_texture_) palette_texture_ = NewTexture(256, 1, std::vector<uint8_t>(1024).data());
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, output_texture_, 0);
    width_ = width;
    height_ = height;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool GlesMapComposer::Clear(uint32_t width, uint32_t height) {
    if (!program_ || !width || !height || width > 1920 || height > 1080) return false;
    const gles::GlStateGuard guard;
    if (!EnsureTargets(width, height)) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    return glGetError() == GL_NO_ERROR;
}

void GlesMapComposer::DrawQuad(float x0, float y0, float x1, float y1, float u1, float v1) {
    const float quad[] = {x0, y0, 0.0f, 0.0f, x1, y0, u1, 0.0f, x0, y1, 0.0f, v1,
                          x1, y0, u1, 0.0f,   x1, y1, u1, v1,   x0, y1, 0.0f, v1};
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

bool GlesMapComposer::Compose(const MapComposeInput& in) {
    if (!program_ || !in.palette || !in.index_texture || !in.index_width || !in.index_height) return false;
    if (in.output_width < 640 || in.output_width > 1920 || in.output_height < 448 || in.output_height > 1080) return false;
    const bool has_hud = !in.hud_rgba.empty();
    if ((!has_hud && !in.hud_rows.empty()) ||
        (has_hud && in.hud_rgba.size() < size_t(in.output_width) * in.output_height * 4)) return false;
    const gles::GlStateGuard guard;
    if (!EnsureTargets(in.output_width, in.output_height)) return false;

    std::vector<uint8_t> palette(256 * 4);  // effective colour with GS alpha 0..128 doubled
    for (size_t i = 0; i < 256; ++i) {
        const auto& color = (*in.palette)[i];
        for (size_t c = 0; c < 3; ++c) palette[i * 4 + c] = color[c];
        palette[i * 4 + 3] = uint8_t(std::min<uint32_t>(255u, uint32_t{color[3]} * 2u));
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, palette_texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, palette.data());

    glActiveTexture(GL_TEXTURE0);
    if (has_hud && !hud_texture_) {
        const std::vector<uint8_t> transparent(size_t(width_) * height_ * 4, 0);
        hud_texture_ = NewTexture(GLsizei(width_), GLsizei(height_), transparent.data());
    }
    glBindTexture(GL_TEXTURE_2D, hud_texture_);
    const size_t row_bytes = size_t(in.output_width) * 4;
    for (const RowRange& band : in.hud_rows) {
        if (band.first > in.output_height || band.count > in.output_height - band.first) return false;
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, GLint(band.first), GLsizei(in.output_width), GLsizei(band.count),
                        GL_RGBA, GL_UNSIGNED_BYTE, in.hud_rgba.data() + size_t(band.first) * row_bytes);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glViewport(0, 0, GLsizei(width_), GLsizei(height_));
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program_);
    glUniform2f(uniforms_[kSize], float(width_), float(height_));
    glUniform1i(uniforms_[kTex], 0);
    glUniform1i(uniforms_[kPalette], 1);
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<const void*>(2 * sizeof(float)));

    const uint32_t map_w = std::min(in.map_width, in.index_width), map_h = std::min(in.map_height, in.index_height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, in.index_texture);
    glUniform1f(uniforms_[kResolve], 1.0f);
    DrawQuad(float(in.map_x), float(in.map_y), float(in.map_x) + float(map_w), float(in.map_y) + float(map_h),
             float(map_w) / float(in.index_width), float(map_h) / float(in.index_height));

    if (has_hud) {
        glBindTexture(GL_TEXTURE_2D, hud_texture_);
        glUniform1f(uniforms_[kResolve], 0.0f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        DrawQuad(0.0f, 0.0f, float(width_), float(height_), 1.0f, 1.0f);
    }
    return glGetError() == GL_NO_ERROR;
}

void GlesMapComposer::Teardown() {
    if (!program_ && !output_texture_) return;
    if (output_texture_) glDeleteTextures(1, &output_texture_);
    if (hud_texture_) glDeleteTextures(1, &hud_texture_);
    if (palette_texture_) glDeleteTextures(1, &palette_texture_);
    if (vertex_buffer_) glDeleteBuffers(1, &vertex_buffer_);
    if (framebuffer_) glDeleteFramebuffers(1, &framebuffer_);
    if (program_) glDeleteProgram(program_);
    output_texture_ = hud_texture_ = palette_texture_ = vertex_buffer_ = framebuffer_ = program_ = 0;
    width_ = height_ = 0;
}
#else
bool GlesMapComposer::Initialize() { return false; }
bool GlesMapComposer::Compose(const MapComposeInput&) { return false; }
bool GlesMapComposer::Clear(uint32_t, uint32_t) { return false; }
void GlesMapComposer::Teardown() {}
#endif

}  // namespace aoe2::renderer
