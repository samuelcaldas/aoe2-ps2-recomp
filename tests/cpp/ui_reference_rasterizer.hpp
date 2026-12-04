#pragma once

#include <aoe2/renderer/ui_draw_list.hpp>

namespace aoe2::renderer::test {

using UiPixels = std::unordered_map<UiKey, std::vector<UiColor>>;
std::optional<UiPixels> RasterizeUi(const UiDrawList& list);

} // namespace aoe2::renderer::test
