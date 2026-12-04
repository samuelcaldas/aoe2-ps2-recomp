#pragma once

#include <aoe2/renderer/ui_draw_list.hpp>

#include <span>

namespace aoe2::renderer {

// Call on the presentation thread with its GLES context current, including destruction.
class GlesUiRenderer {
public:
    GlesUiRenderer() = default;
    GlesUiRenderer(const GlesUiRenderer&) = delete;
    GlesUiRenderer& operator=(const GlesUiRenderer&) = delete;
    ~GlesUiRenderer();

    bool initialize();
    // Starts with transparent targets. Unsupported commands or GL failure invalidate the pass.
    bool render(const UiDrawList& list);
    // Borrowed RGBA texture until the next render or teardown. List row 0 is GL row 0.
    uint32_t target_texture(UiKey key) const;
    // Diagnostic readback in list row order.
    bool read_rgba(UiKey key, std::span<UiColor> out) const;
    void teardown();

private:
    struct Surface {
        uint32_t texture;
        uint32_t width, height;
        UiFormat format;
    };

    enum Uniform { kSource, kPalette, kSourceSize, kSampleOrigin, kSampleStep, kRemainder, kDivisor, kFormat,
                   kColorKey, kModulation, kUniformCount };

    bool upload(const UiDrawList& list);
    bool attach(const Surface& surface) const;
    bool draw(const UiDraw& command);
    bool draw_texture(const UiDraw& command, const UiTexture& operation, const Surface& target,
                      const ClipRect& area);
    uint32_t snapshot(const Surface& target);
    void clear_resources();

    uint32_t program_ = 0;
    uint32_t framebuffer_ = 0;
    uint32_t vertex_buffer_ = 0;
    uint32_t scratch_ = 0;
    uint32_t scratch_width_ = 0, scratch_height_ = 0;
    int32_t uniforms_[kUniformCount]{};
    std::unordered_map<UiKey, Surface> surfaces_;
    std::unordered_map<UiKey, uint32_t> palettes_;
};

} // namespace aoe2::renderer
