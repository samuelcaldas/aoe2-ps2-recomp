#include <aoe2/renderer/map_generation_assembler.hpp>

#include <iostream>
#include <memory>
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

constexpr int32_t kW = 16, kH = 8;
constexpr TexelClass O = TexelClass::Opaque, T = TexelClass::Transparent;

// A guest surface with a background pattern, drawn on by the "guest".
struct Surface {
    std::vector<uint8_t> px = std::vector<uint8_t>(kW * kH);
    Surface() { for (size_t i = 0; i < px.size(); ++i) px[i] = uint8_t(100 + i % 7); }
    std::vector<uint8_t> Rect(const ClipRect& r) const {
        std::vector<uint8_t> out;
        for (int32_t y = r.top; y < r.bottom; ++y)
            for (int32_t x = r.left; x < r.right; ++x) out.push_back(px[y * kW + x]);
        return out;
    }
};

ScreenDraw Draw(Surface& s, int32_t x, int32_t y, std::shared_ptr<const IndexedImage> image) {
    ScreenDraw d;
    d.image = image;
    d.command.x = x; d.command.y = y;
    d.command.clip = {0, 0, kW, kH};
    d.rect = {x, y, x + int32_t(image->Width()), y + int32_t(image->Height())};
    d.before = s.Rect(d.rect);
    // The guest draws it (opaque texels only), like RasterizeReference.
    for (uint32_t iy = 0; iy < image->Height(); ++iy)
        for (uint32_t ix = 0; ix < image->Width(); ++ix)
            if (image->ClassAt(ix, iy) == O) s.px[(y + iy) * kW + x + ix] = image->IndexAt(ix, iy);
    return d;
}

void TestReplayMatchesGuestAndDetectsExtraWrites() {
    Surface s;
    auto a = std::make_shared<IndexedImage>(3, 2, std::vector<uint8_t>{1, 2, 3, 4, 5, 6}, std::vector<TexelClass>{O, T, O, O, O, T});
    auto b = std::make_shared<IndexedImage>(2, 2, std::vector<uint8_t>{7, 8, 9, 10}, std::vector<TexelClass>(4, O));
    MapGenerationAssembler assembler;
    assembler.Begin(5);
    CHECK(assembler.Add(Draw(s, 2, 1, a)));
    CHECK(assembler.Add(Draw(s, 3, 2, b)));  // overlaps a: initial must come from a's before
    ScreenDraw empty;
    CHECK(!assembler.Add(empty));
    const auto sealed = assembler.Seal([&](int32_t x, int32_t y) { return s.px[y * kW + x]; });
    CHECK(sealed && sealed->draws == 2 && sealed->generation == 5);
    CHECK(sealed->bounds.left == 2 && sealed->bounds.top == 1 && sealed->bounds.right == 5 && sealed->bounds.bottom == 4);
    std::vector<uint8_t> replay(sealed->list.Width() * sealed->list.Height(), 0);
    RasterizeReference(sealed->list, replay);
    const GenerationDiff clean = CompareWithGuest(*sealed, replay);
    CHECK(clean.compared > 0 && clean.mismatched == 0);

    // A write the draws do not explain (e.g. a GS fill) shows up as a mismatch.
    SealedGeneration tampered = *sealed;
    tampered.guest[0] ^= 0xFF;
    CHECK(CompareWithGuest(tampered, replay).mismatched == 1);
    CHECK(!assembler.Seal([](int32_t, int32_t) { return uint8_t(0); }));  // drained
}

}  // namespace

int main() {
    TestReplayMatchesGuestAndDetectsExtraWrites();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "map_generation_assembler: all tests passed\n";
    return 0;
}
