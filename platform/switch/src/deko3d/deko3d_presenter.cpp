#include "deko3d/deko3d_presenter.h"

#if defined(__SWITCH__)

#include <switch.h>
#include <deko3d.h>

#include <cstdio>
#include <chrono>
#include <cstdarg>
#include <cstring>
#include <vector>

#include "runtime/log_sink.h"

// Diagnostics go through LogSink so they land in the same run log as runtime.ini settings.
static void Say(const char *format, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if (n > 0)
        LogSink::DebugOut(buffer, static_cast<size_t>(n < static_cast<int>(sizeof(buffer)) ? n : sizeof(buffer) - 1));
}

namespace
{
constexpr uint32_t kSlots = 2;
constexpr uint32_t kMaxFrameWidth = 1920;
constexpr uint32_t kMaxFrameHeight = 1080;
constexpr uint32_t kCmdBufBytes = 64 * 1024;
constexpr uint32_t kFrameBytes = kMaxFrameWidth * kMaxFrameHeight * 4;
constexpr uint32_t kCodeBytes = 64 * 1024;
constexpr uint32_t kDescriptorStride = 256;
// deko3d requires memblock sizes to be multiples of DK_MEMBLOCK_ALIGNMENT (0x1000); see deko3d Primer.md (DkMemBlock).
constexpr uint32_t kMemAlign = 0x1000;
constexpr uint32_t AlignMem(uint32_t bytes) { return (bytes + kMemAlign - 1) & ~(kMemAlign - 1); } // per slot: image descriptor at +0, sampler descriptor at +128
constexpr int64_t kFenceTimeoutNs = 2000000000LL;

bool ReadFile(const std::string &path, std::vector<uint8_t> &out)
{
    FILE *file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size <= 0 || size > static_cast<long>(kCodeBytes)) { std::fclose(file); return false; }
    out.resize(static_cast<size_t>(size));
    const bool ok = std::fread(out.data(), 1, out.size(), file) == out.size();
    std::fclose(file);
    return ok;
}

bool Created(const void *handle, const char *what)
{
    if (handle) return true;
    Say("[deko3d] %s creation failed\n", what);
    return false;
}
} // namespace

// Every swapchain slot owns its own staging bytes, texture, image descriptor and fence, so a
// slot is reused only after the GPU finished the commands that read it.
struct Deko3dPresenter::Impl
{
    DkDevice device = nullptr;
    DkQueue queue = nullptr;
    DkSwapchain swapchain = nullptr;
    DkMemBlock imageMem = nullptr;      // swapchain targets
    DkMemBlock textureMem = nullptr;    // per-slot sampled frame textures
    DkMemBlock stagingMem = nullptr;    // per-slot CPU-written frame bytes
    DkMemBlock descriptorMem = nullptr; // per-slot image + sampler descriptors
    DkMemBlock codeMem = nullptr;       // shader binaries
    DkMemBlock cmdMem = nullptr;        // command memory
    DkCmdBuf cmdBuf = nullptr;
    DkImage swapImages[kSlots]{};
    DkImageView swapViews[kSlots]{};
    DkImage textureImages[kSlots]{};
    DkFence fences[kSlots]{};
    bool slotSubmitted[kSlots] = {false, false};
    DkShader vertShader{}, fragShader{};
    DkSampler sampler{};
    DkSamplerDescriptor samplerDesc{};
    uint32_t outputWidth = 0, outputHeight = 0;
    bool hasFrame = false; // a texture holds a complete frame
    uint32_t frameWidth = 0, frameHeight = 0;
    uint64_t presentCount = 0;
    uint64_t presentErrors = 0;
    double presentMsTotal = 0.0;
};

Deko3dPresenter::~Deko3dPresenter() { Shutdown(); }

bool Deko3dPresenter::Initialize(const std::string &vertexShaderPath, const std::string &fragmentShaderPath,
                                 uint32_t outputWidth, uint32_t outputHeight)
{
    Shutdown();
    Say("[deko3d] Initialize begin %ux%u\n", outputWidth, outputHeight);
    if (outputWidth == 0 || outputHeight == 0) return false;
    m_impl = new Impl();
    Impl &d = *m_impl;
    d.outputWidth = outputWidth;
    d.outputHeight = outputHeight;

    DkDeviceMaker deviceMaker;
    dkDeviceMakerDefaults(&deviceMaker);
    d.device = dkDeviceCreate(&deviceMaker);
    Say("[deko3d] init step device reached\n");
    if (!Created(d.device, "device")) { Shutdown(); return false; }

    DkQueueMaker queueMaker;
    dkQueueMakerDefaults(&queueMaker, d.device);
    queueMaker.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio;
    d.queue = dkQueueCreate(&queueMaker);
    Say("[deko3d] init step queue reached\n");
    if (!Created(d.queue, "queue")) { Shutdown(); return false; }

    // Swapchain targets: RGBA8, render + present, one memblock.
    DkImageLayoutMaker layoutMaker;
    dkImageLayoutMakerDefaults(&layoutMaker, d.device);
    layoutMaker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent;
    layoutMaker.format = DkImageFormat_RGBA8_Unorm;
    layoutMaker.type = DkImageType_2D;
    layoutMaker.dimensions[0] = outputWidth;
    layoutMaker.dimensions[1] = outputHeight;
    layoutMaker.dimensions[2] = 1;
    layoutMaker.mipLevels = 1;
    DkImageLayout swapLayout;
    dkImageLayoutInitialize(&swapLayout, &layoutMaker);
    const uint32_t swapSize = static_cast<uint32_t>(dkImageLayoutGetSize(&swapLayout));

    DkMemBlockMaker imageMaker;
    dkMemBlockMakerDefaults(&imageMaker, d.device, AlignMem(swapSize * kSlots));
    imageMaker.flags = DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached;
    d.imageMem = dkMemBlockCreate(&imageMaker);
    Say("[deko3d] init step imageMem reached\n");
    if (!Created(d.imageMem, "swapchain memblock")) { Shutdown(); return false; }
    for (uint32_t i = 0; i < kSlots; ++i)
    {
        dkImageInitialize(&d.swapImages[i], &swapLayout, d.imageMem, i * swapSize);
        Say("[deko3d] init step image reached\n");
        dkImageViewDefaults(&d.swapViews[i], &d.swapImages[i]);
    }
    const DkImage *imagePtrs[kSlots] = {&d.swapImages[0], &d.swapImages[1]};
    DkSwapchainMaker swapMaker;
    dkSwapchainMakerDefaults(&swapMaker, d.device, nwindowGetDefault(), imagePtrs, kSlots);
    d.swapchain = dkSwapchainCreate(&swapMaker);
    Say("[deko3d] init step swapchain reached\n");
    if (!Created(d.swapchain, "swapchain")) { Shutdown(); return false; }

    // Per-slot sampled frame textures, sized for the largest supported playfield.
    DkImageLayoutMaker texMaker;
    dkImageLayoutMakerDefaults(&texMaker, d.device);
    texMaker.flags = 0;
    texMaker.format = DkImageFormat_RGBA8_Unorm;
    texMaker.type = DkImageType_2D;
    texMaker.dimensions[0] = kMaxFrameWidth;
    texMaker.dimensions[1] = kMaxFrameHeight;
    texMaker.dimensions[2] = 1;
    texMaker.mipLevels = 1;
    DkImageLayout texLayout;
    dkImageLayoutInitialize(&texLayout, &texMaker);
    const uint32_t texSize = static_cast<uint32_t>(dkImageLayoutGetSize(&texLayout));
    DkMemBlockMaker texMemMaker;
    dkMemBlockMakerDefaults(&texMemMaker, d.device, AlignMem(texSize * kSlots));
    texMemMaker.flags = DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached;
    d.textureMem = dkMemBlockCreate(&texMemMaker);
    Say("[deko3d] init step textureMem reached\n");
    if (!Created(d.textureMem, "texture memblock")) { Shutdown(); return false; }
    for (uint32_t i = 0; i < kSlots; ++i)
        dkImageInitialize(&d.textureImages[i], &texLayout, d.textureMem, i * texSize);
        Say("[deko3d] init step image reached\n");

    // Per-slot staging (CPU uncached, GPU cached) for the frame bytes copied into each texture.
    DkMemBlockMaker stagingMaker;
    dkMemBlockMakerDefaults(&stagingMaker, d.device, AlignMem(kFrameBytes * kSlots));
    stagingMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.stagingMem = dkMemBlockCreate(&stagingMaker);
    Say("[deko3d] init step stagingMem reached\n");
    if (!Created(d.stagingMem, "staging memblock")) { Shutdown(); return false; }

    // Per-slot descriptors: image at +0, sampler at +128 of each slot's block.
    DkMemBlockMaker descMaker;
    dkMemBlockMakerDefaults(&descMaker, d.device, AlignMem(kDescriptorStride * kSlots));
    descMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    Say("[deko3d] desc: before dkMemBlockCreate size=%u\n", AlignMem(kDescriptorStride * kSlots));
    d.descriptorMem = dkMemBlockCreate(&descMaker);
    Say("[deko3d] desc: after dkMemBlockCreate mem=%p\n", static_cast<void *>(d.descriptorMem));
    if (!Created(d.descriptorMem, "descriptor memblock")) { Shutdown(); return false; }
    Say("[deko3d] desc: before sampler defaults\n");
    dkSamplerDefaults(&d.sampler);
    d.sampler.minFilter = DkFilter_Linear;
    d.sampler.magFilter = DkFilter_Linear;
    d.sampler.wrapMode[0] = d.sampler.wrapMode[1] = DkWrapMode_ClampToEdge;
    Say("[deko3d] desc: before sampler descriptor init\n");
    dkSamplerDescriptorInitialize(&d.samplerDesc, &d.sampler);
    Say("[deko3d] desc: after sampler descriptor init\n");
    uint8_t *descBase = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(d.descriptorMem));
    Say("[deko3d] desc: cpuAddr=%p\n", static_cast<void *>(descBase));
    if (descBase == nullptr) { Say("[deko3d] desc: null cpu address, aborting\n"); Shutdown(); return false; }
    for (uint32_t i = 0; i < kSlots; ++i)
    {
        Say("[deko3d] desc: slot %u view\n", i);
        DkImageView texView;
        dkImageViewDefaults(&texView, &d.textureImages[i]);
        DkImageDescriptor imageDesc;
        Say("[deko3d] desc: slot %u image descriptor init\n", i);
        dkImageDescriptorInitialize(&imageDesc, &texView, false, false);
        Say("[deko3d] desc: slot %u image descriptor done\n", i);
        std::memcpy(descBase + i * kDescriptorStride, &imageDesc, sizeof(imageDesc));
        std::memcpy(descBase + i * kDescriptorStride + 128, &d.samplerDesc, sizeof(d.samplerDesc));
        Say("[deko3d] desc: slot %u copied\n", i);
    }
    Say("[deko3d] desc: all slots done\n");

    // Each .dksh is loaded whole (control + code sections) with control == nullptr, so
    // dkShaderInitialize reads the DKSH header in place (third_party/deko3d/source/dk_shader.cpp).
    // Offsets must be multiples of DK_SHADER_CODE_ALIGNMENT (0x100); the fragment stage is aligned.
    std::vector<uint8_t> vertCode, fragCode;
    if (!ReadFile(vertexShaderPath, vertCode) || !ReadFile(fragmentShaderPath, fragCode))
    {
        Say("[deko3d] cannot read shaders '%s' / '%s'\n",
                     vertexShaderPath.c_str(), fragmentShaderPath.c_str());
        Shutdown();
        return false;
    }
    const uint32_t vertOffset = 0;
    const uint32_t fragOffset = (static_cast<uint32_t>(vertCode.size()) + 255u) & ~255u;
    if (fragOffset + fragCode.size() > kCodeBytes)
    {
        Shutdown();
        return false;
    }
    DkMemBlockMaker codeMaker;
    dkMemBlockMakerDefaults(&codeMaker, d.device, kCodeBytes);
    codeMaker.flags = DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.codeMem = dkMemBlockCreate(&codeMaker);
    Say("[deko3d] init step codeMem reached\n");
    if (!Created(d.codeMem, "code memblock")) { Shutdown(); return false; }
    uint8_t *codeBase = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(d.codeMem));
    std::memcpy(codeBase + vertOffset, vertCode.data(), vertCode.size());
    std::memcpy(codeBase + fragOffset, fragCode.data(), fragCode.size());
    DkShaderMaker vertMaker;
    dkShaderMakerDefaults(&vertMaker, d.codeMem, vertOffset);
    dkShaderInitialize(&d.vertShader, &vertMaker);
    Say("[deko3d] init step vertShader reached\n");
    DkShaderMaker fragMaker;
    dkShaderMakerDefaults(&fragMaker, d.codeMem, fragOffset);
    dkShaderInitialize(&d.fragShader, &fragMaker);
    Say("[deko3d] init step fragShader reached\n");
    if (!dkShaderIsValid(&d.vertShader) || !dkShaderIsValid(&d.fragShader))
    {
        Say("[deko3d] shader validation failed\n");
        Shutdown();
        return false;
    }

    DkCmdBufMaker cmdMaker;
    dkCmdBufMakerDefaults(&cmdMaker, d.device);
    d.cmdBuf = dkCmdBufCreate(&cmdMaker);
    Say("[deko3d] init step cmdBuf reached\n");
    if (!Created(d.cmdBuf, "command buffer")) { Shutdown(); return false; }
    DkMemBlockMaker cmdMemMaker;
    dkMemBlockMakerDefaults(&cmdMemMaker, d.device, kCmdBufBytes);
    cmdMemMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.cmdMem = dkMemBlockCreate(&cmdMemMaker);
    Say("[deko3d] init step cmdMem reached\n");
    if (!Created(d.cmdMem, "command memblock")) { Shutdown(); return false; }

    m_ready = true;
    Say("[deko3d] presenter ready: output %ux%u, per-slot frame textures %ux%u\n",
                outputWidth, outputHeight, kMaxFrameWidth, kMaxFrameHeight);
    return true;
}

bool Deko3dPresenter::Present(const uint8_t *rgba, uint32_t width, uint32_t height)
{
    if (!m_ready || !m_impl) return false;
    Impl &d = *m_impl;
    if (dkQueueIsInErrorState(d.queue))
    {
        Say("[deko3d] queue is in error state\n");
        m_ready = false;
        return false;
    }

    // Null rgba means "no new pixels": leave the currently displayed image untouched and do not
    // acquire a swap slot. Re-drawing a per-slot texture could show a stale frame.
    const bool upload = rgba != nullptr;
    if (!upload) return false;
    if (upload && (width == 0 || height == 0 || width > kMaxFrameWidth || height > kMaxFrameHeight)) return false;

    const auto started = std::chrono::steady_clock::now();
    const int slot = dkQueueAcquireImage(d.queue, d.swapchain);
    if (slot < 0 || static_cast<uint32_t>(slot) >= kSlots) return false;

    // Wait until the GPU finished the previous use of this slot before touching its bytes.
    if (d.slotSubmitted[slot] && dkFenceWait(&d.fences[slot], kFenceTimeoutNs) != DkResult_Success)
    {
        Say("[deko3d] fence wait timed out on slot %d\n", slot);
        m_ready = false;
        return false;
    }

    if (upload)
    {
        const uint32_t bytes = width * height * 4u;
        uint8_t *staging = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(d.stagingMem)) + slot * kFrameBytes;
        std::memcpy(staging, rgba, bytes);
        dkMemBlockFlushCpuCache(d.stagingMem, slot * kFrameBytes, bytes);
        d.frameWidth = width;
        d.frameHeight = height;
    }
    const uint32_t drawWidth = upload ? width : d.frameWidth;
    const uint32_t drawHeight = upload ? height : d.frameHeight;

    dkCmdBufClear(d.cmdBuf);
    dkCmdBufAddMemory(d.cmdBuf, d.cmdMem, 0, kCmdBufBytes);

    if (upload)
    {
        DkCopyBuf src;
        src.addr = dkMemBlockGetGpuAddr(d.stagingMem) + slot * kFrameBytes;
        src.rowLength = 0;
        src.imageHeight = 0;
        DkImageRect rect{0, 0, 0, drawWidth, drawHeight, 1};
        DkImageView texView;
        dkImageViewDefaults(&texView, &d.textureImages[slot]);
        dkCmdBufCopyBufferToImage(d.cmdBuf, &src, &texView, &rect, 0);
        dkCmdBufBarrier(d.cmdBuf, DkBarrier_None, DkInvalidateFlags_Image);
    }

    // Fullscreen quad (triangle strip from gl_VertexID) into the acquired swapchain slot.
    const DkImageView *targets[] = {&d.swapViews[slot]};
    dkCmdBufBindRenderTargets(d.cmdBuf, targets, 1, nullptr);
    DkViewport viewport{0.0f, 0.0f, float(d.outputWidth), float(d.outputHeight), 0.0f, 1.0f};
    dkCmdBufSetViewports(d.cmdBuf, 0, &viewport, 1);
    DkScissor scissor{0, 0, d.outputWidth, d.outputHeight};
    dkCmdBufSetScissors(d.cmdBuf, 0, &scissor, 1);
    const DkShader *shaders[] = {&d.vertShader, &d.fragShader};
    dkCmdBufBindShaders(d.cmdBuf, DkStageFlag_GraphicsMask, shaders, 2);
    const DkGpuAddr descAddr = dkMemBlockGetGpuAddr(d.descriptorMem) + slot * kDescriptorStride;
    dkCmdBufBindImageDescriptorSet(d.cmdBuf, descAddr, 1);
    dkCmdBufBindSamplerDescriptorSet(d.cmdBuf, descAddr + 128, 1);
    dkCmdBufBindTexture(d.cmdBuf, DkStage_Fragment, 0, dkMakeTextureHandle(0, 0));
    dkCmdBufDraw(d.cmdBuf, DkPrimitive_TriangleStrip, 4, 1, 0, 0);

    dkQueueSubmitCommands(d.queue, dkCmdBufFinishList(d.cmdBuf));
    dkQueueSignalFence(d.queue, &d.fences[slot], true);
    dkQueuePresentImage(d.queue, d.swapchain, slot);
    d.slotSubmitted[slot] = true;
    if (upload)
        d.hasFrame = true;
    const bool ok = !dkQueueIsInErrorState(d.queue);
    // Telemetry for the GPU-present acceptance criterion: count, duration (CPU submit side), errors.
    ++d.presentCount;
    d.presentMsTotal += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (!ok) ++d.presentErrors;
    if (d.presentCount % 300 == 0)
        Say("[deko3d] presents=%llu avg_ms=%.2f errors=%llu\n", static_cast<unsigned long long>(d.presentCount),
                    d.presentMsTotal / static_cast<double>(d.presentCount), static_cast<unsigned long long>(d.presentErrors));
    return ok;
}

void Deko3dPresenter::Shutdown()
{
    if (!m_impl) return;
    Impl &d = *m_impl;
    if (d.queue) dkQueueWaitIdle(d.queue);
    if (d.swapchain) dkSwapchainDestroy(d.swapchain);
    if (d.cmdBuf) dkCmdBufDestroy(d.cmdBuf);
    if (d.queue) dkQueueDestroy(d.queue);
    for (DkMemBlock block : {d.cmdMem, d.codeMem, d.descriptorMem, d.stagingMem, d.textureMem, d.imageMem})
        if (block) dkMemBlockDestroy(block);
    if (d.device) dkDeviceDestroy(d.device);
    delete m_impl;
    m_impl = nullptr;
    m_ready = false;
}

#else // !__SWITCH__: host builds link the header only; Initialize reports unavailable.

Deko3dPresenter::~Deko3dPresenter() = default;
bool Deko3dPresenter::Initialize(const std::string &, const std::string &, uint32_t, uint32_t) { return false; }
bool Deko3dPresenter::Present(const uint8_t *, uint32_t, uint32_t) { return false; }
void Deko3dPresenter::Shutdown() {}

#endif
