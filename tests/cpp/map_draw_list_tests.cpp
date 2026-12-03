#include <aoe2/renderer/map_draw_list.hpp>

#include <iostream>
#include <memory>
#include <stdexcept>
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

constexpr uint32_t kW = 8, kH = 4;
constexpr TexelClass T = TexelClass::Transparent, O = TexelClass::Opaque,
                     P = TexelClass::PlayerColor, S = TexelClass::Shadow;
const ClipRect kFull{0, 0, int32_t(kW), int32_t(kH)};

std::shared_ptr<const IndexedImage> Image(uint32_t w, uint32_t h, std::vector<uint8_t> idx,
                                          std::vector<TexelClass> cls) {
    return std::make_shared<IndexedImage>(w, h, std::move(idx), std::move(cls));
}

MapDrawCommand Shape(uint64_t key, int32_t x, int32_t y, DrawSource source = DrawSource::Immediate) {
    MapDrawCommand c;
    c.image = key; c.x = x; c.y = y; c.clip = kFull; c.source = source;
    return c;
}

std::vector<uint8_t> Render(MapDrawList& list, UncoveredDraws* out = nullptr) {
    list.Seal();
    std::vector<uint8_t> target(kW * kH, 0);
    const UncoveredDraws u = RasterizeReference(list, target);
    if (out) *out = u;
    return target;
}

void TestLaterCommandWinsAcrossSources() {
    // An immediate terrain draw, then a flushed sprite over it, then an immediate overlay:
    // the result must follow emission order, not the source kind.
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(2, 1, {10, 10}, {O, O}));
    list.AddImage(2, Image(2, 1, {20, 20}, {O, O}));
    list.AddImage(3, Image(1, 1, {30}, {O}));
    list.Append(Shape(1, 0, 0));
    list.Append(Shape(2, 1, 0, DrawSource::Flush));
    list.Append(Shape(3, 2, 0));
    const auto px = Render(list);
    CHECK(px[0] == 10 && px[1] == 20 && px[2] == 30);
}

void TestTransparentKeepsDestination() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(2, 1, {5, 5}, {O, O}));
    list.AddImage(2, Image(2, 1, {9, 9}, {T, O}));
    list.Append(Shape(1, 0, 0));
    list.Append(Shape(2, 0, 0));
    const auto px = Render(list);
    CHECK(px[0] == 5 && px[1] == 9);
}

void TestMirrorAndPlayerColor() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(3, 1, {1, 2, 3}, {O, O, P}));
    MapDrawCommand c = Shape(1, 0, 1);
    c.mirror = true; c.player_base = 16;
    list.Append(c);
    const auto px = Render(list);
    CHECK(px[kW + 0] == 19 && px[kW + 1] == 2 && px[kW + 2] == 1);
}

void TestClipAndBounds() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(4, 2, std::vector<uint8_t>(8, 7), std::vector<TexelClass>(8, O)));
    MapDrawCommand c = Shape(1, -2, 3);  // partly outside left and bottom
    c.clip = {0, 0, 1, int32_t(kH)};     // only column 0
    list.Append(c);
    const auto px = Render(list);
    CHECK(px[3 * kW + 0] == 7 && px[3 * kW + 1] == 0);
}

void TestFillUsesClip() {
    MapDrawList list(1, kW, kH);
    MapDrawCommand f;
    f.kind = DrawKind::Fill; f.fill_index = 4; f.clip = {1, 1, 3, 2};
    list.Append(f);
    const auto px = Render(list);
    CHECK(px[kW + 1] == 4 && px[kW + 2] == 4 && px[kW + 3] == 0 && px[0] == 0);
}

void TestUncoveredCounters() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(2, 1, {1, 1}, {S, O}));
    list.Append(Shape(1, 0, 0));
    list.Append(Shape(99, 0, 0));  // never registered
    MapDrawCommand off = Shape(1, 0, 0);
    off.clip = {5, 5, 5, 5};
    list.Append(off);
    UncoveredDraws u;
    Render(list, &u);
    CHECK(u.shadow_texels == 1 && u.missing_images == 1 && u.empty_clips == 1);
}

void TestValidation() {
    bool threw = false;
    try { IndexedImage(2, 2, {1}, {O}); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { MapDrawList(1, 0, 4); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(1, 1, {1}, {O}));
    threw = false;
    try { list.AddImage(1, Image(1, 1, {2}, {O})); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    std::vector<uint8_t> target(kW * kH);
    threw = false;
    try { RasterizeReference(list, target); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);  // not sealed
    list.Seal();
    threw = false;
    try { list.Append(Shape(1, 0, 0)); } catch (const std::logic_error&) { threw = true; }
    CHECK(threw);
    std::vector<uint8_t> small(3);
    threw = false;
    try { RasterizeReference(list, small); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}

}  // namespace

int main() {
    TestLaterCommandWinsAcrossSources();
    TestTransparentKeepsDestination();
    TestMirrorAndPlayerColor();
    TestClipAndBounds();
    TestFillUsesClip();
    TestUncoveredCounters();
    TestValidation();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "map_draw_list: all tests passed\n";
    return 0;
}
