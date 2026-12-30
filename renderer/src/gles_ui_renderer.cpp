#include <aoe2/renderer/gles_ui_renderer.hpp>

#include <algorithm>

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#include "gles_functions.hpp"
#include "gles_internal.hpp"
#endif

namespace aoe2::renderer {

GlesUiRenderer::~GlesUiRenderer() { teardown(); }

void GlesUiRenderer::context_destroyed() {
    resources_ = {};
    pipeline_ = {};
}

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
namespace {

constexpr const char* VERTEX = R"(
attribute vec2 a_pos;
void main() {
    gl_Position = vec4(a_pos, 0.0, 1.0);
})";

constexpr const char* FRAGMENT = R"(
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

int shader_format(UiFormat format) {
    if (format == UiFormat::Indexed8) return 1;
    if (format == UiFormat::Rgb5551) return 2;
    return 0;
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

GLuint build_program() {
    const GLuint vertex = gles::Compile(GL_VERTEX_SHADER, VERTEX);
    if (!vertex) return 0;
    const GLuint fragment = gles::Compile(GL_FRAGMENT_SHADER, FRAGMENT);
    if (fragment) return gles::Link(vertex, fragment);
    glDeleteShader(vertex);
    return 0;
}

ClipRect visible_area(const UiDraw& command, uint32_t width, uint32_t height) {
    const auto& dst = command.destination;
    const auto& clip = command.clip;
    return {
        std::max({0, dst.left, clip.left}), std::max({0, dst.top, clip.top}),
        std::min({int32_t(width), dst.right, clip.right}),
        std::min({int32_t(height), dst.bottom, clip.bottom})};
}

bool draw_fill(const UiFill& fill) {
    const auto& color = fill.color;
    glClearColor(color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, color[3] / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

} // namespace

bool GlesUiRenderer::initialize() {
    if (pipeline_.program) return true;
    if (!gl::LoadFunctions()) return false;
    pipeline_.program = build_program();
    if (!pipeline_.program) return false;
    constexpr std::array<const char*, UNIFORM_COUNT> names{
        "u_source", "u_palette", "u_source_size", "u_sample_origin", "u_sample_step",
        "u_remainder", "u_divisor", "u_format", "u_color_key", "u_modulation"};
    for (size_t i = 0; i < names.size(); ++i) pipeline_.uniforms[i] = glGetUniformLocation(pipeline_.program, names[i]);

    if (initialize_geometry()) return true;
    teardown();
    return false;
}

bool GlesUiRenderer::initialize_geometry() {
    GLint previous_buffer = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous_buffer);
    glGenBuffers(1, &pipeline_.vertex_buffer);
    glGenFramebuffers(1, &pipeline_.framebuffer);
    if (pipeline_.vertex_buffer) {
        constexpr float triangle[]{-1, -1, 3, -1, -1, 3};
        glBindBuffer(GL_ARRAY_BUFFER, pipeline_.vertex_buffer);
        glBufferData(GL_ARRAY_BUFFER, sizeof(triangle), triangle, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(previous_buffer));
    }
    return glGetError() == GL_NO_ERROR && pipeline_.framebuffer && pipeline_.vertex_buffer;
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
        if (!upload_surface(key, source)) return false;
    }
    for (const auto& [key, palette] : list.Palettes()) {
        const GLuint texture = new_texture(GL_RGBA, 256, 1, palette.data());
        if (!texture) return false;
        resources_.palettes.emplace(key, texture);
    }
    return glGetError() == GL_NO_ERROR;
}

bool GlesUiRenderer::upload_surface(UiKey key, const UiSurface& source) {
    const GLuint texture = new_texture(upload_format(source.format), source.width, source.height,
                                       source.pixels.empty() ? nullptr : source.pixels.data());
    if (!texture) return false;
    const Surface surface{texture, source.width, source.height, source.format};
    resources_.surfaces.emplace(key, surface);
    if (source.format != UiFormat::RenderTarget) return true;
    if (!attach(surface)) return false;
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

uint32_t GlesUiRenderer::snapshot(const Surface& target) {
    auto& scratch = resources_.scratch;
    if (!prepare_snapshot(target)) return 0;
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, target.width, target.height);
    return scratch.texture;
}

bool GlesUiRenderer::prepare_snapshot(const Surface& target) {
    auto& scratch = resources_.scratch;
    if (scratch.texture && scratch.width == target.width && scratch.height == target.height) {
        glBindTexture(GL_TEXTURE_2D, scratch.texture);
        return true;
    }
    if (scratch.texture) glDeleteTextures(1, &scratch.texture);
    scratch = {new_texture(GL_RGBA, target.width, target.height, nullptr),
               target.width, target.height, UiFormat::RenderTarget};
    if (glGetError() == GL_NO_ERROR && scratch.texture) return true;
    if (scratch.texture) glDeleteTextures(1, &scratch.texture);
    scratch = {};
    return false;
}

bool GlesUiRenderer::draw_texture(const UiDraw& command, const UiTexture& operation,
                                  const Surface& target, const ClipRect& area) {
    const auto& source = resources_.surfaces.at(operation.source);
    const GLuint texture = operation.source == command.target ? snapshot(target) : source.texture;
    if (!texture) return false;
    glBindTexture(GL_TEXTURE_2D, texture);

    bind_material(operation, source);
    bind_sampling(command, operation, area);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
}

void GlesUiRenderer::bind_material(const UiTexture& operation, const Surface& source) const {
    const int format = shader_format(source.format);
    if (source.format == UiFormat::Indexed8) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, resources_.palettes.at(*operation.palette));
        glActiveTexture(GL_TEXTURE0);
    }
    glUniform1i(pipeline_.uniforms[FORMAT], format);
    glUniform2f(pipeline_.uniforms[SOURCE_SIZE], float(source.width), float(source.height));
    const auto& modulation = operation.modulation;
    glUniform4f(pipeline_.uniforms[MODULATION], modulation[0], modulation[1], modulation[2], modulation[3]);
    if (const auto& key = operation.colorKey)
        glUniform4f(pipeline_.uniforms[COLOR_KEY], (*key)[0], (*key)[1], (*key)[2], (*key)[3]);
    if (!operation.colorKey) glUniform4f(pipeline_.uniforms[COLOR_KEY], -1, -1, -1, -1);
}

void GlesUiRenderer::bind_sampling(const UiDraw& command, const UiTexture& operation, const ClipRect& area) const {
    const auto& dst = command.destination;
    const auto& crop = operation.crop;
    const auto x = sample_axis(area.left, dst.left, dst.right, crop.left, crop.right);
    const auto y = sample_axis(area.top, dst.top, dst.bottom, crop.top, crop.bottom);
    glUniform4f(pipeline_.uniforms[SAMPLE_ORIGIN], area.left, area.top, float(x.texel), float(y.texel));
    glUniform2f(pipeline_.uniforms[SAMPLE_STEP], float(x.step), float(y.step));
    split_uniform(pipeline_.uniforms[REMAINDER], x.remainder, y.remainder);
    split_uniform(pipeline_.uniforms[DIVISOR], x.divisor, y.divisor);
}

bool GlesUiRenderer::draw(const UiDraw& command) {
    const auto& target = resources_.surfaces.at(command.target);
    const auto area = visible_area(command, target.width, target.height);
    if (area.Empty()) return true;
    if (!attach(target)) return false;
    glViewport(0, 0, target.width, target.height);
    glScissor(area.left, area.top, area.right - area.left, area.bottom - area.top);
    if (const auto* fill = std::get_if<UiFill>(&command.operation)) return draw_fill(*fill);
    return draw_texture(command, std::get<UiTexture>(command.operation), target, area);
}

bool GlesUiRenderer::render(const UiDrawList& list) {
    if (!pipeline_.program) return false;
    clear_resources();
    const gles::GlStateGuard guard(gles::GlStateGuard::Pass::Ui);
    if (!guard.Ready()) return false;
    for (const auto& command : list.Commands()) {
        if (std::holds_alternative<UiUnsupported>(command)) return false;
    }

    const RasterState raster_state;
    glBindFramebuffer(GL_FRAMEBUFFER, pipeline_.framebuffer);
    if (rasterize(list)) return true;
    clear_resources();
    return false;
}

void GlesUiRenderer::bind_pipeline() const {
    glEnable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(pipeline_.program);
    glUniform1i(pipeline_.uniforms[SOURCE], 0);
    glUniform1i(pipeline_.uniforms[PALETTE], 1);
    glBindBuffer(GL_ARRAY_BUFFER, pipeline_.vertex_buffer);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
}

bool GlesUiRenderer::rasterize(const UiDrawList& list) {
    const bool uploaded = upload(list);
    const bool drawn = uploaded && draw_commands(list);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    return glGetError() == GL_NO_ERROR && drawn;
}

bool GlesUiRenderer::draw_commands(const UiDrawList& list) {
    bind_pipeline();
    return std::ranges::all_of(list.Commands(), [this](const auto& command) {
        return draw(std::get<UiDraw>(command));
    });
}

bool GlesUiRenderer::read_rgba(UiKey key, std::span<UiColor> out) const {
    if (!target_texture(key)) return false;
    const auto& surface = resources_.surfaces.at(key);
    if (out.size() < size_t(surface.width) * surface.height) return false;
    const gles::GlStateGuard guard(gles::GlStateGuard::Pass::Ui);
    if (!guard.Ready()) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, pipeline_.framebuffer);
    const bool attached = attach(surface);
    if (attached) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, surface.width, surface.height, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    return glGetError() == GL_NO_ERROR && attached;
}

void GlesUiRenderer::clear_resources() {
    for (const auto& [key, surface] : resources_.surfaces) glDeleteTextures(1, &surface.texture);
    for (const auto& [key, texture] : resources_.palettes) glDeleteTextures(1, &texture);
    resources_.surfaces.clear();
    resources_.palettes.clear();
}

void GlesUiRenderer::teardown() {
    clear_resources();
    if (resources_.scratch.texture) glDeleteTextures(1, &resources_.scratch.texture);
    if (pipeline_.framebuffer) glDeleteFramebuffers(1, &pipeline_.framebuffer);
    if (pipeline_.vertex_buffer) glDeleteBuffers(1, &pipeline_.vertex_buffer);
    if (pipeline_.program) glDeleteProgram(pipeline_.program);
    resources_.scratch = {};
    pipeline_ = {};
}

std::optional<GlesUiRenderer::DisplayTexture> GlesUiRenderer::render_for_display(
        const UiDrawList& list, std::optional<UiKey> output) {
    if (!output || list.Commands().empty()) return std::nullopt;
    const auto it = list.Surfaces().find(*output);
    if (it == list.Surfaces().end()) return std::nullopt;
    const auto& surface = it->second;
    if (surface.format != UiFormat::RenderTarget || surface.width > 1920 || surface.height > 1080)
        return std::nullopt;
    const bool hasOutputDraw = std::ranges::any_of(list.Commands(), [&](const auto& command) {
        const auto* draw = std::get_if<UiDraw>(&command);
        if (!draw || draw->target != *output) return false;
        const auto area = visible_area(*draw, surface.width, surface.height);
        return area.left < area.right && area.top < area.bottom;
    });
    if (!hasOutputDraw || !render(list)) return std::nullopt;
    const auto texture = target_texture(*output);
    if (!texture) return std::nullopt;
    return DisplayTexture{texture, surface.width, surface.height};
}
#else
std::optional<GlesUiRenderer::DisplayTexture> GlesUiRenderer::render_for_display(const UiDrawList&, std::optional<UiKey>) {
    return std::nullopt;
}
bool GlesUiRenderer::initialize() { return false; }
bool GlesUiRenderer::render(const UiDrawList&) { return false; }
bool GlesUiRenderer::read_rgba(UiKey, std::span<UiColor>) const { return false; }
void GlesUiRenderer::teardown() {}
#endif

uint32_t GlesUiRenderer::target_texture(UiKey key) const {
    const auto found = resources_.surfaces.find(key);
    if (found == resources_.surfaces.end() || found->second.format != UiFormat::RenderTarget) return 0;
    return found->second.texture;
}

} // namespace aoe2::renderer
