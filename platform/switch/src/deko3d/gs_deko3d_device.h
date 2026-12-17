#pragma once

#include "runtime/gs/gs_gpu_device.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// deko3d implementation of GsGpuDevice (B1: untextured primitives into a GPU render target).
// Textured draws and presentation stay on the CPU path until B2/C; PresentFrame returns false.
class Deko3dGsDevice final : public GsGpuDevice
{
public:
    Deko3dGsDevice(std::string vertexShaderPath, std::string fragmentShaderPath);
    ~Deko3dGsDevice() override;

    bool IsReady() const;
    const char *Name() const override { return "deko3d"; }
    void DrawBatch(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;
    void UploadImage(const GSTransferCommand &command, const uint8_t *data, uint32_t sizeBytes) override;
    void EndFrame(const GSPresentationRequest &request) override;
    bool LatestFrame(std::vector<uint8_t> &out, uint32_t &width, uint32_t &height) override;

    uint64_t GpuDraws() const;
    uint64_t GpuSubmits() const;

private:
    struct Impl;
    Impl *m_impl = nullptr;
    std::string m_vertexShaderPath;
    std::string m_fragmentShaderPath;
};
