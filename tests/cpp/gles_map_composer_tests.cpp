#include <aoe2/renderer/gles_context.hpp>
#include <aoe2/renderer/gles_map_composer.hpp>
#include <aoe2/renderer/gles_map_renderer.hpp>

#include <GLES2/gl2.h>

#include <iostream>
#include <vector>

using namespace aoe2::renderer;

namespace {
int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #condition << std::endl; ++g_failures; } } while (0)

// Index target: left half index 3, right half index 4; map at (10,20) in a 640x448 output.
// Palette 3 = opaque red, 4 = half-alpha (64 -> 128/255) blue; HUD pixel at (0,0) opaque green.
void TestResolveAndBlend() {
    GlesMapRenderer renderer;
    CHECK(renderer.Initialize());
    MapDrawList list(1, 64, 32);
    for (int half = 0; half < 2; ++half) {
        MapDrawCommand fill;
        fill.kind = DrawKind::Fill;
        fill.fill_index = uint8_t(3 + half);
        fill.clip = {half * 32, 0, half * 32 + 32, 32};
        list.Append(fill);
    }
    list.Seal();
    CHECK(renderer.Render(list));

    MapPalette palette{};
    palette[3] = {255, 0, 0, 128};
    palette[4] = {0, 0, 255, 64};
    std::vector<uint8_t> hud(size_t(640) * 448 * 4, 0);
    hud[0] = 0; hud[1] = 255; hud[2] = 0; hud[3] = 255;
    const RowRange rows[] = {{0, 1}};

    GlesMapComposer composer;
    CHECK(composer.Initialize());
    MapComposeInput in;
    in.index_texture = renderer.TargetTexture();
    in.index_width = 64; in.index_height = 32;
    in.palette = &palette;
    in.map_x = 10; in.map_y = 20; in.map_width = 64; in.map_height = 32;
    in.output_width = 640; in.output_height = 448;
    in.hud_rgba = hud;
    in.hud_rows = rows;
    CHECK(composer.Compose(in));

    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, composer.OutputTexture(), 0);
    std::vector<uint8_t> out(size_t(640) * 448 * 4);
    glReadPixels(0, 0, 640, 448, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    const auto at = [&](int x, int y) { return &out[(size_t(y) * 640 + x) * 4]; };
    CHECK(at(0, 0)[1] == 255 && at(0, 0)[0] == 0);                      // HUD over black
    CHECK(at(10, 20)[0] == 255 && at(10, 20)[1] == 0 && at(10, 20)[2] == 0);  // opaque red
    const uint8_t* half = at(10 + 40, 20 + 5);                          // 128/255 blue over black
    CHECK(half[2] >= 126 && half[2] <= 130 && half[0] == 0);
    CHECK(at(300, 300)[0] == 0 && at(300, 300)[3] == 255);              // outside the map: black
    // An unchanged HUD still draws from the existing texture.
    in.hud_rows = {};
    CHECK(composer.Compose(in));
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    CHECK(at(0, 0)[1] == 255);

    // The map-only path must clear the previous HUD and preserve the indexed map.
    in.hud_rgba = {};
    CHECK(composer.Compose(in));
    glReadPixels(0, 0, 640, 448, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    CHECK(at(0, 0)[0] == 0 && at(0, 0)[1] == 0 && at(0, 0)[3] == 255);
    CHECK(at(10, 20)[0] == 255 && at(10, 20)[1] == 0);

    CHECK(composer.Clear(640, 448));
    glReadPixels(0, 0, 640, 448, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    CHECK(at(10, 20)[0] == 0 && at(10, 20)[1] == 0 && at(10, 20)[2] == 0 && at(10, 20)[3] == 255);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &framebuffer);
    composer.Teardown();
    renderer.Teardown();
}
}  // namespace

int main() {
    GlesContext context;
    if (!context.Initialize(64, 64)) {
        std::cout << "gles_map_composer: no GLES context, skipped\n";
        return 77;
    }
    TestResolveAndBlend();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "gles_map_composer: ok\n";
    return 0;
}
