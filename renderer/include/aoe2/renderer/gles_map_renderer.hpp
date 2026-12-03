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
    /// Returns false for an unsealed list or GL failure.
    bool Render(const MapDrawList& list);
    /// Copies the target's indices (row-major, row 0 = list row 0) into out.
    bool ReadIndices(std::span<uint8_t> out) const;
    uint32_t TargetTexture() const noexcept { return target_texture_; }
    void Teardown();

private:
    bool EnsureTarget(uint32_t width, uint32_t height);
    void DrawShape(const MapDrawCommand& command, const MapDrawList& list);

    ShapeTextureCache cache_;
    uint32_t program_ = 0;
    uint32_t framebuffer_ = 0;
    uint32_t target_texture_ = 0;
    uint32_t vertex_buffer_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    int32_t size_location_ = -1;
    int32_t player_location_ = -1;
    int32_t texture_location_ = -1;
};

}  // namespace aoe2::renderer
