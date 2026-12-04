#pragma once
// GPU rasterization of a sealed MapDrawList into an indexed render target (GLES 2.0
// subset). The target's red channel holds palette indices so the result can be diffed
// byte-for-byte against RasterizeReference and the guest's software surface.
// Requires a current GLES context (GlesContext) on the calling thread.

#include <aoe2/renderer/map_draw_list.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace aoe2::renderer {

/// Uploads decoded shape frames as LUMINANCE_ALPHA textures (L = index, A = TexelClass)
/// and keeps them while the image is alive; expired images release their texture.
class ShapeTextureCache {
public:
    ShapeTextureCache() = default;
    ShapeTextureCache(const ShapeTextureCache&) = delete;
    ShapeTextureCache& operator=(const ShapeTextureCache&) = delete;
    ~ShapeTextureCache();

    /// Returns the texture for image, uploading it on first use; 0 on failure.
    uint32_t Acquire(const std::shared_ptr<const IndexedImage>& image);
    /// Deletes textures whose images have been released.
    void Collect();
    void Clear();
    size_t Size() const noexcept { return entries_.size(); }

private:
    struct Entry {
        std::weak_ptr<const IndexedImage> image;
        uint32_t texture = 0;
    };
    std::unordered_map<const IndexedImage*, Entry> entries_;
};

class GlesMapRenderer {
public:
    GlesMapRenderer() = default;
    GlesMapRenderer(const GlesMapRenderer&) = delete;
    GlesMapRenderer& operator=(const GlesMapRenderer&) = delete;
    ~GlesMapRenderer();

    /// Compiles the indexed shader; false if the context lacks support.
    bool Initialize();
    /// Rasterizes list in emission order into the indexed target (resized as needed).
    /// Returns false for an unsealed list, GL failure, or missing draw resources in strict mode.
    bool Render(const MapDrawList& list, bool strict = false);
    /// Copies the target's indices (row-major, row 0 = list row 0) into out.
    bool ReadIndices(std::span<uint8_t> out) const;
    /// Compares visible pixels, ignoring padding at the end of each reference row.
    bool MatchesIndices(std::span<const uint8_t> reference, uint32_t visible_width, uint32_t pitch) const;
    uint32_t TargetTexture() const noexcept { return target_texture_; }
    uint32_t TargetWidth() const noexcept { return width_; }
    uint32_t TargetHeight() const noexcept { return height_; }
    void Teardown();
    /// Experimental (AOE2_MAP_GPU_CLEAR): clear the target to index 0 at the start of every Render.
    /// A fresh or resized target is always cleared regardless.
    void SetClearEachRender(bool enabled) noexcept { clear_each_render_ = enabled; }

private:
    // Indices into uniforms_, in kUniformNames order (gles_map_renderer.cpp).
    enum Uniform : size_t {
        kSize, kTex, kDst, kLut, kRegion, kPlayer, kUseRegion, kHasLut, kOutlineMask, kOutlineColor, kMasked,
        kFillMode, kFillIndex, kKeep0, kKeep1, kKeep2, kKeep3, kForce0, kForce1, kForce2, kForce3, kUniformCount
    };
    struct RegionTexture {
        uint32_t texture = 0;
        std::weak_ptr<const std::vector<uint8_t>> source;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    bool EnsureTarget(uint32_t width, uint32_t height);
    void ClearTarget();
    bool DrawShape(const MapDrawCommand& command, const MapDrawList& list, bool strict);
    void DrawFill(const MapDrawCommand& command);
    void DrawQuad(float x0, float y0, float x1, float y1, bool mirror);
    void SetCommandUniforms(const MapDrawCommand& command, bool has_lut);
    void SnapshotDestination(const ClipRect& area);
    bool BindLut(LutId id);
    void BindRegion(RegionId id);
    void UploadResources(const MapDrawList& list);
    static uint32_t NewTexture(uint32_t format, int32_t width, int32_t height, const void* data);

    ShapeTextureCache cache_;
    uint32_t program_ = 0;
    uint32_t framebuffer_ = 0;
    uint32_t target_texture_ = 0;
    uint32_t vertex_buffer_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t scratch_texture_ = 0;
    bool clear_each_render_ = false;
    int32_t uniforms_[kUniformCount] = {};
    std::unordered_map<LutId, uint32_t> lut_textures_;
    std::unordered_map<RegionId, RegionTexture> region_textures_;
};

}  // namespace aoe2::renderer
