#include <iostream>

#if defined(AOE2_HAS_GLES)
#include <aoe2/renderer/gles_context.hpp>
#include <aoe2/renderer/gles_map_composer.hpp>
#include <aoe2/renderer/gles_ui_renderer.hpp>

#include "ui_reference_rasterizer.hpp"

#include <GLES3/gl3.h>

#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>

using namespace aoe2::renderer;

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

UiDrawList composition() {
    UiDrawList list;
    check(list.RegisterSurface(1, {64, 48, UiFormat::RenderTarget, {}}), "main target");
    check(list.RegisterSurface(2, {9, 7, UiFormat::RenderTarget, {}}), "intermediate target");
    check(list.RegisterSurface(3, {3, 2, UiFormat::Indexed8, {0, 1, 255, 2, 3, 1}}), "indexed source");
    check(list.RegisterSurface(4, {3, 1, UiFormat::Rgb5551, {0x1f, 0x80, 0xe0, 0x03, 0x00, 0xfc}}),
          "5551 source");
    check(list.RegisterSurface(5, {1, 1, UiFormat::Rgba8, {233, 97, 177, 127}}), "RGBA source");
    UiPalette palette{};
    palette[1] = {239, 105, 28, 201};
    palette[2] = {0, 220, 123, 255};
    palette[3] = {254, 236, 127, 206};
    palette[255] = {82, 146, 233, 255};
    check(list.RegisterPalette(10, palette), "first palette");
    palette[1] = {200, 134, 230, 255};
    check(list.RegisterPalette(11, palette), "second palette");

    const ClipRect screen{0, 0, 64, 48};
    const ClipRect intermediate{0, 0, 9, 7};
    check(list.Add({1, screen, screen, UiFill{{19, 30, 48, 255}}}), "background");
    check(list.Add({2, {0, 0, 9, 2}, intermediate, UiFill{{22, 67, 93, 163}}}), "intermediate fill");
    check(list.Add({2, {-2, 1, 9, 7}, {1, 0, 8, 7},
                    UiTexture{3, {0, 0, 3, 2}, 10, UiColor{}, {255, 101, 128, 64}}}), "keyed CLUT draw");
    check(list.Add({2, {2, 2, 9, 7}, intermediate,
                    UiTexture{2, {0, 1, 7, 6}, {}, {}}}), "overlapping copy");
    check(list.Add({1, {4, 3, 60, 35}, {5, 4, 59, 35},
                    UiTexture{2, intermediate, {}, UiColor{}}}), "intermediate composite");
    check(list.Add({1, {6, 35, 29, 43}, screen,
                    UiTexture{4, {0, 0, 3, 1}, {}, UiColor{0, 255, 0, 0}}}), "5551 draw");
    check(list.Add({1, {31, 36, 58, 43}, screen,
                    UiTexture{3, {1, 0, 3, 2}, 11, {}}}), "second CLUT draw");
    check(list.Add({1, {45, 38, 68, 47}, {0, 0, 61, 44},
                    UiTexture{5, {0, 0, 1, 1}, {}, {}, {47, 193, 255, 0}}}), "RGBA draw");
    return list;
}

void compare(GlesUiRenderer& renderer, const UiDrawList& list) {
    const auto expected = test::RasterizeUi(list);
    check(expected.has_value(), "reference rejected draw list");
    check(renderer.render(list), "GPU rejected draw list");
    for (const auto& [key, pixels] : *expected) {
        check(renderer.target_texture(key) != 0, "missing target texture");
        std::vector<UiColor> actual(pixels.size());
        check(renderer.read_rgba(key, actual), "target readback");
        for (size_t i = 0; i < pixels.size(); ++i) {
            if (pixels[i] == actual[i]) continue;
            std::cerr << "Target " << key << ", pixel " << i << '\n';
            throw std::runtime_error("GPU output differs from reference");
        }
    }
}

void test_draw_counts(GlesUiRenderer& renderer) {
    UiDrawList list;
    compare(renderer, list);
    check(!renderer.target_texture(1), "empty list retained a previous target");

    check(list.RegisterSurface(1, {5, 3, UiFormat::RenderTarget, {}}), "draw-count target");
    compare(renderer, list);
    const ClipRect bounds{0, 0, 5, 3};
    check(list.Add({1, bounds, {1, 1, 4, 3}, UiFill{{21, 57, 203, 187}}}), "single clipped fill");
    compare(renderer, list);
}

void test_display_handoff(GlesUiRenderer& renderer, const UiDrawList& multi_target) {
    check(!renderer.render_for_display(multi_target, std::nullopt), "ambiguous display target");
    UiDrawList list;
    check(list.RegisterSurface(7, {3, 2, UiFormat::RenderTarget, {}}), "display target");
    check(!renderer.render_for_display(list, 7), "empty display target");
    const ClipRect bounds{0, 0, 3, 2};
    const UiColor color{25, 61, 187, 255};
    check(list.Add({7, bounds, bounds, UiFill{color}}), "display draw");
    const auto frame = renderer.render_for_display(list, 7);
    check(frame && frame->texture && frame->texture == renderer.target_texture(7) &&
          frame->width == 3 && frame->height == 2, "native display texture");
    std::vector<UiColor> pixels(6);
    check(renderer.read_rgba(7, pixels) && pixels == std::vector<UiColor>(6, color),
          "native display pixels");
    check(list.RegisterSurface(8, {3, 2, UiFormat::RenderTarget, {}}), "undrawn target");
    check(!renderer.render_for_display(list, 8), "undrawn target exposed a display texture");
    list.Add(UiUnsupported{UiIssue::Shape, 0});
    check(!renderer.render_for_display(list, 7) && !renderer.target_texture(7),
          "unsupported producer exposed a display texture");
}

void test_sampling(GlesUiRenderer& renderer) {
    constexpr int width = 2048;
    constexpr int low = std::numeric_limits<int>::min();
    constexpr int high = std::numeric_limits<int>::max();
    std::mt19937 rng(8457);
    UiDrawList list;
    std::vector<uint8_t> pixels(width * 4);
    for (auto& byte : pixels) byte = uint8_t(rng());
    check(list.RegisterSurface(1, {width, 128, UiFormat::RenderTarget, {}}), "sampling target");
    check(list.RegisterSurface(2, {width, 1, UiFormat::Rgba8, std::move(pixels)}), "sampling source");
    const ClipRect bounds{0, 0, width, 128};
    check(list.Add({1, {low + 2002, 0, high, 1}, bounds,
                    UiTexture{2, {0, 0, width, 1}, {}, {}}}), "wide sampling");
    check(list.Add({1, {-8000001, 1, 8002000, 2}, bounds,
                    UiTexture{2, {0, 0, width, 1}, {}, {}}}), "wide half-pixel tie");
    for (int row = 2; row < 128; ++row) {
        const int left = -int(rng() % 4000);
        const int right = 1 + int(rng() % 4096);
        const int crop = int(rng() % 100);
        const int clip = int(rng() % 100);
        check(list.Add({1, {left, row, right, row + 1}, {clip, 0, width - clip, 128},
                        UiTexture{2, {crop, 0, width, 1}, {}, {}}}), "random sampling");
    }
    compare(renderer, list);
}

void test_es3_state(GlesUiRenderer& renderer, const UiDrawList& list) {
    GLuint buffers[3]{}, read_framebuffer = 0, vao = 0;
    glGenBuffers(3, buffers);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, buffers[2]);
    for (GLuint index = 0; index < 2; ++index) {
        glVertexAttribIPointer(index, 2, GL_UNSIGNED_SHORT, 8,
                               index == 0 ? nullptr : reinterpret_cast<void*>(4));
        glEnableVertexAttribArray(index);
    }
    glVertexAttribDivisor(0, 3);
    glGenFramebuffers(1, &read_framebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, buffers[0]);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffers[1]);
    const GLenum parameters[]{GL_PACK_ROW_LENGTH, GL_UNPACK_ROW_LENGTH,
                              GL_PACK_SKIP_ROWS, GL_UNPACK_SKIP_ROWS,
                              GL_PACK_SKIP_PIXELS, GL_UNPACK_SKIP_PIXELS};
    for (const auto parameter : parameters) glPixelStorei(parameter, 83);
    GLuint sampler = 0;
    glGenSamplers(1, &sampler);
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    glBindSampler(0, sampler);
    glBindSampler(1, sampler);
    glEnable(GL_RASTERIZER_DISCARD);

    compare(renderer, list);

    check(glIsEnabled(GL_RASTERIZER_DISCARD), "rasterizer discard state");
    GLint binding = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &binding);
    check(binding == GLint(vao), "vertex array binding");
    for (GLuint index = 0; index < 2; ++index) {
        glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &binding);
        check(binding == GL_TRUE, "integer vertex attribute");
        glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &binding);
        check(binding == GL_TRUE, "vertex attribute enabled");
        glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &binding);
        check(binding == GLint(buffers[2]), "vertex attribute buffer");
    }
    glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &binding);
    check(binding == 3, "vertex attribute divisor");
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &binding);
    check(binding == GLint(buffers[0]), "pack buffer state");
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &binding);
    check(binding == GLint(buffers[1]), "unpack buffer state");
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &binding);
    check(binding == GLint(read_framebuffer), "read framebuffer state");
    for (const auto parameter : parameters) {
        GLint value = 0;
        glGetIntegerv(parameter, &value);
        check(value == 83, "pixel store state");
        glPixelStorei(parameter, 0);
    }
    for (GLuint unit = 0; unit < 2; ++unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        glGetIntegerv(GL_SAMPLER_BINDING, &binding);
        check(binding == GLint(sampler), "sampler binding state");
    }
    glActiveTexture(GL_TEXTURE0);
    glDeleteSamplers(1, &sampler);
    glDisable(GL_RASTERIZER_DISCARD);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(3, buffers);
    glDeleteFramebuffers(1, &read_framebuffer);
    check(glGetError() == GL_NO_ERROR, "restoring ES3 state");
}

void test_legacy_map_bindings() {
    GlesMapComposer composer;
    check(composer.Initialize(), "initialize legacy map composer");
    GLuint textures[4]{};
    glGenTextures(4, textures);
    for (GLuint unit = 0; unit < 4; ++unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, textures[unit]);
    }
    check(composer.Clear(640, 448), "legacy map clear");
    GLint active = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    check(active == GL_TEXTURE3, "legacy active texture state");
    for (GLuint unit = 0; unit < 4; ++unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        GLint binding = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
        check(binding == (unit == 0 ? GLint(textures[0]) : 0), "legacy map texture state");
    }
    glActiveTexture(GL_TEXTURE0);
    glDeleteTextures(4, textures);
}

void test_state(GlesUiRenderer& renderer, const UiDrawList& list) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, texture);
    glViewport(5, 7, 19, 23);
    glEnable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    compare(renderer, list);
    GLint active = 0, binding = 0, viewport[4]{}, mask[4]{};
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_COLOR_WRITEMASK, mask);
    check(active == GL_TEXTURE1 && binding == GLint(texture), "texture state");
    check(viewport[0] == 5 && viewport[1] == 7 && viewport[2] == 19 && viewport[3] == 23, "viewport state");
    check(glIsEnabled(GL_BLEND) && glIsEnabled(GL_CULL_FACE), "enable state");
    check(!mask[0] && mask[1] && !mask[2] && mask[3], "color mask state");
    glDeleteTextures(1, &texture);
}

void write_frame(GlesUiRenderer& renderer, const char* path) {
    std::vector<UiColor> actual(64 * 48);
    check(renderer.read_rgba(1, actual), "evidence readback");
    std::ofstream frame(path, std::ios::binary);
    frame << "P6\n64 48\n255\n";
    for (const auto& pixel : actual) frame.write(reinterpret_cast<const char*>(pixel.data()), 3);
    check(bool(frame), "write evidence frame");
}

} // namespace

int main(int argc, char** argv) {
    const bool request_es2 = argc == 2 && std::string_view(argv[1]) == "--gles2";
    GlesContext context;
    if (!context.Initialize(64, 64, request_es2 ? 2 : 3)) {
        std::cout << "gles_ui_renderer: no GLES context, skipped\n";
        return 77;
    }
    try {
        GlesUiRenderer renderer;
        check(renderer.initialize(), "initialize UI renderer");
        const auto list = composition();
        compare(renderer, list);
        if (argc == 2 && !request_es2) write_frame(renderer, argv[1]);
        const std::string_view version(reinterpret_cast<const char*>(glGetString(GL_VERSION)));
        if (version.starts_with("OpenGL ES 3.")) test_es3_state(renderer, list);
        test_legacy_map_bindings();
        test_state(renderer, list);
        test_draw_counts(renderer);
        test_display_handoff(renderer, list);
        test_sampling(renderer);
        auto unsupported = list;
        unsupported.Add(UiUnsupported{UiIssue::MissingHook, 0});
        check(!renderer.render(unsupported) && !renderer.target_texture(1), "unsupported frame exposed a target");
        compare(renderer, list);
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "gles_ui_renderer: GPU matches reference\n";
    return 0;
}
#else
int main() {
    std::cout << "gles_ui_renderer: built without EGL/GLES support, skipped\n";
    return 77;
}
#endif
