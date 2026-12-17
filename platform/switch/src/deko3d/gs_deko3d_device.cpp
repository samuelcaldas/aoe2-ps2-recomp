#include <algorithm>
#include "deko3d/gs_deko3d_device.h"

#include "runtime/log_sink.h"
#include "runtime/runtime_settings.h"

#if defined(__SWITCH__)

#include <switch.h>
#include <deko3d.h>

#include <cstdio>
#include <cstring>
#include <vector>

static void Say(const char *message)
{
    LogSink::DebugOut(message, std::strlen(message));
}

namespace
{
constexpr uint32_t kRtWidth = 640;   // GS guest-logical playfield
constexpr uint32_t kRtHeight = 448;
constexpr uint32_t kCodeBytes = 64 * 1024;
// deko3d memblock sizes must be multiples of DK_MEMBLOCK_ALIGNMENT (0x1000).
constexpr uint32_t kMemAlign = 0x1000;
constexpr uint32_t AlignMem(uint32_t bytes) { return (bytes + kMemAlign - 1) & ~(kMemAlign - 1); }
constexpr uint32_t kCmdBytes = 256 * 1024;
constexpr uint32_t kVertexBytes = 1024 * 1024;
constexpr uint32_t kVertexStride = 12; // float x, float y, uint8 rgba[4]
constexpr uint32_t kMaxVerticesPerFrame = kVertexBytes / kVertexStride;

struct GsVertexGpu
{
    float x;
    float y;
    uint8_t rgba[4];
};

bool ReadWhole(const std::string &path, std::vector<uint8_t> &out)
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
} // namespace

struct Deko3dGsDevice::Impl
{
    DkDevice device = nullptr;
    DkQueue queue = nullptr;
    DkImage rtImage{};
    DkImageView rtView{};
    DkMemBlock rtMem = nullptr;
    DkMemBlock codeMem = nullptr;
    DkMemBlock vertexMem = nullptr;
    DkMemBlock cmdMem = nullptr;
    DkCmdBuf cmdBuf = nullptr;
    DkShader vertShader{}, fragShader{};
    bool recording = false;
    uint32_t vertexCursor = 0; // vertices used this frame
    uint64_t gpuDraws = 0;
    uint64_t gpuSubmits = 0;
    uint64_t droppedCapacity = 0;
    uint64_t skippedTextured = 0;
    uint64_t skippedOtherPrim = 0;
    uint64_t spriteDraws = 0;
    uint64_t triangleDraws = 0;
    uint64_t batchCalls = 0;           // every DrawBatch call, before any filtering
    uint64_t endFrameCalls = 0;        // every EndFrame call (one per guest present)
    uint64_t rtNonZeroBytes = 0;       // last readback: nonzero bytes in the render target
    uint64_t rtNonZeroMax = 0;         // max nonzero bytes seen over all readbacks
    uint64_t rtFramesWithPixels = 0;   // readbacks (one per EndFrame) that had any nonzero byte
    bool showRt = false;               // PS2X_GS_DEKO3D_SHOW_RT=1: read the RT back for diagnostics
    DkMemBlock readbackMem = nullptr;  // CpuUncached|GpuCached copy target
    bool frameReady = false;           // readbackMem holds a frame not yet consumed
};

Deko3dGsDevice::Deko3dGsDevice(std::string vertexShaderPath, std::string fragmentShaderPath)
    : m_vertexShaderPath(std::move(vertexShaderPath)), m_fragmentShaderPath(std::move(fragmentShaderPath))
{
    m_impl = new Impl();
    Impl &d = *m_impl;

    DkDeviceMaker deviceMaker;
    dkDeviceMakerDefaults(&deviceMaker);
    d.device = dkDeviceCreate(&deviceMaker);
    Say("[deko3d-gs] init step device reached\n");
    DkQueueMaker queueMaker;
    Say("[deko3d-gs] device ctor begin\n");
    if (!d.device) return;
    dkQueueMakerDefaults(&queueMaker, d.device);
    queueMaker.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio;
    d.queue = dkQueueCreate(&queueMaker);
    Say("[deko3d-gs] init step queue reached\n");

    DkImageLayoutMaker layoutMaker;
    dkImageLayoutMakerDefaults(&layoutMaker, d.device);
    // Usage2DEngine is not required by the flags=0 RT->buffer copy (checked in dk_image.cpp); kept for later 2D blits.
    layoutMaker.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
    layoutMaker.format = DkImageFormat_RGBA8_Unorm;
    layoutMaker.type = DkImageType_2D;
    layoutMaker.dimensions[0] = kRtWidth;
    layoutMaker.dimensions[1] = kRtHeight;
    layoutMaker.dimensions[2] = 1;
    layoutMaker.mipLevels = 1;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &layoutMaker);
    DkMemBlockMaker rtMaker;
    dkMemBlockMakerDefaults(&rtMaker, d.device, AlignMem(static_cast<uint32_t>(dkImageLayoutGetSize(&layout))));
    rtMaker.flags = DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached;
    d.rtMem = dkMemBlockCreate(&rtMaker);
    Say("[deko3d-gs] init step rtMem reached\n");
    if (d.rtMem)
    {
        dkImageInitialize(&d.rtImage, &layout, d.rtMem, 0);
        dkImageViewDefaults(&d.rtView, &d.rtImage);
    }

    std::vector<uint8_t> vert, frag;
    if (!ReadWhole(m_vertexShaderPath, vert) || !ReadWhole(m_fragmentShaderPath, frag))
    {
        const std::string msg = "[deko3d-gs] cannot read GS shaders\n";
        LogSink::DebugOut(msg.c_str(), msg.size());
        return;
    }
    const uint32_t fragOffset = (static_cast<uint32_t>(vert.size()) + 255u) & ~255u;
    if (fragOffset + frag.size() > kCodeBytes) return;
    DkMemBlockMaker codeMaker;
    dkMemBlockMakerDefaults(&codeMaker, d.device, kCodeBytes);
    codeMaker.flags = DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.codeMem = dkMemBlockCreate(&codeMaker);
    Say("[deko3d-gs] init step codeMem reached\n");
    if (!d.codeMem) return;
    auto *code = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(d.codeMem));
    std::memcpy(code, vert.data(), vert.size());
    std::memcpy(code + fragOffset, frag.data(), frag.size());
    DkShaderMaker vertMaker;
    dkShaderMakerDefaults(&vertMaker, d.codeMem, 0);
    dkShaderInitialize(&d.vertShader, &vertMaker);
    Say("[deko3d-gs] init step vertShader reached\n");
    DkShaderMaker fragMaker;
    dkShaderMakerDefaults(&fragMaker, d.codeMem, fragOffset);
    dkShaderInitialize(&d.fragShader, &fragMaker);
    Say("[deko3d-gs] init step fragShader reached\n");

    DkMemBlockMaker vertexMaker;
    dkMemBlockMakerDefaults(&vertexMaker, d.device, kVertexBytes);
    vertexMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.vertexMem = dkMemBlockCreate(&vertexMaker);
    Say("[deko3d-gs] init step vertexMem reached\n");

    DkCmdBufMaker cmdMaker;
    dkCmdBufMakerDefaults(&cmdMaker, d.device);
    d.cmdBuf = dkCmdBufCreate(&cmdMaker);
    Say("[deko3d-gs] init step cmdBuf reached\n");
    DkMemBlockMaker cmdMemMaker;
    dkMemBlockMakerDefaults(&cmdMemMaker, d.device, kCmdBytes);
    cmdMemMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    d.cmdMem = dkMemBlockCreate(&cmdMemMaker);
    Say("[deko3d-gs] init step cmdMem reached\n");

    // RuntimeSettings: environment first, then runtime.ini (see runtime/runtime_settings.h).
    const auto showRt = RuntimeSettings::Get("PS2X_GS_DEKO3D_SHOW_RT");
    d.showRt = showRt && *showRt == "1";
    if (d.showRt)
    {
        DkMemBlockMaker readbackMaker;
        dkMemBlockMakerDefaults(&readbackMaker, d.device, AlignMem(kRtWidth * kRtHeight * 4u));
        readbackMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
        d.readbackMem = dkMemBlockCreate(&readbackMaker);
    }
}

Deko3dGsDevice::~Deko3dGsDevice()
{
    if (!m_impl) return;
    Impl &d = *m_impl;
    if (d.queue) dkQueueWaitIdle(d.queue);
    if (d.cmdBuf) dkCmdBufDestroy(d.cmdBuf);
    if (d.readbackMem) dkMemBlockDestroy(d.readbackMem);
    if (d.cmdMem) dkMemBlockDestroy(d.cmdMem);
    if (d.vertexMem) dkMemBlockDestroy(d.vertexMem);
    if (d.codeMem) dkMemBlockDestroy(d.codeMem);
    if (d.rtMem) dkMemBlockDestroy(d.rtMem);
    if (d.queue) dkQueueDestroy(d.queue);
    if (d.device) dkDeviceDestroy(d.device);
    delete m_impl;
}

bool Deko3dGsDevice::IsReady() const
{
    const Impl &d = *m_impl;
    return d.device && d.queue && d.rtMem && d.codeMem && d.vertexMem && d.cmdBuf && d.cmdMem &&
           dkShaderIsValid(&d.vertShader) && dkShaderIsValid(&d.fragShader);
}

// Starts a command list with the render target cleared, and the fixed pipeline state.
static void BeginFrame(DkCmdBuf cmd, DkMemBlock cmdMem, const DkImageView &rtView, const DkShader &vs,
                       const DkShader &fs, bool sentinelClear)
{
    dkCmdBufClear(cmd);
    dkCmdBufAddMemory(cmd, cmdMem, 0, kCmdBytes);
    const DkImageView *targets[] = {&rtView};
    dkCmdBufBindRenderTargets(cmd, targets, 1, nullptr);
    DkViewport viewport{0.0f, 0.0f, float(kRtWidth), float(kRtHeight), 0.0f, 1.0f};
    dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    DkScissor scissor{0, 0, kRtWidth, kRtHeight};
    dkCmdBufSetScissors(cmd, 0, &scissor, 1);
    // Diagnostics (SHOW_RT=1): a known sentinel colour proves whether the RT->buffer copy returns the clear.
    const float clearSentinel[4] = {0x12 / 255.0f, 0x34 / 255.0f, 0x56 / 255.0f, 1.0f};
    const float clearBlack[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const float *clear = sentinelClear ? clearSentinel : clearBlack;
    dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, clear);
    const DkShader *shaders[] = {&vs, &fs};
    dkCmdBufBindShaders(cmd, DkStageFlag_Vertex | DkStageFlag_Fragment, shaders, 2);
    DkVtxAttribState attribs[2]{};
    attribs[0].bufferId = 0;
    attribs[0].offset = 0;
    attribs[0].size = DkVtxAttribSize_2x32;
    attribs[0].type = DkVtxAttribType_Float;
    attribs[1].bufferId = 0;
    attribs[1].offset = 8;
    attribs[1].size = DkVtxAttribSize_4x8;
    attribs[1].type = DkVtxAttribType_Unorm;
    dkCmdBufBindVtxAttribState(cmd, attribs, 2);
    DkVtxBufferState buffer{kVertexStride, 0};
    dkCmdBufBindVtxBufferState(cmd, &buffer, 1);
}

// Converts one GS vertex to guest-logical pixels (XYOFFSET removed, as the frontend does).
static GsVertexGpu ToGpuVertex(const GSVertex &v, const GSContext &ctx)
{
    const float ox = static_cast<float>(ctx.xyoffset.ofx >> 4);
    const float oy = static_cast<float>(ctx.xyoffset.ofy >> 4);
    return GsVertexGpu{v.x - ox, v.y - oy, {v.r, v.g, v.b, v.a}};
}

// Sprites arrive as two corners; expanded into two triangles with the second corner's colour.
static void ExpandSprite(const GSPrimitiveBatch &batch, const GSContext &ctx, GsVertexGpu *out)
{
    const GsVertexGpu a = ToGpuVertex(batch.vertices[0], ctx);
    const GsVertexGpu b = ToGpuVertex(batch.vertices[1], ctx);
    const GsVertexGpu corners[6] = {
        {a.x, a.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
        {b.x, a.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
        {a.x, b.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
        {b.x, a.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
        {b.x, b.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
        {a.x, b.y, {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]}},
    };
    std::memcpy(out, corners, sizeof(corners));
}

void Deko3dGsDevice::DrawBatch(const GSPrimitiveBatch &batch)
{
    if (!m_impl) return;
    ++m_impl->batchCalls;
    if (!IsReady()) return;
    Impl &d = *m_impl;
    const GSPrimType type = batch.state.prim.type;
    if (batch.state.prim.tme) { ++d.skippedTextured; return; }      // B2: textured draws stay on the CPU shadow
    const bool isSprite = type == GS_PRIM_SPRITE && batch.vertexCount == 2u;
    const bool isTriangle = type == GS_PRIM_TRIANGLE && batch.vertexCount == 3u;
    if (!isSprite && !isTriangle) { ++d.skippedOtherPrim; return; }
    const uint32_t count = isSprite ? 6u : 3u;
    if (d.vertexCursor + count > kMaxVerticesPerFrame) { ++d.droppedCapacity; return; }
    if (!d.recording)
    {
        BeginFrame(d.cmdBuf, d.cmdMem, d.rtView, d.vertShader, d.fragShader, d.showRt);
        d.recording = true;
    }
    auto *verts = static_cast<GsVertexGpu *>(dkMemBlockGetCpuAddr(d.vertexMem)) + d.vertexCursor;
    if (isSprite)
    {
        ExpandSprite(batch, batch.state.context, verts);
        ++d.spriteDraws;
    }
    else
    {
        for (uint32_t i = 0; i < 3; ++i)
            verts[i] = ToGpuVertex(batch.vertices[i], batch.state.context);
        ++d.triangleDraws;
    }
    dkMemBlockFlushCpuCache(d.vertexMem, d.vertexCursor * kVertexStride, count * kVertexStride);
    static bool loggedFirstVertex = false;
    if (!loggedFirstVertex)
    {
        loggedFirstVertex = true;
        char msg[320];
        const int n = std::snprintf(msg, sizeof(msg),
            "[deko3d-gs] one-shot first draw: type=%u tme=%d count=%u ofx=%u ofy=%u raw0=(%.1f,%.1f) raw1=(%.1f,%.1f) gpu0=(%.1f,%.1f) gpu1=(%.1f,%.1f) rgba0=%u,%u,%u,%u\n",
            static_cast<unsigned>(type), batch.state.prim.tme ? 1 : 0, count,
            static_cast<unsigned>(batch.state.context.xyoffset.ofx), static_cast<unsigned>(batch.state.context.xyoffset.ofy),
            batch.vertices[0].x, batch.vertices[0].y, batch.vertices[1].x, batch.vertices[1].y,
            verts[0].x, verts[0].y, verts[1].x, verts[1].y,
            batch.vertices[0].r, batch.vertices[0].g, batch.vertices[0].b, batch.vertices[0].a);
        if (n > 0) LogSink::DebugOut(msg, static_cast<size_t>(n));
    }
    dkCmdBufBindVtxBuffer(d.cmdBuf, 0, dkMemBlockGetGpuAddr(d.vertexMem) + d.vertexCursor * kVertexStride,
                          count * kVertexStride);
    dkCmdBufDraw(d.cmdBuf, DkPrimitive_Triangles, count, 1, 0, 0);
    d.vertexCursor += count;
    ++d.gpuDraws;
}

// B1: textured and CLUT state is not rasterised on the GPU yet; those draws stay on the CPU shadow.
void Deko3dGsDevice::LoadClut(const GSTex0Reg &, const GSTexClutReg &) {}
void Deko3dGsDevice::UploadImage(const GSTransferCommand &, const uint8_t *, uint32_t) {}

void Deko3dGsDevice::EndFrame(const GSPresentationRequest &)
{
    if (!m_impl) return;
    Impl &d = *m_impl;
    ++d.endFrameCalls;
    if (IsReady())
    {
        static bool proven = false;
        if (d.showRt && !proven)
        {
            proven = true;
            auto proveReadbackOnce = [&d]() {
        BeginFrame(d.cmdBuf, d.cmdMem, d.rtView, d.vertShader, d.fragShader, true);
        DkCopyBuf dst{};
        dst.addr = dkMemBlockGetGpuAddr(d.readbackMem);
        DkImageRect rect{0, 0, 0, kRtWidth, kRtHeight, 1};
        dkCmdBufCopyImageToBuffer(d.cmdBuf, &d.rtView, &rect, &dst, 0);
        dkCmdBufBarrier(d.cmdBuf, DkBarrier_None, DkInvalidateFlags_L2Cache);
        DkFence fence{};
        dkCmdBufSignalFence(d.cmdBuf, &fence, true);
        dkQueueSubmitCommands(d.queue, dkCmdBufFinishList(d.cmdBuf));
        const bool errorBefore = dkQueueIsInErrorState(d.queue);
        const DkResult waited = dkFenceWait(&fence, 5000000000LL);
        dkQueueWaitIdle(d.queue);
        const DkResult statusAfterIdle = dkFenceWait(&fence, 0);
        const bool errorAfter = dkQueueIsInErrorState(d.queue);
        const auto *px = static_cast<const uint8_t *>(dkMemBlockGetCpuAddr(d.readbackMem));
        char msg[400];
        const int n = std::snprintf(msg, sizeof(msg),
            "[deko3d-gs] PROOF sentinel wait=%d afterIdle=%d queueErr before=%d after=%d px0=%u,%u,%u,%u px1=%u,%u,%u,%u expected=18,52,86,255\n",
            static_cast<int>(waited), static_cast<int>(statusAfterIdle), errorBefore ? 1 : 0, errorAfter ? 1 : 0,
            px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7]);
        if (n > 0) LogSink::DebugOut(msg, static_cast<size_t>(n));
        d.recording = false;
        };
            proveReadbackOnce();
        }
        if (d.recording)
        {
            dkQueueSubmitCommands(d.queue, dkCmdBufFinishList(d.cmdBuf));
            dkQueueWaitIdle(d.queue); // vertex ring is reused only after the GPU consumed it (B1 simplicity)
            d.recording = false;
            d.vertexCursor = 0;
            ++d.gpuSubmits;
        }
        if (d.showRt && d.readbackMem)
        {
            // Diagnostics: copy the render target to CPU-visible memory and count nonzero bytes.
            DkCopyBuf dst{};
            dst.addr = dkMemBlockGetGpuAddr(d.readbackMem);
            dst.rowLength = 0;
            dst.imageHeight = 0;
            DkImageRect rect{0, 0, 0, kRtWidth, kRtHeight, 1};
            dkCmdBufClear(d.cmdBuf);
            dkCmdBufAddMemory(d.cmdBuf, d.cmdMem, 0, kCmdBytes);
            dkCmdBufCopyImageToBuffer(d.cmdBuf, &d.rtView, &rect, &dst, 0);
            // Diagnostics only: L2 invalidate after the copy so CPU reads see the copy engine output.
            dkCmdBufBarrier(d.cmdBuf, DkBarrier_None, DkInvalidateFlags_L2Cache);
            dkQueueSubmitCommands(d.queue, dkCmdBufFinishList(d.cmdBuf));
            dkQueueWaitIdle(d.queue);
            const auto *px = static_cast<const uint8_t *>(dkMemBlockGetCpuAddr(d.readbackMem));
            uint64_t nonZero = 0;
            for (uint32_t i = 0; i < kRtWidth * kRtHeight * 4u; ++i)
                nonZero += px[i] != 0u;
            d.rtNonZeroBytes = nonZero;
            static bool loggedReadback = false;
            if (!loggedReadback && nonZero == 0u)
            {
                loggedReadback = true;
                char msg[200];
                const int n = std::snprintf(msg, sizeof(msg),
                    "[deko3d-gs] one-shot readback zero: rt px0=%u,%u,%u,%u px1=%u,%u,%u,%u readbackBytes=%u\n",
                    px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7], kRtWidth * kRtHeight * 4u);
                if (n > 0) LogSink::DebugOut(msg, static_cast<size_t>(n));
            }
            d.rtNonZeroMax = std::max(d.rtNonZeroMax, nonZero);
            d.rtFramesWithPixels += nonZero != 0u ? 1u : 0u;
            d.frameReady = true;
        }
    }
    if (d.endFrameCalls % 300 == 0)
    {
        char msg[320];
        const int n = std::snprintf(msg, sizeof(msg),
                                    "[deko3d-gs] endframes=%llu batches=%llu submits=%llu draws=%llu sprites=%llu tris=%llu skipped_tex=%llu skipped_prim=%llu dropped_capacity=%llu rt_nonzero_bytes=%llu rt_nonzero_max=%llu rt_frames_with_pixels=%llu\n",
                                    static_cast<unsigned long long>(d.endFrameCalls),
                                    static_cast<unsigned long long>(d.batchCalls),
                                    static_cast<unsigned long long>(d.gpuSubmits),
                                    static_cast<unsigned long long>(d.gpuDraws),
                                    static_cast<unsigned long long>(d.spriteDraws),
                                    static_cast<unsigned long long>(d.triangleDraws),
                                    static_cast<unsigned long long>(d.skippedTextured),
                                    static_cast<unsigned long long>(d.skippedOtherPrim),
                                    static_cast<unsigned long long>(d.droppedCapacity),
                                    static_cast<unsigned long long>(d.rtNonZeroBytes),
                                    static_cast<unsigned long long>(d.rtNonZeroMax),
                                    static_cast<unsigned long long>(d.rtFramesWithPixels));
        if (n > 0) LogSink::DebugOut(msg, static_cast<size_t>(n));
    }
}

bool Deko3dGsDevice::LatestFrame(std::vector<uint8_t> &out, uint32_t &width, uint32_t &height)
{
    if (!IsReady() || !m_impl->frameReady) return false;
    Impl &d = *m_impl;
    const auto *src = static_cast<const uint8_t *>(dkMemBlockGetCpuAddr(d.readbackMem));
    out.assign(src, src + static_cast<size_t>(kRtWidth) * kRtHeight * 4u);
    width = kRtWidth;
    height = kRtHeight;
    d.frameReady = false;
    return true;
}

uint64_t Deko3dGsDevice::GpuDraws() const { return m_impl->gpuDraws; }
uint64_t Deko3dGsDevice::GpuSubmits() const { return m_impl->gpuSubmits; }

#else // host builds: the device is never created on the host; keeps the header compilable.

struct Deko3dGsDevice::Impl {};
Deko3dGsDevice::Deko3dGsDevice(std::string vertexShaderPath, std::string fragmentShaderPath)
    : m_vertexShaderPath(std::move(vertexShaderPath)), m_fragmentShaderPath(std::move(fragmentShaderPath)) {}
Deko3dGsDevice::~Deko3dGsDevice() = default;
bool Deko3dGsDevice::IsReady() const { return false; }
void Deko3dGsDevice::DrawBatch(const GSPrimitiveBatch &) {}
void Deko3dGsDevice::LoadClut(const GSTex0Reg &, const GSTexClutReg &) {}
void Deko3dGsDevice::UploadImage(const GSTransferCommand &, const uint8_t *, uint32_t) {}
void Deko3dGsDevice::EndFrame(const GSPresentationRequest &) {}
bool Deko3dGsDevice::LatestFrame(std::vector<uint8_t> &, uint32_t &, uint32_t &) { return false; }
uint64_t Deko3dGsDevice::GpuDraws() const { return 0; }
uint64_t Deko3dGsDevice::GpuSubmits() const { return 0; }

#endif
