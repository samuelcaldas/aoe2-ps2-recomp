#pragma once
// GPU final composition of a native map frame: resolves the GPU map renderer's index
// target through the guest palette into the map rectangle, then blends the CPU-painted
// HUD bands over it. The result is an RGBA texture the presenter draws directly, so no
// 8 MB CPU frame is built. Call on the presentation thread with the GL context current.

#include <aoe2/renderer/map_view_compositor.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace aoe2::renderer {

struct MapComposeInput {
    uint32_t index_texture = 0;   // GlesMapRenderer::TargetTexture(): R = palette index
    uint32_t index_width = 0;     // target extent in texels
    uint32_t index_height = 0;
    const MapPalette* palette = nullptr;
    int32_t map_x = 0, map_y = 0;                // map rectangle in output pixels
    uint32_t map_width = 0, map_height = 0;
    uint32_t output_width = 0, output_height = 0;
    std::span<const uint8_t> hud_rgba;           // output-sized RGBA, transparent outside the bands
    std::span<const RowRange> hud_rows;          // rows of hud_rgba that changed this frame
};

class GlesMapComposer {
public:
    GlesMapComposer() = default;
    GlesMapComposer(const GlesMapComposer&) = delete;
    GlesMapComposer& operator=(const GlesMapComposer&) = delete;
    ~GlesMapComposer();

    bool Initialize();
    /// Renders into the output texture; false on invalid input or GL failure.
    bool Compose(const MapComposeInput& input);
    bool Clear(uint32_t width, uint32_t height);
    uint32_t OutputTexture() const noexcept { return output_texture_; }
    void Teardown();

private:
    bool EnsureTargets(uint32_t width, uint32_t height);
    void DrawQuad(float x0, float y0, float x1, float y1, float u1, float v1);

    uint32_t program_ = 0;
    uint32_t framebuffer_ = 0;
    uint32_t output_texture_ = 0;
    uint32_t hud_texture_ = 0;
    uint32_t palette_texture_ = 0;
    uint32_t vertex_buffer_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    int32_t uniforms_[4] = {};
};

}  // namespace aoe2::renderer
