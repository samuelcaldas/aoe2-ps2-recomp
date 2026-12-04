#include <aoe2/renderer/gles_ui_renderer.hpp>

#include <algorithm>

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#include "gles_functions.hpp"
#include "gles_internal.hpp"
#endif

namespace aoe2::renderer {

GlesUiRenderer::~GlesUiRenderer() { teardown(); }

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
namespace {

constexpr const char* kVertex = R"(
attribute vec2 a_pos;
void main() {
    gl_Position = vec4(a_pos, 0.0, 1.0);
})";

constexpr const char* kFragment = R"(
precision highp float;
uniform highp sampler2D u_source;
uniform highp sampler2D u_palette;
uniform vec2 u_source_size;
uniform vec4 u_sample_origin;  // visible destination origin, corresponding source texel
uniform vec2 u_sample_step;    // numerator increment per destination pixel
uniform vec4 u_remainder;      // high and low limbs of the initial remainder
uniform vec4 u_divisor;        // high and low limbs of twice the destination extent
uniform int u_format;
uniform vec4 u_color_key;
uniform vec4 u_modulation;

vec4 bytes(vec4 value) {
    return floor(value * 255.0 + 0.5);
}

vec4 decode_5551(vec4 raw) {
    float low = raw.r;
    float high = raw.a;
    vec3 five = vec3(mod(low, 32.0), floor(low / 32.0) + mod(high, 4.0) * 8.0,
                     mod(floor(high / 4.0), 32.0));
    return vec4(five * 8.0 + floor(five / 4.0), floor(high / 128.0) * 255.0);
}

vec4 sample_color(vec2 texel) {
    vec4 raw = bytes(texture2D(u_source, (texel + 0.5) / u_source_size));
    if (u_format == 1) return bytes(texture2D(u_palette, vec2((raw.r + 0.5) / 256.0, 0.5)));
    if (u_format == 2) return decode_5551(raw);
    return raw;
}

// Split the rational phase into base-4096 limbs so even large clipped
// rectangles can be sampled exactly with GLES 2 highp float arithmetic.
vec2 texel_offset() {
    const float base = 4096.0;
    vec2 advance = (floor(gl_FragCoord.xy) - u_sample_origin.xy) * u_sample_step;
    vec2 low = advance + u_remainder.zw;
    vec2 carry = floor(low / base);
    vec2 high = u_remainder.xy + carry;
    low -= carry * base;

    vec2 guess = floor((high + low / base) / (u_divisor.xy + u_divisor.zw / base));
    vec2 product = guess * u_divisor.zw;
    carry = floor(product / base);
    // The approximate quotient can land on either side of an integer boundary.
    vec2 high_delta = high - (guess * u_divisor.xy + carry);
    vec2 low_delta = low - (product - carry * base);
    vec2 borrow = step(0.0, low_delta) - 1.0;
    high_delta += borrow;
    low_delta -= borrow * base;
    vec2 high_cmp = high_delta - u_divisor.xy;
    vec2 too_low = max(step(1.0, high_cmp), (1.0 - step(1.0, abs(high_cmp))) *
                                          step(u_divisor.zw, low_delta));
    return guess - (1.0 - step(0.0, high_delta)) + too_low;
}

void main() {
    vec4 color = sample_color(u_sample_origin.zw + texel_offset());
    if (all(equal(color, u_color_key))) discard;
    gl_FragColor = min(floor(color * u_modulation / 128.0), 255.0) / 255.0;
})";

class RasterState {
public:
    RasterState() {
        glGetIntegerv(GL_COLOR_WRITEMASK, color_mask_);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        for (size_t i = 0; i < caps_.size(); ++i) {
            enabled_[i] = glIsEnabled(caps_[i]);
            glDisable(caps_[i]);
        }
    }

    ~RasterState() {
        glColorMask(color_mask_[0], color_mask_[1], color_mask_[2], color_mask_[3]);
        for (size_t i = 0; i < caps_.size(); ++i) {
            if (enabled_[i]) glEnable(caps_[i]);
        }
    }

private:
    static constexpr std::array<GLenum, 5> caps_{
        GL_CULL_FACE, GL_STENCIL_TEST, GL_DITHER, GL_SAMPLE_COVERAGE, GL_SAMPLE_ALPHA_TO_COVERAGE};
    GLboolean enabled_[caps_.size()]{};
    GLint color_mask_[4]{};
};

GLuint new_texture(GLenum format, uint32_t width, uint32_t height, const void* pixels) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (!texture) return 0;
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(format), width, height, 0, format, GL_UNSIGNED_BYTE, pixels);
    return texture;
}

GLenum upload_format(UiFormat format) {
    if (format == UiFormat::Indexed8) return GL_LUMINANCE;
    if (format == UiFormat::Rgb5551) return GL_LUMINANCE_ALPHA;
    return GL_RGBA;
}

struct SampleAxis {
    int64_t texel, step, remainder, divisor;
};

SampleAxis sample_axis(int first, int start, int end, int low, int high) {
    const int64_t extent = int64_t(end) - start;
    const int64_t samples = high - low;
    const int64_t numerator = (2 * (int64_t(first) - start) + 1) * samples;
    const int64_t divisor = 2 * extent;
    return {low + numerator / divisor, 2 * samples, numerator % divisor, divisor};
}

void split_uniform(GLint uniform, int64_t x, int64_t y) {
    constexpr int64_t base = 4096;
    glUniform4f(uniform, float(x / base), float(y / base), float(x % base), float(y % base));
}

} // namespace

bool GlesUiRenderer::initialize() {
    if (program_) return true;
    if (!gl::LoadFunctions()) return false;
    const GLuint vertex = gles::Compile(GL_VERTEX_SHADER, kVertex);
    if (!vertex) return false;
    const GLuint fragment = gles::Compile(GL_FRAGMENT_SHADER, kFragment);
    if (!fragment) {
        glDeleteShader(vertex);
        return false;
    }
    program_ = gles::Link(vertex, fragment);
    if (!program_) return false;

    constexpr std::array<const char*, kUniformCount> names{
        "u_source", "u_palette", "u_source_size", "u_sample_origin", "u_sample_step",
        "u_remainder", "u_divisor", "u_format", "u_color_key", "u_modulation"};
    for (size_t i = 0; i < names.size(); ++i) uniforms_[i] = glGetUniformLocation(program_, names[i]);

    GLint previous_buffer = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous_buffer);
    glGenBuffers(1, &vertex_buffer_);
    glGenFramebuffers(1, &framebuffer_);
    if (vertex_buffer_) {
        constexpr float triangle[]{-1, -1, 3, -1, -1, 3};
        glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(triangle), triangle, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(previous_buffer));
    }
    if (glGetError() == GL_NO_ERROR && framebuffer_ && vertex_buffer_) return true;
    teardown();
    return false;
}

bool GlesUiRenderer::attach(const Surface& surface) const {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface.texture, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool GlesUiRenderer::upload(const UiDrawList& list) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    for (const auto& [key, source] : list.Surfaces()) {
        const GLuint texture = new_texture(upload_format(source.format), source.width, source.height,
                                           source.pixels.empty() ? nullptr : source.pixels.data());
        if (!texture) return false;
        const Surface surface{texture, source.width, source.height, source.format};
        surfaces_.emplace(key, surface);
        if (source.format != UiFormat::RenderTarget) continue;
        if (!attach(surface)) return false;
        glClear(GL_COLOR_BUFFER_BIT);
    }
    for (const auto& [key, palette] : list.Palettes()) {
        const GLuint texture = new_texture(GL_RGBA, 256, 1, palette.data());
        if (!texture) return false;
        palettes_.emplace(key, texture);
    }
    return glGetError() == GL_NO_ERROR;
}

uint32_t GlesUiRenderer::snapshot(const Surface& target) {
    if (!scratch_) glGenTextures(1, &scratch_);
    if (!scratch_) return 0;
    glBindTexture(GL_TEXTURE_2D, scratch_);
    if (scratch_width_ != target.width || scratch_height_ != target.height) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, target.width, target.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        if (glGetError() != GL_NO_ERROR) return 0;
        scratch_width_ = target.width;
        scratch_height_ = target.height;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, target.width, target.height);
    return scratch_;
}

bool GlesUiRenderer::draw_texture(const UiDraw& command, const UiTexture& operation,
                                  const Surface& target, const ClipRect& area) {
    const auto& source = surfaces_.at(operation.source);
    const GLuint texture = operation.source == command.target ? snapshot(target) : source.texture;
    if (!texture) return false;
    glBindTexture(GL_TEXTURE_2D, texture);

    int format = 0;
    if (source.format == UiFormat::Rgb5551) format = 2;
    if (source.format == UiFormat::Indexed8) {
        format = 1;
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, palettes_.at(*operation.palette));
        glActiveTexture(GL_TEXTURE0);
    }
    glUniform1i(uniforms_[kFormat], format);
    glUniform2f(uniforms_[kSourceSize], float(source.width), float(source.height));
    const auto& dst = command.destination;
    const auto& crop = operation.crop;
    const auto x = sample_axis(area.left, dst.left, dst.right, crop.left, crop.right);
    const auto y = sample_axis(area.top, dst.top, dst.bottom, crop.top, crop.bottom);
    glUniform4f(uniforms_[kSampleOrigin], area.left, area.top, float(x.texel), float(y.texel));
    glUniform2f(uniforms_[kSampleStep], float(x.step), float(y.step));
    split_uniform(uniforms_[kRemainder], x.remainder, y.remainder);
    split_uniform(uniforms_[kDivisor], x.divisor, y.divisor);
    const auto& modulation = operation.modulation;
    glUniform4f(uniforms_[kModulation], modulation[0], modulation[1], modulation[2], modulation[3]);
    if (const auto& key = operation.colorKey)
        glUniform4f(uniforms_[kColorKey], (*key)[0], (*key)[1], (*key)[2], (*key)[3]);
    if (!operation.colorKey) glUniform4f(uniforms_[kColorKey], -1, -1, -1, -1);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
}

bool GlesUiRenderer::draw(const UiDraw& command) {
    const auto& target = surfaces_.at(command.target);
    const auto& dst = command.destination;
    const auto& clip = command.clip;
    const ClipRect area{
        std::max({0, dst.left, clip.left}), std::max({0, dst.top, clip.top}),
        std::min({int32_t(target.width), dst.right, clip.right}),
        std::min({int32_t(target.height), dst.bottom, clip.bottom})};
    if (area.Empty()) return true;
    if (!attach(target)) return false;
    glViewport(0, 0, target.width, target.height);
    glScissor(area.left, area.top, area.right - area.left, area.bottom - area.top);
    if (const auto* fill = std::get_if<UiFill>(&command.operation)) {
        const auto& color = fill->color;
        glClearColor(color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, color[3] / 255.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return true;
    }
    return draw_texture(command, std::get<UiTexture>(command.operation), target, area);
}

bool GlesUiRenderer::render(const UiDrawList& list) {
    if (!program_) return false;
    clear_resources();
    const gles::GlStateGuard guard;
    for (const auto& command : list.Commands()) {
        if (std::holds_alternative<UiUnsupported>(command)) return false;
    }

    const RasterState raster_state;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    if (!upload(list)) {
        clear_resources();
        return false;
    }
    glEnable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(program_);
    glUniform1i(uniforms_[kSource], 0);
    glUniform1i(uniforms_[kPalette], 1);
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    const bool drawn = std::ranges::all_of(list.Commands(), [this](const auto& command) {
        return draw(std::get<UiDraw>(command));
    });
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    if (glGetError() == GL_NO_ERROR && drawn) return true;
    clear_resources();
    return false;
}

bool GlesUiRenderer::read_rgba(UiKey key, std::span<UiColor> out) const {
    if (!target_texture(key)) return false;
    const auto& surface = surfaces_.at(key);
    if (out.size() < size_t(surface.width) * surface.height) return false;
    const gles::GlStateGuard guard;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    if (!attach(surface)) return false;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, surface.width, surface.height, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    return glGetError() == GL_NO_ERROR;
}

void GlesUiRenderer::clear_resources() {
    for (const auto& [key, surface] : surfaces_) glDeleteTextures(1, &surface.texture);
    for (const auto& [key, texture] : palettes_) glDeleteTextures(1, &texture);
    surfaces_.clear();
    palettes_.clear();
}

void GlesUiRenderer::teardown() {
    clear_resources();
    if (scratch_) glDeleteTextures(1, &scratch_);
    if (framebuffer_) glDeleteFramebuffers(1, &framebuffer_);
    if (vertex_buffer_) glDeleteBuffers(1, &vertex_buffer_);
    if (program_) glDeleteProgram(program_);
    scratch_ = scratch_width_ = scratch_height_ = framebuffer_ = vertex_buffer_ = program_ = 0;
}
#else
bool GlesUiRenderer::initialize() { return false; }
bool GlesUiRenderer::render(const UiDrawList&) { return false; }
bool GlesUiRenderer::read_rgba(UiKey, std::span<UiColor>) const { return false; }
void GlesUiRenderer::teardown() {}
#endif

uint32_t GlesUiRenderer::target_texture(UiKey key) const {
    const auto found = surfaces_.find(key);
    if (found == surfaces_.end() || found->second.format != UiFormat::RenderTarget) return 0;
    return found->second.texture;
}

} // namespace aoe2::renderer
