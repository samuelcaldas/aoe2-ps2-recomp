#include <aoe2/renderer/gles_map_renderer.hpp>

#include <vector>

#if defined(__SWITCH__) || defined(AOE2_HAS_GLES)
#include <GLES2/gl2.h>

#include "gles_functions.hpp"
#define AOE2_MAP_GL 1
#endif

namespace aoe2::renderer {

ShapeTextureCache::~ShapeTextureCache() { Clear(); }

#if defined(AOE2_MAP_GL)
namespace {

GLuint Upload(const IndexedImage& image) {
    std::vector<uint8_t> texels(size_t(image.Width()) * image.Height() * 2);
    for (uint32_t y = 0; y < image.Height(); ++y) {
        for (uint32_t x = 0; x < image.Width(); ++x) {
            const size_t at = (size_t(y) * image.Width() + x) * 2;
            texels[at] = image.IndexAt(x, y);
            texels[at + 1] = uint8_t(image.ClassAt(x, y));
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (!texture) return 0;
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, GLsizei(image.Width()), GLsizei(image.Height()), 0,
                 GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    if (glGetError() == GL_NO_ERROR) return texture;
    glDeleteTextures(1, &texture);
    return 0;
}

}  // namespace

uint32_t ShapeTextureCache::Acquire(const std::shared_ptr<const IndexedImage>& image) {
    if (!image) return 0;
    const auto found = entries_.find(image.get());
    if (found != entries_.end() && !found->second.image.expired()) return found->second.texture;
    if (found != entries_.end()) {  // address reused by a new image: drop the stale texture
        glDeleteTextures(1, &found->second.texture);
        entries_.erase(found);
    }
    const GLuint texture = Upload(*image);
    if (texture) entries_.emplace(image.get(), Entry{image, texture});
    return texture;
}

void ShapeTextureCache::Collect() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!it->second.image.expired()) { ++it; continue; }
        glDeleteTextures(1, &it->second.texture);
        it = entries_.erase(it);
    }
}

void ShapeTextureCache::Clear() {
    for (auto& [key, entry] : entries_) glDeleteTextures(1, &entry.texture);
    entries_.clear();
}
#else
uint32_t ShapeTextureCache::Acquire(const std::shared_ptr<const IndexedImage>&) { return 0; }
void ShapeTextureCache::Collect() {}
void ShapeTextureCache::Clear() { entries_.clear(); }
#endif

}  // namespace aoe2::renderer
