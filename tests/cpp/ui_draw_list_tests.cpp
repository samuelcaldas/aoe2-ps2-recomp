#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

#include "ui_reference_rasterizer.hpp"

using namespace aoe2::renderer;

int main() {
    UiDrawList list;
    const ClipRect row{0, 0, 5, 1};
    const UiColor red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
    assert(list.RegisterSurface(1, {5, 1, UiFormat::RenderTarget, {}}));
    assert(list.RegisterSurface(2, {2, 1, UiFormat::Indexed8, {0, 1}}));
    assert(list.RegisterSurface(3, {1, 1, UiFormat::Rgb5551, {0, 0xfc}}));
    assert(list.RegisterSurface(4, {1, 1, UiFormat::Rgba8, {0, 255, 0, 255}}));
    assert(!list.RegisterSurface(4, {1, 1, UiFormat::Rgba8, {0, 0, 0, 0}}));
    assert(!list.RegisterSurface(5, {1, 1, UiFormat::Rgba8, {0}}));
    const UiTexture indexed{2, {0, 0, 2, 1}, 6, red};
    assert(!list.Add({1, row, row, indexed}));
    UiPalette palette{};
    palette[0] = red;
    palette[1] = green;
    assert(list.RegisterPalette(6, palette));
    assert(!list.RegisterPalette(6, {}));
    assert(list.Add({1, row, row, UiFill{blue}}));
    assert(list.Add({1, {-1, 0, 3, 1}, {0, 0, 2, 1}, indexed}));
    assert(list.Add({1, {3, 0, 4, 1}, row, UiTexture{3, {0, 0, 1, 1}}}));
    assert(list.Add({1, {4, 0, 5, 1}, row, UiTexture{4, {0, 0, 1, 1}}}));
    assert(test::RasterizeUi(list)->at(1) == (std::vector{blue, green, blue, blue, green}));
    assert(list.Add({1, {0, 0, 4, 1}, row, UiTexture{1, {1, 0, 5, 1}}}));
    assert(test::RasterizeUi(list)->at(1) == (std::vector{green, blue, blue, green, green}));
    list.Add(UiUnsupported{UiIssue::Shape, 0x25e640});
    assert(!test::RasterizeUi(list));
}
