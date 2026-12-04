// Skips the guest's GS upload of the 8 bpp map arena surface while the GPU map path is
// presenting frames (AOE2_MAP_GPU=1 and AOE2_MAP_GPU_SKIP_GS=1). The wrapper is only
// installed when both settings are "1"; otherwise behavior is untouched.
//
// Seam: kt_gpu image upload 0x21DF50 (ABI: a0 handle, a1 VRAM destination, a2 PSM,
// t0 source pointer, t3 width, stack height). The arena surface is the upload whose source
// equals D_004E3074[0]. The CLUT upload (same function, format 0) is left alone: the HUD
// and menus share the palette area.
#include <aoe2/game_hooks/map_gpu_capture.hpp>

#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/runtime_settings.h"

#include <cstring>
#include <iostream>
#include <stdexcept>

namespace aoe2::game_hooks::map_gpu {
namespace {

constexpr uint32_t kUpload = 0x0021DF50, kRowPointers = 0x004E3074, kGuestRam = 32u * 1024u * 1024u;
constexpr uint32_t kIndexedPsm = 0x13;
constexpr uint64_t kReportEvery = 300;

PS2Runtime::RecompiledFunction g_original_upload = nullptr;
uint64_t g_skipped = 0, g_last_report = 0;

bool IsArenaSurface(const uint8_t* ram, const R5900Context* ctx) {
    if (uint8_t(getRegU32(ctx, 6)) != kIndexedPsm) return false;
    const uint32_t source = getRegU32(ctx, 8);
    if (!source || source > kGuestRam - 4) return false;
    uint32_t first_row = 0;
    std::memcpy(&first_row, ram + kRowPointers, sizeof(first_row));
    return source == first_row;
}

void ReportSkips() {
    const uint64_t window = GuestPassCount() / kReportEvery;
    if (window == g_last_report) return;
    g_last_report = window;
    std::clog << "[map-gpu] skipped_gs_uploads=" << g_skipped << '\n';
}

void UploadWrapper(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    ReportSkips();
    const uint32_t handle = getRegU32(ctx, 4);
    // A zero handle makes the original allocate one: only skip when v0 can be reproduced.
    if (!handle || !Enabled() || !GpuFramePresentedRecently() || !IsArenaSurface(ram, ctx)) {
        g_original_upload(ram, ctx, runtime);
        return;
    }
    ++g_skipped;
    setReturnU32(ctx, handle);  // the original returns its (non-zero) a0 handle in v0
    ctx->pc = getRegU32(ctx, 31);
}

void Install(PS2Runtime& runtime) {
    const auto gpu = RuntimeSettings::Get("AOE2_MAP_GPU");
    const auto skip = RuntimeSettings::Get("AOE2_MAP_GPU_SKIP_GS");
    if (!gpu || *gpu != "1" || !skip || *skip != "1") return;
    g_original_upload = runtime.lookupFunction(kUpload);
    if (!g_original_upload || !runtime.replaceFunction(kUpload, UploadWrapper))
        throw std::runtime_error("map gpu skip: cannot wrap 0x21DF50");
    std::clog << "[map-gpu] GS upload skip installed on 0x21DF50\n";
}

}  // namespace
}  // namespace aoe2::game_hooks::map_gpu

PS2_REGISTER_GAME_OVERRIDE("aoe2 map gpu skip gs", "AOK.ELF", 0, 0, aoe2::game_hooks::map_gpu::Install)
