#pragma once

#include <cstdint>
#include <string>

// Presents a host RGBA frame (CPU GS shadow output) through deko3d.
// Opt-in path for PS2X_GS_BACKEND=deko3d; the GLES presenter is not used in that run,
// because one nwindow cannot be owned by EGL and a deko3d swapchain at the same time.
// Raster is still CPU: this only moves presentation to deko3d.
class Deko3dPresenter
{
public:
    Deko3dPresenter() = default;
    ~Deko3dPresenter();
    Deko3dPresenter(const Deko3dPresenter &) = delete;
    Deko3dPresenter &operator=(const Deko3dPresenter &) = delete;

    // vertexShaderPath / fragmentShaderPath: one uam-compiled .dksh per stage (uam compiles a single
    // stage per call): present_vert.dksh and present_frag.dksh from platform/switch/shaders/.
    bool Initialize(const std::string &vertexShaderPath, const std::string &fragmentShaderPath,
                    uint32_t outputWidth, uint32_t outputHeight);
    // rgba: tightly packed width*height*4 bytes. Returns false on invalid input or device error.
    bool Present(const uint8_t *rgba, uint32_t width, uint32_t height);
    void Shutdown();
    bool IsReady() const { return m_ready; }

private:
    bool m_ready = false;
    struct Impl;
    Impl *m_impl = nullptr;
};
