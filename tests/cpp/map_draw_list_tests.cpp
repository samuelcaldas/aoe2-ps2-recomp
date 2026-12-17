#include <aoe2/renderer/map_draw_list.hpp>

#include <array>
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

constexpr TexelClass L0 = TexelClass::Outline0, L1 = TexelClass::Outline1;

// Guest dst = src | P (not add): bits that overlap the player word do not carry.
void TestPlayerColorIsOr() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(2, 1, {0x05, 0x10}, {P, P}));
    MapDrawCommand c = Shape(1, 0, 0);
    c.player_base = 0x04;
    list.Append(c);
    const auto out = Render(list);
    CHECK(out[0] == 0x05 && out[1] == 0x14);  // 0x05|0x04 == 0x05, an add would give 0x09
}

void TestShadowRemapsDestination() {
    MapDrawList list(1, kW, kH);
    MapDrawCommand fill;
    fill.kind = DrawKind::Fill; fill.fill_index = 7; fill.clip = kFull;
    list.Append(fill);
    std::array<uint8_t, 256> lut{};
    for (size_t i = 0; i < 256; ++i) lut[i] = uint8_t(i + 100);
    list.AddLut(3, lut);
    list.AddImage(1, Image(3, 1, {0, 9, 0}, {S, O, S}));
    MapDrawCommand c = Shape(1, 2, 1);
    c.shadow_lut = 3;
    list.Append(c);
    UncoveredDraws u;
    const auto out = Render(list, &u);
    CHECK(out[1 * kW + 2] == 107 && out[1 * kW + 3] == 9 && out[1 * kW + 4] == 107);
    CHECK(out[1 * kW + 5] == 7 && u.shadow_texels == 0);
    MapDrawList no_lut(2, kW, kH);
    no_lut.AddImage(1, Image(1, 1, {0}, {S}));
    no_lut.Append(Shape(1, 0, 0));
    no_lut.Seal();
    std::vector<uint8_t> target(kW * kH, 5);
    CHECK(RasterizeReference(no_lut, target).shadow_texels == 1 && target[0] == 5);
}

void TestOutlineColourAndEnableMask() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(4, 1, {0, 0, 0, 0}, {L0, L1, O, L0}));
    MapDrawCommand c = Shape(1, 0, 0);
    c.outline_color[0] = 21; c.outline_color[1] = 22;
    c.outline_mask = 1;  // only colour 0 enabled
    list.Append(c);
    auto out = Render(list);
    CHECK(out[0] == 21 && out[1] == 0 && out[3] == 21);
    MapDrawList both(2, kW, kH);
    both.AddImage(1, Image(2, 1, {0, 0}, {L0, L1}));
    c.outline_mask = 3;
    both.Append(c);
    out = Render(both);
    CHECK(out[0] == 21 && out[1] == 22);
    MapDrawList off(3, kW, kH);
    off.AddImage(1, Image(1, 1, {0}, {L0}));
    c.outline_mask = 0;
    off.Append(c);
    CHECK(Render(off)[0] == 0);
}

void TestRegionMaskLimitsWrites() {
    MapDrawList list(1, kW, kH);
    auto coverage = std::make_shared<std::vector<uint8_t>>(kW * kH, 0);
    for (uint32_t x = 2; x < 5; ++x) (*coverage)[1 * kW + x] = 1;  // row 1, columns 2..4
    list.AddRegion(9, coverage);
    list.AddImage(1, Image(8, 4, std::vector<uint8_t>(32, 6), std::vector<TexelClass>(32, O)));
    MapDrawCommand c = Shape(1, 0, 0);
    c.region = 9;
    list.Append(c);
    MapDrawCommand fill;
    fill.kind = DrawKind::Fill; fill.fill_index = 3; fill.clip = kFull; fill.region = 9;
    list.Append(fill);
    const auto out = Render(list);
    uint32_t written = 0;
    for (uint32_t i = 0; i < out.size(); ++i) written += out[i] != 0;
    CHECK(written == 3 && out[1 * kW + 2] == 3 && out[1 * kW + 4] == 3 && out[1 * kW + 5] == 0);
    MapDrawList missing(2, kW, kH);
    missing.AddImage(1, Image(1, 1, {1}, {O}));
    MapDrawCommand bad = Shape(1, 0, 0);
    bad.region = 77;
    missing.Append(bad);
    UncoveredDraws u;
    Render(missing, &u);
    CHECK(u.missing_regions == 1);
    bool threw = false;
    try { list.AddRegion(9, coverage); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}

// Guest pass B: v = (v & M[y&3]) | O[y&3] with the byte chosen by x&3.
void TestMaskedPass() {
    MapDrawList list(1, kW, kH);
    list.AddImage(1, Image(4, 2, std::vector<uint8_t>(8, 0xF3), std::vector<TexelClass>(8, O)));
    MapDrawCommand c = Shape(1, 0, 0);
    c.masked = true;
    c.mask_word[0] = 0xFFFFFFFFu;  // even row passes through
    c.mask_word[1] = 0x00FF00FFu;  // odd row: x&3 in {0,2} cleared of high bits? bytes 0xFF,0x00,0xFF,0x00
    c.or_word[1] = 0x28000000u;    // byte 3 forced to 0x28
    list.Append(c);
    const auto out = Render(list);
    CHECK(out[0] == 0xF3 && out[3] == 0xF3);
    CHECK(out[kW + 0] == 0xF3 && out[kW + 1] == 0x00 && out[kW + 2] == 0xF3 && out[kW + 3] == 0x28);
}

int main() {
    TestLaterCommandWinsAcrossSources();
    TestTransparentKeepsDestination();
    TestMirrorAndPlayerColor();
    TestClipAndBounds();
    TestFillUsesClip();
    TestUncoveredCounters();
    TestValidation();
    TestPlayerColorIsOr();
    TestShadowRemapsDestination();
    TestOutlineColourAndEnableMask();
    TestRegionMaskLimitsWrites();
    TestMaskedPass();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "map_draw_list: all tests passed\n";
    return 0;
}
