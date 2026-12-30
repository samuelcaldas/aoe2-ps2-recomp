"""Execute the GPU installer without a game build; keep asset/layout code real.

Only the external runtime/graphics and native-module boundaries are doubled.
The production installer is compiled byte-for-byte, not reimplemented here.
"""
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SUPPORT = r'''
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <vector>
struct R5900Context {
    uint32_t pc = 0;
    std::array<std::array<uint32_t, 4>, 32> r{};
};
inline uint32_t getRegU32(const R5900Context* ctx, int index) { return ctx->r[index][0]; }
inline uint64_t GPR_U64(const R5900Context* ctx, int index) {
    return ctx->r[index][0] | (uint64_t{ctx->r[index][1]} << 32);
}
inline constexpr uint32_t PS2_RAM_SIZE = 0x4000000, PS2_RAM_MASK = PS2_RAM_SIZE - 1;
inline constexpr uint32_t PS2_SCRATCHPAD_SIZE = 0x4000;
inline bool ps2IsScratchpadAddress(uint32_t) { return false; }
inline uint32_t ps2ScratchpadOffset(uint32_t address) { return address & 0x3fff; }
inline const uint8_t* ps2GetScratchpadHostPtr() { return nullptr; }
inline bool Ps2IsUncachedRamMirrorAddress(uint32_t address) { return address >= 0x20000000 && address < 0x40000000; }
inline bool Ps2IsKseg01Address(uint32_t address) { return address >> 30 == 2; }
inline uint32_t Ps2DirectMappedPhysicalAddress(uint32_t address) { return address & 0x1fffffff; }
inline const uint8_t* getConstMemPtr(uint8_t* ram, uint32_t address) { return ram + address; }
inline bool ps2ResolveGuestPointer(uint32_t address, uint32_t& offset, bool& scratch) {
    offset = address;
    scratch = false;
    return address < PS2_RAM_SIZE;
}
class PS2Runtime {
public:
    using RecompiledFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
    using PresentationCallback = void (*)(PS2Runtime&, void*);
    PresentationCallback presentation_callback = nullptr;
    unsigned lookups = 0;
    bool hasFunction(uint32_t address) const { return address != 0x224b90; }
    unsigned replacements = 0;
    unsigned forwards = 0;
    std::unordered_map<uint32_t, RecompiledFunction> observers;
    RecompiledFunction submit = nullptr;
    RecompiledFunction lookupFunction(uint32_t) {
        ++lookups;
        return [](uint8_t*, R5900Context*, PS2Runtime* runtime) { ++runtime->forwards; };
    }
    bool replaceFunction(uint32_t address, RecompiledFunction replacement) {
        ++replacements;
        observers[address] = replacement;
        if (address == 0x388010) submit = replacement;
        return true;
    }
    void presentedFrameExtent(uint32_t& width, uint32_t& height) const {
        width = 640;
        height = 448;
    }
    void setPresentationCallback(PresentationCallback callback, void*) { presentation_callback = callback; }
    struct GsRegisters {
        uint64_t pmode = 0, dispfb1 = 0, dispfb2 = 0;
    };
    struct Memory {
        GsRegisters registers;
        GsRegisters& gs() { return registers; }
        std::vector<uint8_t> bytes = std::vector<uint8_t>(0x2000000);
        uint8_t* getGSVRAM() { return bytes.data(); }
        uint8_t* getRDRAM() { return bytes.data(); }
    } memory_storage;
    Memory& memory() { return memory_storage; }
    struct Gs {
        std::vector<unsigned> getDebugHistory() { return {}; }
    };
    Gs gs() { return {}; }
};
#define PS2_REGISTER_GAME_OVERRIDE(...)
namespace aoe2::game_hooks::gpu {
inline constexpr std::array<uint32_t, 7> entries{};
inline void Install(PS2Runtime&) {}
inline void SetNativeDrawInterceptor(bool (*)(uint8_t, uint32_t, uint32_t)) {}
inline bool HasNativeDrawInterceptor() { return false; }
}
namespace aoe2::game_hooks::diagnostics {
inline uint64_t gpu_snapshot_count = 0;
inline bool Enabled() { return false; }
inline void ObserveGpuState(uint8_t*, uint32_t, uint32_t) {}
}
namespace aoe2::game_hooks::native_input {
struct Switches { bool Enabled(const char*) const { return true; } };
inline Switches ReadSwitches() { return {}; }
}
'''

RAYLIB = r'''
#pragma once
struct Texture2D { unsigned int id; int width, height, mipmaps, format; };
struct Image { void* data; int width, height, mipmaps, format; };
struct Rectangle { float x, y, width, height; };
struct Vector2 { float x, y; };
struct Color { unsigned char r, g, b, a; };
inline constexpr Color WHITE{255, 255, 255, 255};
inline constexpr int PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 = 7;
inline constexpr int TEXTURE_FILTER_BILINEAR = 1;
inline constexpr int TEXTURE_WRAP_CLAMP = 1;
inline Texture2D LoadTextureFromImage(Image image) { return {1, image.width, image.height, 1, 7}; }
inline void SetTextureFilter(Texture2D, int) {}
inline void SetTextureWrap(Texture2D, int) {}
inline int GetScreenWidth() { return 1920; }
inline int GetScreenHeight() { return 1080; }
inline int presentation_draws = 0;
inline void DrawRectangle(int, int, int, int, Color) { ++presentation_draws; }
inline void DrawTexturePro(Texture2D, Rectangle, Rectangle, Vector2, float, Color) { ++presentation_draws; }
'''

HARNESS = r'''
#include <aoe2/input/hud_inverse_mapper.hpp>
#include <aoe2/assets/asset_resolver.hpp>
#include <aoe2/assets/loose_hd_asset_provider.hpp>
namespace aoe2::game_hooks::detail {
const aoe2::input::HudInverseMapper* active_mapper = nullptr;
void SetActiveHudMapper(const aoe2::input::HudInverseMapper* mapper) { active_mapper = mapper; }
}
#include "kcet_gpu_module.cpp"
#define AOE2_LEGACY_SHAPE_TRACE
#include "aoe2_shape_trace.cpp"
#include "raylib.h"
#include <sstream>
int main(int, char** arguments) {
    using aoe2::assets::AssetCategory;
    aoe2::assets::LooseHdAssetProvider provider;
    if (!provider.Initialize("game/SLES-50282/assets")) return 2;
    aoe2::assets::AssetResolver resolver(provider);
    if (!resolver.LoadPalette(AssetCategory::Interface, 50588)) return 2;
    const auto fixture = resolver.ResolveSprite(AssetCategory::Interface, 50102, 0);
    if (!fixture || fixture->width != 1280 || fixture->height != 1024) return 2;
    PS2Runtime runtime;
    const uint32_t active = 1;
    std::memcpy(runtime.memory().getRDRAM() + 0x0050A5A0, &active, sizeof(active));
    std::memcpy(runtime.memory().getRDRAM() + 0x004E3248, &active, sizeof(active));
    std::ostringstream log;
    auto* previous = std::cout.rdbuf(log.rdbuf());
    InstallNativeGpu(runtime);
    std::cout.rdbuf(previous);
    const std::string check(arguments[1]);
    if (check == "trace-off" || check == "shape-trace" || check == "legacy-shape-trace" || check == "capture-on")
        InstallShapeTrace(runtime);
    if (check == "trace-off") return runtime.lookups || runtime.replacements || runtime.presentation_callback;
    if (check == "capture-on") {
        using namespace aoe2::game_hooks::ui_gpu;
        using namespace aoe2::renderer;
        if (runtime.replacements != uiHooks.size() + 1 || runtime.presentation_callback) return 1;
        R5900Context ctx{};
        auto* ram = runtime.memory().getRDRAM();
        ctx.pc = 0x25eb14;
        runtime.observers.at(0x25eb10)(ram, &ctx, &runtime);
        ctx.pc = 0x25eb10;
        runtime.observers.at(ctx.pc)(ram, &ctx, &runtime);
        ctx.pc = 0x388014;
        runtime.submit(ram, &ctx, &runtime);
        if (LatestFrame()) return 1;
        ctx.pc = 0x388010;
        runtime.submit(ram, &ctx, &runtime);
        const auto frame = LatestFrame();
        if (!frame || frame->generation != 1 || frame->draws.Commands().size() != 2) return 1;
        const auto& commands = frame->draws.Commands();
        return runtime.forwards != 4 || std::get<UiUnsupported>(commands[0]).producer != 0x25eb10 ||
               std::get<UiUnsupported>(commands[1]).issue != UiIssue::MissingHook;
    }
    if (check == "legacy-shape-trace") {
        if (runtime.replacements != 4 || runtime.presentation_callback) return 1;
        R5900Context ctx{};
        ctx.pc = 0x25e640;
        runtime.observers.at(ctx.pc)(runtime.memory().getRDRAM(), &ctx, &runtime);
        return runtime.forwards != 1;
    }
    if (check == "shape-trace") {
        auto* ram = runtime.memory().getRDRAM();
        R5900Context ctx{};
        ctx.r[4][0] = 0x100;
        ctx.r[5][0] = 0x200;
        ctx.r[6][0] = 123;
        std::memcpy(ram + 0x200, "fixture.slp", sizeof("fixture.slp"));
        ctx.pc = 0x25d6d0;
        runtime.observers.at(ctx.pc)(ram, &ctx, &runtime);
        ctx.r[6][0] = 5;
        for (auto entry : {0x25e640u, 0x25eb10u, 0x123450u}) {
            ctx.pc = entry + 4;
            runtime.observers.at(entry)(ram, &ctx, &runtime);
            ctx.pc = entry;
            runtime.observers.at(entry)(ram, &ctx, &runtime);
        }
        runtime.presentation_callback(runtime, nullptr);
        return runtime.forwards != 7;
    }
    if (check == "trace-on") {
        if (runtime.lookups != uiHooks.size() - 1 || runtime.replacements != uiHooks.size() - 1 ||
            !runtime.submit || !runtime.presentation_callback) return 1;
        R5900Context ctx;
        ctx.pc = 0x388014;
        runtime.submit(runtime.memory().getRDRAM(), &ctx, &runtime);
        ctx.pc = 0x388010;
        ctx.r[31][0] = 0x1853c4;
        runtime.submit(runtime.memory().getRDRAM(), &ctx, &runtime);
        runtime.presentation_callback(runtime, nullptr);
        return 0;
    }
    if (runtime.presentation_callback) runtime.presentation_callback(runtime, nullptr);
    if (check == "overlay" && presentation_draws != 0) {
        std::cerr << "unmapped HD assets must not draw over the functional guest HUD\n";
        return 1;
    }
    if (check == "input" && aoe2::game_hooks::detail::active_mapper) {
        std::cerr << "guest fallback must not remap clicks to an undisplayed native HUD\n";
        return 1;
    }
    if (check == "status" && log.str().find("presentation: native map-only") != std::string::npos) {
        std::cerr << "kt_gpu dispatcher installation must not claim native map presentation\n";
        return 1;
    }
    if (check == "status" && log.str().find("command handlers still forward to original game") == std::string::npos) {
        std::cerr << "status must disclose that command handlers are forwarded to the game\n";
        return 1;
    }
}
'''


class TestGpuPresentationFallback(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        cls.staging = Path(cls.directory.name)
        shutil.copyfile(ROOT / "game_hooks/src/kcet_gpu_module.cpp", cls.staging / "kcet_gpu_module.cpp")
        (cls.staging / "support.hpp").write_text(SUPPORT)
        (cls.staging / "ps2_runtime.h").write_text('#include "support.hpp"\n')
        for name in ("ps2_runtime_macros.h", "gpu_runtime_adapter.hpp", "gpu_snapshot.hpp", "game_overrides.h",
                     "native_input_module_support.hpp"):
            (cls.staging / name).write_text('#include "support.hpp"\n')
        (cls.staging / "raylib.h").write_text(RAYLIB)
        (cls.staging / "harness.cpp").write_text(HARNESS)
        cls.write_unmapped_assets()
        cls.executable = cls.staging / "gpu-fallback-test"
        sources = [
            "assets/src/asset_path_resolver.cpp", "assets/src/asset_resolver.cpp",
            "assets/src/loose_hd_asset_provider.cpp", "assets/src/jasc_palette.cpp",
            "assets/src/slp_decoder.cpp", "renderer/src/gles_renderer.cpp",
            "renderer/src/gles_context.cpp", "renderer/src/gles_shader.cpp",
            "renderer/src/gles_batch.cpp", "renderer/src/gles_font.cpp",
            "renderer/src/hud_layout.cpp", "input/src/hud_inverse_mapper.cpp",
            "renderer/src/ui_draw_list.cpp", "game_hooks/src/ui_gpu_capture.cpp",
        ]
        command = ["g++", "-std=c++20", f"-I{cls.staging}", f"-I{ROOT / 'game_hooks/src'}"]
        command += [f"-I{ROOT / name / 'include'}" for name in ("assets", "core", "renderer", "input")]
        command += [f"-I{ROOT / 'third_party/PS2Recomp/ps2xRuntime/include'}"]
        command += [str(cls.staging / "harness.cpp"), *[str(ROOT / path) for path in sources],
                    "-o", str(cls.executable)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr)

    @classmethod
    def write_unmapped_assets(cls):
        """A valid synthetic SLP/palette must not count as a verified HUD mapping."""
        interface = cls.staging / "game/SLES-50282/assets/interface"
        interface.mkdir(parents=True)
        palette = "JASC-PAL\n0100\n256\n" + "255 0 255\n" * 256
        (interface / "50588.bina").write_text(palette)
        # Every row paints 1280 pixels; row command offsets intentionally share data.
        commands = bytes([0x07, 255, 1] * 5 + [0x57, 1, 0x0F])
        header = b"2.0N" + struct.pack("<I", 1) + bytes(24)
        frame = struct.pack("<IIIIiiii", 4160, 64, 0, 0, 1280, 1024, 0, 0)
        outlines = bytes(4096)
        offsets = struct.pack("<I", 8256) * 1024
        (interface / "50102.slp").write_bytes(header + frame + outlines + offsets + commands)

    def check_fallback(self, check, trace=None, legacy=False, capture=None):
        env = dict(os.environ)
        env.pop("AOE2_UI_COVERAGE_TRACE", None)
        env.pop("AOE2_GPU_UI", None)
        if capture is not None:
            env["AOE2_GPU_UI"] = capture
        for name in ("AOE2_SHAPE_TRACE", "AOE2_SHAPE_TRACE_DRAWS", "AOE2_SHAPE_TRACE_EXTRA",
                     "AOE2_SHAPE_TRACE_PIXELS"):
            env.pop(name, None)
        if legacy:
            env.update(AOE2_SHAPE_TRACE="1", AOE2_SHAPE_TRACE_EXTRA="0x25eb10,0x123450,0x25e640")
        if trace is not None:
            env["AOE2_UI_COVERAGE_TRACE"] = trace
        result = subprocess.run([str(self.executable), check], cwd=self.staging, env=env,
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout + result.stderr

    def test_disabled_trace_installs_no_observers(self):
        for setting in (None, "0"):
            with self.subTest(setting=setting):
                self.assertNotIn("[ui-coverage]", self.check_fallback("trace-off", setting))

    def test_capture_installs_without_trace_and_ignores_resumes(self):
        self.assertNotIn("[ui-coverage]", self.check_fallback("capture-on", capture="1"))

    def test_enabled_trace_correlates_present_with_guest_entry(self):
        log = self.check_fallback("trace-on", "1")
        self.assertIn("hook=font-transfer installed=0", log)
        events = [line for line in log.splitlines() if " seq=" in line]
        self.assertEqual(len(events), 2)
        self.assertIn("seq=1 submit=1 event=submit ra=001853c4", events[0])
        self.assertIn("seq=2 submit=1 event=present ra=? size=640x448 frame=1", events[1])

    def test_shape_trace_forwards_entries_and_resumes_with_legacy_enabled(self):
        log = self.check_fallback("shape-trace", "1", legacy=True)
        events = [line for line in log.splitlines() if " seq=" in line]
        self.assertEqual(len(events), 5)
        self.assertIn("seq=1 submit=0 event=shape-load", events[0])
        for seq, producer in enumerate(("0025e640", "0025eb10", "00123450"), 2):
            self.assertIn(f"seq={seq} submit=0 event=shape-draw", events[seq - 1])
            self.assertIn(f'producer={producer}', events[seq - 1])
            self.assertIn('identity="fixture.slp#123"', events[seq - 1])
        self.assertIn("seq=5 submit=0 event=present", events[-1])
        self.assertIn("[shape-trace] draws=6", log)

    def test_legacy_shape_trace_skips_duplicate_entries_with_coverage_off(self):
        log = self.check_fallback("legacy-shape-trace", legacy=True)
        self.assertIn("[shape-trace] wrapped loader and 3 draw entry point(s)", log)
        self.assertNotIn("[ui-coverage]", log)

    def test_unmapped_assets_do_not_cover_functional_guest_hud(self):
        self.check_fallback("overlay")

    def test_fallback_does_not_activate_unrendered_hud_hit_regions(self):
        self.check_fallback("input")

    def test_initialization_does_not_claim_native_hd_rendering(self):
        self.check_fallback("status")


if __name__ == "__main__":
    unittest.main()
