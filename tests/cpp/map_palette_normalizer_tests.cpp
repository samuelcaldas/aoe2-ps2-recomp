#include <aoe2/game_hooks/map_palette_normalizer.hpp>

#include <cstdlib>
#include <iostream>

namespace {
void Check(bool cond, const char* msg) {
    if (!cond) { std::cerr << "FAIL: " << msg << '\n'; std::exit(1); }
}
using Palette = std::array<uint8_t, 1024>;
}  // namespace

int main() {
    using aoe2::game_hooks::map_view::NormalizeMapPalette;
    Palette last{}, palette{};
    bool has_last = false;

    NormalizeMapPalette(palette, last, has_last);
    Check(!has_last && palette == Palette{}, "all-zero with no history stays zero");

    palette = {};
    palette[0] = 10; palette[3] = 255;  // opaque entry 0
    palette[4 * 7 + 1] = 5;             // entry 7 colour, alpha 0
    NormalizeMapPalette(palette, last, has_last);
    Check(has_last && last == palette, "usable palette becomes the last palette");
    Check(palette[4 * 7 + 3] == 0, "palette with some alpha is left untouched");

    Palette remembered = palette;
    palette = {};
    NormalizeMapPalette(palette, last, has_last);
    Check(palette == remembered, "all-zero palette reuses the last palette");

    palette = {};
    palette[4 * 2 + 0] = 1;  // colour but no alpha anywhere
    NormalizeMapPalette(palette, last, has_last);
    Check(palette[4 * 2 + 3] == 0x80, "no-alpha palette gets half alpha on coloured entries");
    Check(palette[3] == 0, "black entries stay transparent");
    Check(last == palette, "normalised palette stored as last");
    std::cout << "ok\n";
    return 0;
}
