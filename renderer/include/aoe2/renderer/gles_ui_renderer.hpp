#pragma once

#include <aoe2/renderer/ui_draw_list.hpp>

#include <optional>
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

    struct DisplayTexture {
        uint32_t texture, width, height;
    };
    // Present only a supported list with an unambiguous, drawn output.
    std::optional<DisplayTexture> render_for_display(const UiDrawList& list, std::optional<UiKey> output);
    // Borrowed RGBA texture until the next render or teardown. List row 0 is GL row 0.
    uint32_t target_texture(UiKey key) const;
    // Diagnostic readback in list row order.
    bool read_rgba(UiKey key, std::span<UiColor> out) const;
    void teardown();
    // Drop object names after the owning GL context has been destroyed.
    void context_destroyed();

private:
    struct Surface {
        uint32_t texture;
        uint32_t width, height;
        UiFormat format;
    };

    bool upload(const UiDrawList& list);
    bool upload_surface(UiKey key, const UiSurface& source);
    bool attach(const Surface& surface) const;
    bool draw(const UiDraw& command);
    bool draw_texture(const UiDraw& command, const UiTexture& operation, const Surface& target,
                      const ClipRect& area);
    uint32_t snapshot(const Surface& target);
    bool prepare_snapshot(const Surface& target);
    void clear_resources();

    enum Uniform { SOURCE, PALETTE, SOURCE_SIZE, SAMPLE_ORIGIN, SAMPLE_STEP, REMAINDER, DIVISOR, FORMAT,
                   COLOR_KEY, MODULATION, UNIFORM_COUNT };

    bool initialize_geometry();
    void bind_pipeline() const;
    bool draw_commands(const UiDrawList& list);
    bool rasterize(const UiDrawList& list);
    void bind_sampling(const UiDraw& command, const UiTexture& operation, const ClipRect& area) const;
    void bind_material(const UiTexture& operation, const Surface& source) const;

    struct Pipeline {
        uint32_t program = 0;
        uint32_t framebuffer = 0;
        uint32_t vertex_buffer = 0;
        int32_t uniforms[UNIFORM_COUNT]{};
    };

    struct Resources {
        Surface scratch{};
        std::unordered_map<UiKey, Surface> surfaces;
        std::unordered_map<UiKey, uint32_t> palettes;
    };

    Pipeline pipeline_;
    Resources resources_;
};

} // namespace aoe2::renderer
