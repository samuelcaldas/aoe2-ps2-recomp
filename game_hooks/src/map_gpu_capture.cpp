// Production capture of the guest map pass (AOE2_MAP_GPU=1). Wraps the map pass 0x31B6C0
// and the span loop 0x17E350; every span-loop call made during a mode-0xA pass on the
// pass's surface becomes a MapDrawCommand (decoded image cached across passes, visible-span
// region mirrored to a coverage mask, shadow LUT, outline colours, masked-pass words).
// Addresses and ABI are binary-verified; see docs/plans/gpu-map-rasterization-implementation.md.
#include <aoe2/game_hooks/map_gpu_capture.hpp>

#include "game_overrides.h"
#include "map_view_module_private.hpp"
#include "ps2_runtime.h"
#include "runtime/runtime_settings.h"

#include <aoe2/renderer/slp_frame_decoder.hpp>

#include <algorithm>
#include <aoe2/game_hooks/presented_signal.hpp>
#include <aoe2/game_hooks/skip_pass_policy.hpp>
#include <atomic>
#include <chrono>
#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <unordered_map>
#include <vector>

namespace aoe2::game_hooks::map_gpu {
namespace {

using renderer::ClipRect;
using renderer::IndexedImage;
using renderer::MapDrawCommand;
using renderer::MapDrawList;

constexpr uint32_t kMapPass = 0x0031B6C0, kSpanLoop = 0x0017E350, kHline = 0x0017DDE0, kMapMode = 0xA;
constexpr uint32_t kClipTop = 0x004E30DC, kClipBottom = 0x004E30E0, kClipLeft = 0x004E30E4, kClipRight = 0x004E30E8;
constexpr uint32_t kRowPointers = 0x004E3074, kRegionHeads = 0x004E3078, kLutPointer = 0x004E3098;
constexpr uint32_t kStreamBias = 0x004E3084, kEntrySize = 0x004E3088, kPlayerWord = 0x004E30D4;
constexpr uint32_t kOutlineColor0 = 0x004E30F0, kOutlineColor1 = 0x004E30F4, kOutlineEnable = 0x004E30F8;
constexpr uint32_t kMaskWords = 0x0038FB10, kOrWords = 0x0038FB20;
constexpr uint32_t kGuestRam = 32u * 1024u * 1024u;
constexpr int64_t kMaxExtent = 2048;
constexpr uint64_t kReportEvery = 300;

struct Surface {
    uint32_t base = 0, pitch = 0, height = 0;
    bool operator==(const Surface&) const = default;
};

struct FrameKey {
    uint32_t base, width, height, command_offset, outline_offset, entry_size, bias;
    auto operator<=>(const FrameKey&) const = default;
};

struct CachedImage {
    uint64_t id = 0;
    uint64_t table_hash = 0;
    std::shared_ptr<const IndexedImage> image;
};

struct RegionCache {
    std::shared_ptr<const std::vector<uint8_t>> coverage;
};

std::mutex g_mutex;
constexpr int64_t kRecentWindowNs = 100'000'000;  // 100 ms
std::atomic<uint64_t> g_guest_passes{0};
PresentedSignal g_presented{kRecentWindowNs};
Counters g_counters;
bool g_enabled = false, g_skip_cpu = false;
SkipPassPolicy g_skip_policy;
PS2Runtime::RecompiledFunction g_previous_pass = nullptr, g_previous_span = nullptr, g_previous_hline = nullptr;

// Guest-thread state (only touched on the guest thread, inside the pass wrapper).
bool g_recording = false;
Surface g_surface{};
std::unique_ptr<MapDrawList> g_list;
std::map<FrameKey, CachedImage> g_images;
uint64_t g_next_image_id = 1;
std::unordered_map<uint32_t, uint16_t> g_pass_regions;      // heads pointer -> region id this pass
std::unordered_map<uint32_t, RegionCache> g_region_masks;   // heads pointer -> last coverage
std::vector<uint8_t> g_last_lut;
uint16_t g_pass_lut = 0;
std::shared_ptr<const MapDrawList> g_mailbox;

uint32_t Word(const uint8_t* ram, uint32_t address) {
    if (address > kGuestRam - 4) throw std::out_of_range("map gpu: word outside guest RAM");
    uint32_t value = 0;
    std::memcpy(&value, ram + address, sizeof(value));
    return value;
}

uint16_t Half(const uint8_t* ram, uint32_t address) {
    if (address > kGuestRam - 2) throw std::out_of_range("map gpu: half outside guest RAM");
    uint16_t value = 0;
    std::memcpy(&value, ram + address, sizeof(value));
    return value;
}

uint64_t HashBytes(const uint8_t* data, size_t size) {
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 1099511628211ull;
    return hash;
}

// Surface of D_004E3074: evenly spaced 8 bpp rows. Height counts the rows that keep the pitch.
std::optional<Surface> ReadSurface(const uint8_t* ram) {
    const uint64_t first = Word(ram, kRowPointers), second = Word(ram, kRowPointers + 4);
    if (!first || second <= first || second - first > 4096) return std::nullopt;
    Surface surface{uint32_t(first), uint32_t(second - first), 1};
    while (surface.height < kMaxExtent &&
           Word(ram, kRowPointers + surface.height * 4) == first + uint64_t(surface.pitch) * surface.height)
        ++surface.height;
    // The row table runs on into guard rows; the map's visible height bounds the surface.
    const auto layout = map_view::ActiveLayout();
    if (!layout) return std::nullopt;
    surface.height = std::min(surface.height, uint32_t(layout->map.height));
    if (first + uint64_t(surface.pitch) * surface.height > kGuestRam) return std::nullopt;
    return surface;
}

ClipRect ReadClip(const uint8_t* ram) {
    const auto end = [](uint32_t v) { return int32_t(std::min<int64_t>(int64_t(int32_t(v)) + 1, kMaxExtent)); };
    return {int32_t(Word(ram, kClipLeft)), int32_t(Word(ram, kClipTop)), end(Word(ram, kClipRight)),
            end(Word(ram, kClipBottom))};
}

// Mirrors the per-row visible-span lists (node: +0 next, +8/+0xA inclusive u16 bounds) as a mask.
uint16_t RegionFor(const uint8_t* ram, MapDrawList& list, const Surface& surface) {
    const uint32_t heads = Word(ram, kRegionHeads);
    if (!heads) return 0;
    const auto known = g_pass_regions.find(heads);
    if (known != g_pass_regions.end()) return known->second;
    auto coverage = std::make_shared<std::vector<uint8_t>>(size_t(surface.pitch) * surface.height, 0);
    for (uint32_t y = 0; y < surface.height; ++y) {
        uint32_t node = Word(ram, heads + y * 4);
        for (int guard = 0; node && guard < 4096; ++guard) {
            const uint32_t left = Half(ram, node + 8), right = std::min<uint32_t>(Half(ram, node + 0xA), surface.pitch - 1);
            for (uint32_t x = left; x <= right; ++x) (*coverage)[size_t(y) * surface.pitch + x] = 1;
            node = Word(ram, node);
        }
    }
    auto& cached = g_region_masks[heads];
    if (cached.coverage && *cached.coverage == *coverage) { coverage = std::const_pointer_cast<std::vector<uint8_t>>(cached.coverage); ++g_counters.regions_reused; }
    else { cached.coverage = coverage; ++g_counters.regions_built; }
    const uint16_t id = uint16_t(g_pass_regions.size() + 1);
    list.AddRegion(id, cached.coverage);
    g_pass_regions.emplace(heads, id);
    return id;
}

uint16_t LutFor(const uint8_t* ram, MapDrawList& list) {
    const uint32_t pointer = Word(ram, kLutPointer);
    if (!pointer || pointer > kGuestRam - 256) return 0;
    if (g_pass_lut) return g_pass_lut;
    std::array<uint8_t, 256> table;
    std::memcpy(table.data(), ram + pointer, 256);
    g_pass_lut = 1;
    list.AddLut(g_pass_lut, table);
    return g_pass_lut;
}

CachedImage* DecodeCached(const uint8_t* ram, const R5900Context* ctx) {
    renderer::SlpFrameLocation frame;
    frame.base = getRegU32(ctx, 4);
    frame.width = getRegU32(ctx, 7);
    frame.height = getRegU32(ctx, 8);
    frame.command_offset = getRegU32(ctx, 9);
    frame.outline_offset = getRegU32(ctx, 10);
    frame.command_entry_size = Word(ram, kEntrySize);
    frame.stream_bias = Word(ram, kStreamBias);
    const FrameKey key{frame.base, frame.width, frame.height, frame.command_offset, frame.outline_offset,
                       frame.command_entry_size, frame.stream_bias};
    const uint64_t table_at = uint64_t(frame.base) + frame.command_offset;
    const uint64_t table_bytes = uint64_t(frame.height) * frame.command_entry_size;
    if (table_at + table_bytes > kGuestRam) throw std::out_of_range("map gpu: command table outside RAM");
    const uint64_t hash = HashBytes(ram + table_at, size_t(table_bytes));
    auto found = g_images.find(key);
    if (found != g_images.end() && found->second.table_hash == hash) { ++g_counters.image_cache_hits; return &found->second; }
    ++g_counters.image_cache_misses;
    auto decoded = renderer::DecodeSlpFrame(std::span<const uint8_t>(ram, kGuestRam), frame);
    g_counters.unsupported_commands += decoded.unsupported_commands;
    CachedImage entry{g_next_image_id++, hash, std::move(decoded.image)};
    return &(g_images[key] = std::move(entry));
}

// True when the draw was decoded and appended to the pass's list.
bool Record(const uint8_t* ram, const R5900Context* ctx) {
    const auto surface = ReadSurface(ram);
    if (!surface) return false;
    if (!g_list) {
        g_surface = *surface;
        g_list = std::make_unique<MapDrawList>(g_counters.passes, surface->pitch, surface->height);
    }
    if (!(*surface == g_surface)) { ++g_counters.foreign_surface; return false; }
    CachedImage* image = DecodeCached(ram, ctx);
    const uint32_t flags = getRegU32(ctx, 11);
    MapDrawCommand command;
    command.image = image->id;
    command.x = int32_t(getRegU32(ctx, 5));
    command.y = int32_t(getRegU32(ctx, 6));
    command.mirror = (flags & 2u) != 0;
    command.player_base = uint8_t(Word(ram, kPlayerWord));
    command.clip = ReadClip(ram);
    command.region = RegionFor(ram, *g_list, g_surface);
    command.shadow_lut = image->image->HasClass(renderer::TexelClass::Shadow) ? LutFor(ram, *g_list) : 0;
    command.outline_mask = uint8_t(Word(ram, kOutlineEnable) ? 3u : 0u);
    command.outline_color[0] = uint8_t(Word(ram, kOutlineColor0));
    command.outline_color[1] = uint8_t(Word(ram, kOutlineColor1));
    command.masked = (flags & 1u) != 0;
    for (uint32_t row = 0; row < 4 && command.masked; ++row) {
        command.mask_word[row] = Word(ram, kMaskWords + row * 4);
        command.or_word[row] = Word(ram, kOrWords + row * 4);
    }
    if (!g_list->FindImage(image->id)) g_list->AddImage(image->id, image->image);
    g_list->Append(command);
    ++g_counters.draws;
    return true;
}

// In a skipping pass a captured draw does not run the original: it only reads and writes
// guest memory inside the 0x17E350 cluster and restores s0-s2/ra/sp itself, so returning
// straight to ra is safe. An uncaptured draw runs the original and invalidates the pass.
void SpanLoop(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    bool captured = false;
    // A resumed (yielded) call re-enters at a mid-function pc with the original's registers:
    // it is not a fresh draw, so never capture or skip it.
    const bool fresh_call = ctx->pc == kSpanLoop;
    if (g_recording && fresh_call) {
        try {
            captured = Record(ram, ctx);
        } catch (const std::exception& error) {
            ++g_counters.decode_failures;
            if (g_counters.decode_failures <= 5) std::clog << "[map-gpu] capture failed: " << error.what() << '\n';
        }
    }
    if (g_recording && fresh_call && g_skip_policy.ShouldSkipDraw(captured)) {
        ++g_counters.skipped_draws;
        ctx->pc = getRegU32(ctx, 31);
        return;
    }
    g_previous_span(ram, ctx, runtime);
}

// 0x17DDE0 only serves UI line plotting (binary-verified); a call inside the map pass would
// mean an uncaptured map writer, so count it loudly instead of capturing.
void HorizontalLine(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    if (g_recording && ++g_counters.fills <= 3)
        std::clog << "[map-gpu] WARNING: 0x17DDE0 called during the map pass (uncaptured writer)\n";
    g_previous_hline(ram, ctx, runtime);
}

void Seal(PS2Runtime&) {
    if (!g_list || g_list->Commands().empty()) { g_list.reset(); return; }
    g_list->Seal();
    std::shared_ptr<const MapDrawList> sealed(std::move(g_list));
    std::lock_guard lock(g_mutex);
    ++g_counters.sealed;
    if (g_mailbox) ++g_counters.dropped;
    g_mailbox = std::move(sealed);
}

void MapPass(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t return_address = getRegU32(ctx, 31);
    const bool map_mode = getRegU32(ctx, 5) == kMapMode;
    if (map_mode) {
        g_recording = true;
        g_list.reset();
        g_pass_regions.clear();
        g_pass_lut = 0;
        g_skip_policy.BeginPass(g_skip_cpu && GpuFramePresentedRecently());
        g_guest_passes.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard lock(g_mutex);
        ++g_counters.passes;
    }
    g_previous_pass(ram, ctx, runtime);
    if (!map_mode) return;
    g_recording = false;
    const bool yielded = ctx->pc != return_address;
    // The pass yielded after skipping draws: its guest surface is incomplete and the resumed
    // remainder runs the original (g_recording is off), so the pass mixes both paths. Clear
    // the presented signal so the next passes redraw on the CPU until a GPU frame is
    // presented again.
    const bool yielded_after_skip = yielded && g_skip_policy.NotePassYielded();
    if (yielded_after_skip) {
        ++g_counters.skip_yielded_passes;
        NoteGpuFrameMissed();
    }
    const bool drop_skip_fallback = g_skip_policy.MustDropGeneration();
    if (drop_skip_fallback) {
        ++g_counters.skip_fallback_passes;
        g_list.reset();  // a skipping pass that ran any draw unskipped is never sealed
    }
    if (!yielded && !drop_skip_fallback) Seal(*runtime);  // a yielded pass is never sealed
    else g_list.reset();
    if (g_counters.passes % kReportEvery == 0) {
        const Counters c = ReadCounters();
        std::clog << "[map-gpu] passes=" << c.passes << " sealed=" << c.sealed << " dropped=" << c.dropped
                  << " draws=" << c.draws << " stray_hline=" << c.fills << " decode_fail=" << c.decode_failures << " unsupported=" << c.unsupported_commands
                  << " foreign=" << c.foreign_surface << " img_hit=" << c.image_cache_hits << " img_miss=" << c.image_cache_misses
                  << " skipped_draws=" << c.skipped_draws << " skip_fallback_passes=" << c.skip_fallback_passes << " skip_yielded_passes=" << c.skip_yielded_passes
                  << " rgn_built=" << c.regions_built << " rgn_reused=" << c.regions_reused << '\n';
    }
}

void Install(PS2Runtime& runtime) {
    const auto enabled = RuntimeSettings::Get("AOE2_MAP_GPU");
    if (!enabled || *enabled != "1") return;
    g_previous_pass = runtime.lookupFunction(kMapPass);
    g_previous_span = runtime.lookupFunction(kSpanLoop);
    g_previous_hline = runtime.lookupFunction(kHline);
    if (!g_previous_pass || !g_previous_span || !g_previous_hline || !runtime.replaceFunction(kMapPass, MapPass) ||
        !runtime.replaceFunction(kSpanLoop, SpanLoop) || !runtime.replaceFunction(kHline, HorizontalLine))
        throw std::runtime_error("map gpu: cannot wrap 0x31B6C0/0x17E350");
    g_enabled = true;
    const auto skip = RuntimeSettings::Get("AOE2_MAP_GPU_SKIP_CPU");
    g_skip_cpu = skip && *skip == "1";
    if (g_skip_cpu) std::clog << "[map-gpu] CPU span-loop skip enabled\n";
    std::clog << "[map-gpu] capture installed on 0x31B6C0 and 0x17E350\n";
}

}  // namespace

bool Enabled() noexcept { return g_enabled; }

uint64_t GuestPassCount() noexcept { return g_guest_passes.load(std::memory_order_relaxed); }

static int64_t NowNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void NoteGpuFramePresented() noexcept { g_presented.Mark(NowNs()); }

void NoteGpuFrameMissed() noexcept { g_presented.Clear(); }

bool GpuFramePresentedRecently() noexcept { return g_presented.Recent(NowNs()); }

std::shared_ptr<const MapDrawList> TakeLatestGeneration() {
    std::lock_guard lock(g_mutex);
    return std::exchange(g_mailbox, nullptr);
}

Counters ReadCounters() {
    std::lock_guard lock(g_mutex);
    return g_counters;
}

}  // namespace aoe2::game_hooks::map_gpu

PS2_REGISTER_GAME_OVERRIDE("aoe2 map gpu capture", "AOK.ELF", 0, 0, aoe2::game_hooks::map_gpu::Install)
