// Shadow validation of GPU map rasterization (opt-in: AOE2_MAP_GPU_SHADOW=1 in the
// environment or runtime.ini). Wraps the guest span loop 0x17E350, decodes the frame it
// is about to draw, lets the original run, and diffs the guest's pixels against
// RasterizeReference on the same "before" pixels. The before/after copies change timing:
// never enable this for FPS measurements.
//
// ABI read from the generated MIPS of 0x17E350 (gp = 0x4EA7C0): a0 frame base, a1 x,
// a2 y, a3 width, t0 height, t1 command table offset, t2 outline table offset, t3 flags.
// Inclusive clip in D_004E30DC (top), D_004E30E0 (bottom), D_004E30E4 (left), D_004E30E8
// (right); destination row pointers in D_004E3074; stream bias D_004E3084 (0x1820C0);
// command entry size D_004E3088 (0x1820A0). Not modeled yet, counted instead: the per-row
// visible-span lists in D_004E3078, 16-bit (CT16) destinations, player-color remap.
#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/runtime_settings.h"
#include "map_shadow_internal.hpp"

#include <aoe2/renderer/map_draw_list.hpp>
#include <aoe2/renderer/slp_frame_decoder.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

using aoe2::renderer::ClipRect;
using aoe2::renderer::DecodeSlpFrame;
using aoe2::renderer::MapDrawCommand;
using aoe2::renderer::MapDrawList;
using aoe2::renderer::RasterizeReference;
using aoe2::renderer::SlpFrameLocation;
using aoe2::renderer::TexelClass;

constexpr uint32_t kSpanLoop = 0x0017E350;
constexpr uint32_t kClipTop = 0x004E30DC, kClipBottom = 0x004E30E0, kClipLeft = 0x004E30E4, kClipRight = 0x004E30E8;
constexpr uint32_t kRowPointers = 0x004E3074, kStreamBias = 0x004E3084, kEntrySize = 0x004E3088;
constexpr uint32_t kGuestRam = 32u * 1024u * 1024u;
constexpr int64_t kMaxExtent = 2048;  // widest expanded map surface is 1920
constexpr uint64_t kReportEvery = 300;

struct ShadowStats {
    uint64_t draws = 0, exact_draws = 0, skipped_draws = 0, decode_failures = 0;
    uint64_t compared_pixels = 0, mismatched_pixels = 0;
    uint64_t guest_kept_reference_wrote = 0;  // span masks or modes the guest skipped
    uint64_t guest_wrote_reference_kept = 0;  // shadow/outline/extended texels
    uint64_t unsupported_commands = 0;
    uint64_t not_indexed = 0;     // CT16, scattered rows or single-row rects: not compared
    uint64_t not_returned = 0;    // original yielded or tail-dispatched: partial writes
};

std::mutex g_mutex;
ShadowStats g_stats;
PS2Runtime::RecompiledFunction g_previous = nullptr;

uint32_t Word(const uint8_t* ram, uint32_t address) {
    if (address > kGuestRam - 4) throw std::out_of_range("map shadow: word outside guest RAM");
    uint32_t value = 0;
    std::memcpy(&value, ram + address, sizeof(value));
    return value;
}

struct DrawCall {
    SlpFrameLocation frame;
    int32_t x = 0, y = 0;
    uint32_t flags = 0;
    ClipRect clip;  // half-open, from the guest's inclusive globals
};

DrawCall ReadCall(const uint8_t* ram, const R5900Context* ctx) {
    DrawCall call;
    call.frame.base = getRegU32(ctx, 4);
    call.x = int32_t(getRegU32(ctx, 5));
    call.y = int32_t(getRegU32(ctx, 6));
    call.frame.width = getRegU32(ctx, 7);
    call.frame.height = getRegU32(ctx, 8);
    call.frame.command_offset = getRegU32(ctx, 9);
    call.frame.outline_offset = getRegU32(ctx, 10);
    call.flags = getRegU32(ctx, 11);
    call.frame.command_entry_size = Word(ram, kEntrySize);
    call.frame.stream_bias = Word(ram, kStreamBias);
    const auto inclusive_end = [](uint32_t value) { return int32_t(std::min<int64_t>(int64_t(int32_t(value)) + 1, kMaxExtent)); };
    call.clip = {int32_t(Word(ram, kClipLeft)), int32_t(Word(ram, kClipTop)),
                 inclusive_end(Word(ram, kClipRight)), inclusive_end(Word(ram, kClipBottom))};
    return call;
}

// Destination rectangle actually touched by this call, computed in 64 bits so hostile
// x/width or clip values cannot wrap; returns an empty rect when out of range.
ClipRect Touched(const DrawCall& call) {
    const int64_t left = std::max<int64_t>(call.x, call.clip.left);
    const int64_t top = std::max<int64_t>(call.y, call.clip.top);
    const int64_t right = std::min<int64_t>(int64_t(call.x) + call.frame.width, int64_t(call.clip.right));
    const int64_t bottom = std::min<int64_t>(int64_t(call.y) + call.frame.height, int64_t(call.clip.bottom));
    if (left < 0 || top < 0 || right > kMaxExtent || bottom > kMaxExtent || right <= left || bottom <= top) return {};
    return {int32_t(left), int32_t(top), int32_t(right), int32_t(bottom)};
}

// Pitch between consecutive destination rows; 0 when rows are not one evenly spaced
// 8-bit surface wide enough for the rectangle (CT16 or scattered rows are not compared).
uint32_t IndexedPitch(const uint8_t* ram, const ClipRect& rect) {
    if (rect.bottom - rect.top < 2) return 0;
    const uint64_t first = Word(ram, kRowPointers + uint32_t(rect.top) * 4);
    const uint64_t second = Word(ram, kRowPointers + uint32_t(rect.top + 1) * 4);
    if (second <= first) return 0;
    const uint64_t pitch = second - first;
    if (pitch < uint64_t(rect.right) || pitch > 4096) return 0;
    for (int32_t y = rect.top; y < rect.bottom; ++y)
        if (Word(ram, kRowPointers + uint32_t(y) * 4) != first + pitch * uint64_t(y - rect.top)) return 0;
    if (first + pitch * uint64_t(rect.bottom - rect.top) > kGuestRam) return 0;
    return uint32_t(pitch);
}

std::vector<uint8_t> CopyRect(const uint8_t* ram, const ClipRect& rect) {
    const uint32_t width = uint32_t(rect.right - rect.left);
    std::vector<uint8_t> pixels(size_t(width) * uint32_t(rect.bottom - rect.top));
    for (int32_t y = rect.top; y < rect.bottom; ++y) {
        const uint64_t row = uint64_t(Word(ram, kRowPointers + uint32_t(y) * 4)) + uint32_t(rect.left);
        if (row + width > kGuestRam) throw std::out_of_range("map shadow: row outside guest RAM");
        std::memcpy(pixels.data() + size_t(y - rect.top) * width, ram + row, width);
    }
    return pixels;
}

// Reference result of this one call on the guest's "before" pixels (local coordinates).
std::vector<uint8_t> ReferenceAfter(const DrawCall& call, const ClipRect& rect,
                                    const std::shared_ptr<const aoe2::renderer::IndexedImage>& image,
                                    std::vector<uint8_t> before) {
    const uint32_t width = uint32_t(rect.right - rect.left), height = uint32_t(rect.bottom - rect.top);
    MapDrawList list(0, width, height);
    list.AddImage(1, image);
    MapDrawCommand command;
    command.image = 1;
    command.x = call.x - rect.left;
    command.y = call.y - rect.top;
    command.mirror = (call.flags & 2u) != 0;
    command.clip = {0, 0, int32_t(width), int32_t(height)};
    list.Append(command);
    list.Seal();
    RasterizeReference(list, before);
    return before;
}

void Compare(const std::vector<uint8_t>& before, const std::vector<uint8_t>& guest,
             const std::vector<uint8_t>& reference, ShadowStats& stats) {
    uint64_t mismatched = 0;
    for (size_t i = 0; i < guest.size(); ++i) {
        if (guest[i] == reference[i]) continue;
        ++mismatched;
        if (guest[i] == before[i]) ++stats.guest_kept_reference_wrote;
        if (reference[i] == before[i]) ++stats.guest_wrote_reference_kept;
    }
    stats.compared_pixels += guest.size();
    stats.mismatched_pixels += mismatched;
    if (!mismatched) ++stats.exact_draws;
}

void Report(const ShadowStats& s) {
    std::clog << "[map-gpu-shadow] draws=" << s.draws << " exact=" << s.exact_draws << " skipped=" << s.skipped_draws
              << " decode_fail=" << s.decode_failures << " px=" << s.compared_pixels << " px_mismatch=" << s.mismatched_pixels
              << " guest_kept=" << s.guest_kept_reference_wrote << " guest_extra=" << s.guest_wrote_reference_kept
              << " unsupported_cmds=" << s.unsupported_commands << " not_indexed=" << s.not_indexed
              << " not_returned=" << s.not_returned << '\n';
}

// Hands the decoded draw to the generation shadow (surface coordinates, emission order).
void RecordForGeneration(const uint8_t* ram, const DrawCall& call, const ClipRect& rect, uint32_t pitch,
                         std::shared_ptr<const aoe2::renderer::IndexedImage> image, const std::vector<uint8_t>& before) {
    aoe2::game_hooks::map_shadow::CapturedDraw draw;
    draw.pitch = pitch;
    draw.surface_base = Word(ram, kRowPointers + uint32_t(rect.top) * 4) - uint32_t(rect.top) * pitch;
    draw.image = std::move(image);
    draw.command.x = call.x;
    draw.command.y = call.y;
    draw.command.mirror = (call.flags & 2u) != 0;
    draw.command.clip = call.clip;
    draw.rect = rect;
    draw.before = before;
    aoe2::game_hooks::map_shadow::RecordDraw(std::move(draw));
}

// Caller holds g_mutex.
void CompareCall(const uint8_t* ram, const DrawCall& call, const ClipRect& rect, uint32_t pitch,
                 const std::vector<uint8_t>& before) {
    try {
        const auto decoded = DecodeSlpFrame(std::span<const uint8_t>(ram, kGuestRam), call.frame);
        g_stats.unsupported_commands += decoded.unsupported_commands;
        Compare(before, CopyRect(ram, rect), ReferenceAfter(call, rect, decoded.image, before), g_stats);
        RecordForGeneration(ram, call, rect, pitch, decoded.image, before);
    } catch (const std::exception&) {
        ++g_stats.decode_failures;
    }
}

void ShadowSpanLoop(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    DrawCall call;
    ClipRect rect;
    std::vector<uint8_t> before;
    bool comparable = false, indexed = true;
    uint32_t pitch = 0;
    const uint32_t return_address = getRegU32(ctx, 31);
    try {
        call = ReadCall(ram, ctx);
        rect = Touched(call);
        comparable = !rect.Empty();
        pitch = comparable ? IndexedPitch(ram, rect) : 0;
        indexed = !comparable || pitch != 0;
        comparable = comparable && indexed;
        if (comparable) before = CopyRect(ram, rect);
    } catch (const std::exception&) {
        comparable = false;
    }
    g_previous(ram, ctx, runtime);
    std::lock_guard lock(g_mutex);
    if (++g_stats.draws == 1)
        std::clog << "[map-gpu-shadow] first call exercised: x=" << call.x << " y=" << call.y << " w=" << call.frame.width
                  << " h=" << call.frame.height << " entry=" << call.frame.command_entry_size << '\n';
    if (!indexed) ++g_stats.not_indexed;
    // A pc other than the caller's return address means the original yielded or
    // tail-dispatched before finishing: its pixels would be a partial capture.
    if (ctx->pc != return_address) { ++g_stats.not_returned; comparable = false; }
    if (comparable) CompareCall(ram, call, rect, pitch, before);
    else ++g_stats.skipped_draws;
    if (g_stats.draws % kReportEvery == 0) Report(g_stats);  // every call counts, compared or not
}

void InstallMapGpuShadow(PS2Runtime& runtime) {
    const auto enabled = RuntimeSettings::Get("AOE2_MAP_GPU_SHADOW");
    if (!enabled || *enabled != "1") return;
    g_previous = runtime.lookupFunction(kSpanLoop);  // original, or the shape trace when it installed first
    if (!g_previous || g_previous == ShadowSpanLoop || !runtime.replaceFunction(kSpanLoop, ShadowSpanLoop))
        throw std::runtime_error("map gpu shadow: cannot wrap 0x17E350");
    std::clog << "[map-gpu-shadow] installed on 0x17E350 (validation only; timing is not representative)\n";
}

}  // namespace

PS2_REGISTER_GAME_OVERRIDE("aoe2 map gpu shadow", "AOK.ELF", 0, 0, InstallMapGpuShadow)
