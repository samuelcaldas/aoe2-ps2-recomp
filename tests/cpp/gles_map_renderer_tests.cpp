// GPU parity: GlesMapRenderer must produce exactly the indices of RasterizeReference.
#include <aoe2/renderer/gles_context.hpp>
#include <aoe2/renderer/gles_map_renderer.hpp>

#include <GLES2/gl2.h>

#include <cstdlib>
#include <array>
#include <iostream>
#include <memory>
#include <random>
#include <vector>

using namespace aoe2::renderer;

namespace {

int g_failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::cerr << __FILE__ << ":" << __LINE__                           \
                      << ": CHECK failed: " << #condition << std::endl;        \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

std::shared_ptr<const IndexedImage> RandomImage(std::mt19937& rng) {
    const uint32_t w = 1 + rng() % 40, h = 1 + rng() % 30;
    std::vector<uint8_t> idx(w * h);
    std::vector<TexelClass> cls(w * h);
    for (size_t i = 0; i < idx.size(); ++i) {
        idx[i] = uint8_t(rng());
        cls[i] = TexelClass(rng() % 6);
    }
    return std::make_shared<IndexedImage>(w, h, std::move(idx), std::move(cls));
}

enum Feature : unsigned { kRegions = 1, kShadow = 2, kOutline = 4, kMasked = 8, kPlayer = 16, kAll = 31 };

MapDrawList RandomList(std::mt19937& rng, uint64_t generation, uint32_t width, uint32_t height, unsigned features) {
    MapDrawList list(generation, width, height);
    constexpr uint64_t kImages = 12;
    for (uint64_t key = 0; key < kImages; ++key) list.AddImage(key, RandomImage(rng));
    const int32_t w = int32_t(width), h = int32_t(height);
    for (RegionId id = 1; id <= 3; ++id) {  // region 4 is referenced but never registered
        auto coverage = std::make_shared<std::vector<uint8_t>>(size_t(width) * height);
        const uint32_t density = 2 + rng() % 5;
        for (auto& texel : *coverage) texel = (rng() % density) != 0;
        list.AddRegion(id, coverage);
    }
    for (LutId id = 1; id <= 2; ++id) {  // lut 3 is referenced but never registered
        std::array<uint8_t, 256> table{};
        for (auto& entry : table) entry = uint8_t(rng());
        list.AddLut(id, table);
    }
    for (int i = 0; i < 200; ++i) {
        MapDrawCommand c;
        c.kind = rng() % 10 == 0 ? DrawKind::Fill : DrawKind::Shape;
        c.source = DrawSource(rng() % 2);
        c.image = rng() % (kImages + 1);  // key kImages is missing on purpose
        c.x = int32_t(rng() % (w + 40)) - 20;
        c.y = int32_t(rng() % (h + 40)) - 20;
        c.mirror = rng() % 2;
        c.player_base = (features & kPlayer) ? uint8_t(rng()) : uint8_t(0);
        c.fill_index = uint8_t(rng());
        c.region = (features & kRegions) && rng() % 3 == 0 ? RegionId(1 + rng() % 4) : RegionId(0);
        c.shadow_lut = !(features & kShadow) || rng() % 5 == 0 ? LutId(0) : LutId(1 + rng() % 3);
        c.outline_mask = (features & kOutline) ? uint8_t(rng() % 4) : uint8_t(0);
        c.outline_color[0] = uint8_t(rng());
        c.outline_color[1] = uint8_t(rng());
        c.masked = (features & kMasked) && rng() % 4 == 0;
        for (int row = 0; row < 4; ++row) { c.mask_word[row] = rng(); c.or_word[row] = rng() % 3 ? 0u : uint32_t(rng()); }
        const int32_t left = int32_t(rng() % (w + 10)) - 5, top = int32_t(rng() % (h + 10)) - 5;
        c.clip = {left, top, left + int32_t(rng() % w), top + int32_t(rng() % h)};
        list.Append(c);
    }
    list.Seal();
    return list;
}

void TestRandomListsMatchReference(GlesMapRenderer& renderer, unsigned features) {
    std::mt19937 rng(1234 + features);
    for (uint64_t generation = 0; generation < 20; ++generation) {
        const uint32_t width = 64 + rng() % 200, height = 32 + rng() % 120;
        const MapDrawList list = RandomList(rng, generation, width, height, features);
        std::vector<uint8_t> expected(width * height, 0), actual(width * height, 0xAB);
        RasterizeReference(list, expected);
        // The GPU target starts cleared to index 0 like the reference buffer.
        MapDrawList clear(generation, width, height);
        MapDrawCommand fill;
        fill.kind = DrawKind::Fill;
        fill.clip = {0, 0, int32_t(width), int32_t(height)};
        clear.Append(fill);
        clear.Seal();
        CHECK(renderer.Render(clear));
        CHECK(renderer.Render(list));
        CHECK(renderer.ReadIndices(actual));
        size_t mismatches = 0;
        for (size_t i = 0; i < expected.size(); ++i) mismatches += expected[i] != actual[i];
        if (mismatches) std::cerr << "features " << features << " generation " << generation << ": " << mismatches << " mismatching pixels\n";
        CHECK(mismatches == 0);
    }
}

// The presenter shares the context: Render must leave its viewport, scissor and blend as found.
void TestRestoresCallerState(GlesMapRenderer& renderer) {
    glViewport(3, 4, 50, 60);
    glEnable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    MapDrawList list(1, 16, 16);
    MapDrawCommand fill;
    fill.kind = DrawKind::Fill;
    fill.clip = {0, 0, 16, 16};
    list.Append(fill);
    list.Seal();
    CHECK(renderer.Render(list));
    std::vector<uint8_t> out(16 * 16);
    CHECK(renderer.ReadIndices(out));
    GLint viewport[4]{}, framebuffer = -1;
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
    CHECK(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 50 && viewport[3] == 60);
    CHECK(framebuffer == 0 && glIsEnabled(GL_BLEND) && !glIsEnabled(GL_SCISSOR_TEST));
    glDisable(GL_BLEND);
}

void TestRejectsUnsealed(GlesMapRenderer& renderer) {
    MapDrawList list(1, 8, 8);
    CHECK(!renderer.Render(list));
}

void TestStrictValidatesVisiblePixels(GlesMapRenderer& renderer) {
    MapDrawList list(1, 4, 2);
    MapDrawCommand fill;
    fill.kind = DrawKind::Fill;
    fill.clip = {0, 0, 4, 2};
    fill.fill_index = 7;
    list.Append(fill);
    list.Seal();
    CHECK(renderer.Render(list, true));
    std::array<uint8_t, 12> reference{7, 7, 7, 99, 98, 97, 7, 7, 7, 99, 98, 97};
    CHECK(renderer.MatchesIndices(reference, 3, 6));
    reference[8] = 8;
    CHECK(!renderer.MatchesIndices(reference, 3, 6));
    CHECK(!renderer.MatchesIndices(std::span{reference}.first(11), 3, 6));
    CHECK(!renderer.MatchesIndices(reference, 5, 6));
    CHECK(!renderer.MatchesIndices(reference, 3, 0));
}

void TestStrictRejectsMissingImage(GlesMapRenderer& renderer) {
    MapDrawList list(1, 8, 8);
    MapDrawCommand command;
    command.image = 1;
    command.clip = {0, 0, 8, 8};
    list.Append(command);
    list.Seal();
    CHECK(renderer.Render(list));
    CHECK(!renderer.Render(list, true));
}

}  // namespace

int main() {
    GlesContext context;
    if (!context.Initialize(64, 64)) {
        std::cout << "gles_map_renderer: no GLES context, skipped\n";
        return 77;  // ctest SKIP_RETURN_CODE
    }
    GlesMapRenderer renderer;
    CHECK(renderer.Initialize());
    for (const unsigned features : {0u, unsigned(kPlayer), unsigned(kRegions), unsigned(kShadow), unsigned(kOutline), unsigned(kMasked), unsigned(kAll)})
        TestRandomListsMatchReference(renderer, features);
    TestRestoresCallerState(renderer);
    TestRejectsUnsealed(renderer);
    TestStrictRejectsMissingImage(renderer);
    TestStrictValidatesVisiblePixels(renderer);
    renderer.Teardown();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "gles_map_renderer: GPU matches reference\n";
    return 0;
}
