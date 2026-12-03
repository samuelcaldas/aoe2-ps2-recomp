#include <aoe2/renderer/gles_map_renderer.hpp>

#include <algorithm>
#include <array>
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

// Per-texel class (alpha): 1 writes the index, 2 ORs the player word, 3 remaps the destination
// through the shadow LUT, 4/5 write an outline colour when enabled; anything else is
// discarded. Region coverage and the guest's masked pass B apply to every written value.
constexpr const char* kFragment = R"(
precision highp float;
uniform sampler2D u_tex;      // unit 0: L = index, A = class
uniform sampler2D u_dst;      // unit 1: target before the draw (shadow reads it)
uniform sampler2D u_lut;      // unit 2: 256x1 shadow table
uniform sampler2D u_region;   // unit 3: target-sized visible-span coverage
uniform vec2 u_size;
uniform float u_player;
uniform float u_use_region;
uniform float u_has_lut;
uniform float u_outline_mask;
uniform vec2 u_outline_color;
uniform float u_masked;
uniform vec4 u_keep0, u_keep1, u_keep2, u_keep3;  // byte (x&3) of mask word (y&3)
uniform vec4 u_force0, u_force1, u_force2, u_force3;
uniform float u_fill_mode;    // 1: write u_fill_index everywhere in the quad
uniform float u_fill_index;
varying vec2 v_uv;

float andb(float a, float b) {
    float r = 0.0, p = 1.0;
    for (int i = 0; i < 8; i++) {
        r += mod(floor(a / p), 2.0) * mod(floor(b / p), 2.0) * p;
        p *= 2.0;
    }
    return r;
}
float orb(float a, float b) {
    float r = 0.0, p = 1.0;
    for (int i = 0; i < 8; i++) {
        r += max(mod(floor(a / p), 2.0), mod(floor(b / p), 2.0)) * p;
        p *= 2.0;
    }
    return r;
}
float lane(vec4 v, float i) {
    if (i < 0.5) return v.x;
    if (i < 1.5) return v.y;
    if (i < 2.5) return v.z;
    return v.w;
}
vec4 row(float y, vec4 r0, vec4 r1, vec4 r2, vec4 r3) {
    if (y < 0.5) return r0;
    if (y < 1.5) return r1;
    if (y < 2.5) return r2;
    return r3;
}
void main() {
    vec2 dst_uv = gl_FragCoord.xy / u_size;
    if (u_use_region > 0.5 && texture2D(u_region, dst_uv).r < 0.001) discard;  // coverage is a non-zero byte
    float value;
    if (u_fill_mode > 0.5) {
        value = u_fill_index;
    } else {
        vec4 t = texture2D(u_tex, v_uv);
        float index = floor(t.r * 255.0 + 0.5);
        float texel_class = floor(t.a * 255.0 + 0.5);
        if (texel_class == 1.0) {
            value = index;
        } else if (texel_class == 2.0) {
            value = u_player > 0.5 ? orb(index, u_player) : index;
        } else if (texel_class == 3.0) {
            if (u_has_lut < 0.5) discard;
            float dst = floor(texture2D(u_dst, dst_uv).r * 255.0 + 0.5);
            value = floor(texture2D(u_lut, vec2((dst + 0.5) / 256.0, 0.5)).r * 255.0 + 0.5);
        } else if (texel_class == 4.0) {
            if (mod(u_outline_mask, 2.0) < 0.5) discard;
            value = u_outline_color.x;
        } else if (texel_class == 5.0) {
            if (mod(floor(u_outline_mask / 2.0), 2.0) < 0.5) discard;
            value = u_outline_color.y;
        } else {
            discard;
        }
    }
    if (u_masked > 0.5) {
        float xi = mod(floor(gl_FragCoord.x), 4.0);
        float yi = mod(floor(gl_FragCoord.y), 4.0);
        value = orb(andb(value, lane(row(yi, u_keep0, u_keep1, u_keep2, u_keep3), xi)),
                    lane(row(yi, u_force0, u_force1, u_force2, u_force3), xi));
    }
    gl_FragColor = vec4(value / 255.0, 0.0, 0.0, 1.0);
})";

constexpr std::array<const char*, 21> kUniformNames = {
    "u_size", "u_tex", "u_dst", "u_lut", "u_region", "u_player", "u_use_region", "u_has_lut", "u_outline_mask",
    "u_outline_color", "u_masked", "u_fill_mode", "u_fill_index", "u_keep0", "u_keep1", "u_keep2", "u_keep3",
    "u_force0", "u_force1", "u_force2", "u_force3"};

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
        for (GLenum unit = GL_TEXTURE1; unit <= GL_TEXTURE3; ++unit) {
            glActiveTexture(unit);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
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
    for (size_t i = 0; i < kUniformNames.size(); ++i)
        uniforms_[i] = glGetUniformLocation(program_, kUniformNames[i]);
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
    if (scratch_texture_) glDeleteTextures(1, &scratch_texture_);
    scratch_texture_ = NewTexture(GL_RGBA, GLsizei(width), GLsizei(height), nullptr);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void GlesMapRenderer::SetCommandUniforms(const MapDrawCommand& command, bool has_lut) {
    glUniform1f(uniforms_[kPlayer], float(command.player_base));
    glUniform1f(uniforms_[kUseRegion], command.region ? 1.0f : 0.0f);
    glUniform1f(uniforms_[kHasLut], has_lut ? 1.0f : 0.0f);
    glUniform1f(uniforms_[kOutlineMask], float(command.outline_mask));
    glUniform2f(uniforms_[kOutlineColor], float(command.outline_color[0]), float(command.outline_color[1]));
    glUniform1f(uniforms_[kMasked], command.masked ? 1.0f : 0.0f);
    if (!command.masked) return;
    for (int row = 0; row < 4; ++row) {
        const uint32_t keep = command.mask_word[row], force = command.or_word[row];
        glUniform4f(uniforms_[kKeep0 + row], float(keep & 255u), float((keep >> 8) & 255u),
                    float((keep >> 16) & 255u), float(keep >> 24));
        glUniform4f(uniforms_[kForce0 + row], float(force & 255u), float((force >> 8) & 255u),
                    float((force >> 16) & 255u), float(force >> 24));
    }
}

void GlesMapRenderer::DrawQuad(float x0, float y0, float x1, float y1, bool mirror) {
    const float u0 = mirror ? 1.0f : 0.0f, u1 = mirror ? 0.0f : 1.0f;
    const float quad[] = {x0, y0, u0, 0.0f, x1, y0, u1, 0.0f, x0, y1, u0, 1.0f,
                          x1, y0, u1, 0.0f, x1, y1, u1, 1.0f, x0, y1, u0, 1.0f};
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

// Shadow texels read the destination: snapshot the touched rectangle into the scratch texture.
void GlesMapRenderer::SnapshotDestination(const ClipRect& area) {
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, scratch_texture_);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, area.left, area.top, area.left, area.top,
                        area.right - area.left, area.bottom - area.top);
    glActiveTexture(GL_TEXTURE0);
}

void GlesMapRenderer::DrawShape(const MapDrawCommand& command, const MapDrawList& list) {
    const auto image = list.ShareImage(command.image);
    const GLuint texture = cache_.Acquire(image);
    if (!texture) return;  // missing image: RasterizeReference counts it
    const LutId lut = image->HasClass(TexelClass::Shadow) ? command.shadow_lut : 0;
    const bool has_lut = lut && BindLut(lut);
    if (has_lut) {
        const ClipRect shape{command.x, command.y, command.x + int32_t(image->Width()),
                             command.y + int32_t(image->Height())};
        const ClipRect area{std::max({command.clip.left, shape.left, 0}), std::max({command.clip.top, shape.top, 0}),
                            std::min({command.clip.right, shape.right, int32_t(width_)}),
                            std::min({command.clip.bottom, shape.bottom, int32_t(height_)})};
        if (area.Empty()) return;
        SnapshotDestination(area);
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1f(uniforms_[kFillMode], 0.0f);
    SetCommandUniforms(command, has_lut);
    DrawQuad(float(command.x), float(command.y), float(command.x) + float(image->Width()),
             float(command.y) + float(image->Height()), command.mirror);
}

void GlesMapRenderer::DrawFill(const MapDrawCommand& command) {
    const bool plain = !command.region && !command.masked;
    if (plain) {
        glClearColor(float(command.fill_index) / 255.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    glUniform1f(uniforms_[kFillMode], 1.0f);
    glUniform1f(uniforms_[kFillIndex], float(command.fill_index));
    SetCommandUniforms(command, false);
    DrawQuad(float(command.clip.left), float(command.clip.top), float(command.clip.right),
             float(command.clip.bottom), false);
}

bool GlesMapRenderer::BindLut(LutId id) {
    const auto found = lut_textures_.find(id);
    if (found == lut_textures_.end()) return false;
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, found->second);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

void GlesMapRenderer::BindRegion(RegionId id) {
    const auto found = region_textures_.find(id);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, found == region_textures_.end() ? 0 : found->second.texture);
    glActiveTexture(GL_TEXTURE0);
}

uint32_t GlesMapRenderer::NewTexture(uint32_t format, int32_t width, int32_t height, const void* data) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(format), width, height, 0, format, GL_UNSIGNED_BYTE, data);
    return texture;
}

// Uploads the list's LUTs every pass (256 bytes each) and its region masks only when the
// guest produced a new mask for that id (identity of the shared coverage).
void GlesMapRenderer::UploadResources(const MapDrawList& list) {
    for (const auto& [id, table] : list.Luts()) {
        auto& texture = lut_textures_[id];
        if (texture) glDeleteTextures(1, &texture);
        texture = NewTexture(GL_LUMINANCE, 256, 1, table.data());
    }
    for (auto it = region_textures_.begin(); it != region_textures_.end();) {
        if (list.Regions().count(it->first)) { ++it; continue; }
        glDeleteTextures(1, &it->second.texture);
        it = region_textures_.erase(it);
    }
    for (const auto& [id, coverage] : list.Regions()) {
        RegionTexture& entry = region_textures_[id];
        if (entry.texture && entry.source.lock() == coverage && entry.width == width_ && entry.height == height_)
            continue;
        if (entry.texture) glDeleteTextures(1, &entry.texture);
        entry = {NewTexture(GL_LUMINANCE, GLsizei(width_), GLsizei(height_), coverage->data()), coverage, width_,
                 height_};
    }
}

bool GlesMapRenderer::Render(const MapDrawList& list) {
    if (!program_ || !list.Sealed()) return false;
    const GlStateGuard guard;
    if (!EnsureTarget(list.Width(), list.Height())) return false;
    UploadResources(list);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glViewport(0, 0, GLsizei(width_), GLsizei(height_));
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(program_);
    glUniform2f(uniforms_[kSize], float(width_), float(height_));
    glUniform1i(uniforms_[kTex], 0);
    glUniform1i(uniforms_[kDst], 1);
    glUniform1i(uniforms_[kLut], 2);
    glUniform1i(uniforms_[kRegion], 3);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(2 * sizeof(float)));
    RegionId bound_region = 0;
    for (const MapDrawCommand& command : list.Commands()) {
        if (command.clip.Empty()) continue;
        if (command.region && !list.FindRegion(command.region)) continue;
        if (command.region != bound_region) { BindRegion(command.region); bound_region = command.region; }
        Scissor(command.clip, width_, height_);
        if (command.kind == DrawKind::Fill) DrawFill(command);
        else DrawShape(command, list);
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
    for (auto& [id, texture] : lut_textures_) glDeleteTextures(1, &texture);
    for (auto& [id, entry] : region_textures_) glDeleteTextures(1, &entry.texture);
    lut_textures_.clear();
    region_textures_.clear();
    if (scratch_texture_) glDeleteTextures(1, &scratch_texture_);
    scratch_texture_ = 0;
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
void GlesMapRenderer::DrawFill(const MapDrawCommand&) {}
void GlesMapRenderer::DrawQuad(float, float, float, float, bool) {}
void GlesMapRenderer::SetCommandUniforms(const MapDrawCommand&, bool) {}
void GlesMapRenderer::SnapshotDestination(const ClipRect&) {}
bool GlesMapRenderer::BindLut(LutId) { return false; }
void GlesMapRenderer::BindRegion(RegionId) {}
void GlesMapRenderer::UploadResources(const MapDrawList&) {}
uint32_t GlesMapRenderer::NewTexture(uint32_t, int32_t, int32_t, const void*) { return 0; }
bool GlesMapRenderer::Render(const MapDrawList&) { return false; }
bool GlesMapRenderer::ReadIndices(std::span<uint8_t>) const { return false; }
void GlesMapRenderer::Teardown() {}
#endif

}  // namespace aoe2::renderer
