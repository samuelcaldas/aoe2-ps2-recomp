#include <aoe2/game_hooks/map_view_session.hpp>
#include "map_view_module_private.hpp"
#include <aoe2/renderer/map_view_compositor.hpp>
#include "ps2_runtime.h"
#include "map_gpu_present.hpp"
#include <aoe2/game_hooks/map_gpu_capture.hpp>
#include "map_gpu_strict.hpp"
#include <stdexcept>
#include <iostream>

namespace aoe2::game_hooks {

MapViewSession::MapViewSession(PS2Runtime& runtime) {
    map_view::Install(runtime);
    runtime_ = &runtime;
#if defined(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS) && defined(AOE2_HAS_GLES)
    std::clog << "[native-presentation] map-only: menus and HUD are not implemented\n";
    runtime.setNativeFrameProvider([&runtime, map_was_active = false, reported_menu = false]() mutable -> std::optional<PS2OwnedPresentationFrame> {
        auto map_snap = map_view::CaptureNative(runtime);
        if (!map_snap) {
            map_snap = map_view::Capture(runtime);
        }
        if (map_gpu::strict_enabled()) {
            if (!map_snap && !map_view::IsMapActive(runtime)) {
                if (map_was_active) map_gpu::RetireStrictMapTarget();
                map_was_active = false;
                if (!reported_menu) map_gpu::strict_failure("GPU menus unavailable");
                reported_menu = true;
                return map_gpu::ClearStrictFrame();
            }
            if (!map_was_active) map_gpu::strict_failure("GPU HUD unavailable");
            map_was_active = true;
            reported_menu = false;
            if (map_snap) {
                if (auto gpu = map_gpu::ComposeNativeFrame(*map_snap, std::nullopt)) {
                    if (map_view::PublishComposedLayout(runtime, &*map_snap)) {
                        map_view::ClearFullIndicesRequest();
                        static const bool first_frame = [] {
                            std::clog << "[map-gpu] composed first strict GPU map frame (GS UI capture disabled)\n";
                            return true;
                        }();
                        (void)first_frame;
                        return gpu;
                    }
                    map_gpu::NoteGpuFrameMissed();
                }
            }
            map_gpu::strict_failure("no valid GPU map frame; blanking presentation");
            map_view::PublishComposedLayout(runtime, nullptr);
            return map_gpu::ClearStrictFrame();
        }
        auto ui_snap = map_view::CaptureUi(runtime);

        const bool has_map = map_snap && (!map_snap->indices.empty() || map_snap->indices_skipped);
        const bool has_ui = ui_snap && !ui_snap->rgba.empty();

        if (!has_map && !has_ui) {
            map_view::PublishComposedLayout(runtime, nullptr);
            return std::nullopt;
        }

        auto layout = has_map ? map_snap->layout
                              : map_view::ActiveLayout(runtime).value_or(map_view::ResolveOutputLayout());
        uint32_t out_w = static_cast<uint32_t>(layout.output.width);
        uint32_t out_h = static_cast<uint32_t>(layout.output.height);

        std::optional<renderer::RgbaFrameView> ui_view;
        if (has_ui) {
            ui_view.emplace(ui_snap->rgba, ui_snap->width, ui_snap->height, ui_snap->pitch);
        }

        if (has_map) {
            renderer::MapFrameSnapshot frame;
            frame.width = map_snap->width;
            frame.height = map_snap->height;
            frame.pitch = map_snap->pitch;
            frame.indices = map_snap->indices;
            frame.layout = map_snap->layout;
            for (size_t i = 0; i < 256; ++i)
                for (size_t c = 0; c < 4; ++c) frame.palette[i][c] = map_snap->palette[i * 4 + c];

            if (ui_view) {
                if (auto gpu = map_gpu::ComposeNativeFrame(*map_snap, *ui_view)) {
                    if (!map_view::PublishComposedLayout(runtime, &*map_snap))
                        throw std::runtime_error("native map frame composition failed");
                    map_view::ClearFullIndicesRequest();
                    return gpu;
                }
            }
            if (map_snap->indices.empty()) {
                // Palette-only snapshot and the GPU compose failed: ask the guest thread for
                // real indices from the next submission; no CPU frame is possible this tick.
                map_view::RequestFullIndices();
                map_view::PublishComposedLayout(runtime, nullptr);
                return std::nullopt;
            }
            std::optional<renderer::ComposedMapFrame> composed;
            if (ui_view) {
                composed = renderer::MapViewCompositor::TryCompose(*ui_view, frame);
            } else {
                composed = renderer::MapViewCompositor::TryComposeNativeMap(frame);
            }
            if (!composed || !map_view::PublishComposedLayout(runtime, &*map_snap))
                throw std::runtime_error("native map frame composition failed");
            return PS2OwnedPresentationFrame{composed->pixels, composed->width, composed->height, composed->strideBytes};
        }

        map_view::PublishComposedLayout(runtime, nullptr);
        if (ui_view) {
            auto composed = renderer::MapViewCompositor::TryComposeUi(*ui_view, out_w, out_h);
            if (composed) {
                return PS2OwnedPresentationFrame{composed->pixels, composed->width, composed->height, composed->strideBytes};
            }
        }
        return std::nullopt;
    });
#endif
    runtime.setFrameCompositor([&runtime](PS2PresentationFrameView legacy) -> std::optional<PS2OwnedPresentationFrame> {
        if (map_gpu::strict_enabled()) {
            map_gpu::strict_failure("legacy GS frame submitted for presentation");
            throw std::runtime_error("legacy presentation prohibited in strict GPU mode");
        }
        auto snap = map_view::CaptureNative(runtime);
        if (snap && snap->indices_skipped && snap->indices.empty()) {
            map_view::RequestFullIndices();  // CPU composition needs indices: next submission
            map_view::PublishComposedLayout(runtime, nullptr);
            return std::nullopt;
        }
        if (!snap || snap->indices.empty() || snap->layout.output.width == 0) {
            map_view::PublishComposedLayout(runtime, nullptr);
            if (map_view::IsNativeMode(runtime) && map_view::IsMapActive(runtime)) {
                throw std::runtime_error("Native map view snapshot failed; runtime fallback to GS is prohibited in native mode");
            }
            return std::nullopt;
        }
        renderer::MapFrameSnapshot frame_snap;
        frame_snap.width = snap->width;
        frame_snap.height = snap->height;
        frame_snap.pitch = snap->pitch;
        frame_snap.indices = snap->indices;
        frame_snap.layout = snap->layout;
        for (size_t i = 0; i < 256; ++i) {
            frame_snap.palette[i] = {
                snap->palette[i * 4 + 0],
                snap->palette[i * 4 + 1],
                snap->palette[i * 4 + 2],
                snap->palette[i * 4 + 3]
            };
        }
        renderer::RgbaFrameView legacy_view{
            std::span<const uint8_t>(legacy.pixels, PS2PresentationFrameBytes(legacy)),
            legacy.width, legacy.height, legacy.strideBytes
        };
        auto composed = renderer::MapViewCompositor::TryCompose(legacy_view, frame_snap);
        if (!composed) {
            map_view::PublishComposedLayout(runtime, nullptr);
            if (map_view::IsNativeMode(runtime)) {
                throw std::runtime_error("Native map view TryCompose failed; runtime fallback to GS is prohibited in native mode");
            }
            return std::nullopt;
        }
        map_view::ClearFullIndicesRequest();  // a full snapshot was consumed by the CPU compositor
        if (!map_view::PublishComposedLayout(runtime, &*snap)) {
            if (map_view::IsNativeMode(runtime)) {
                throw std::runtime_error("Native map view PublishComposedLayout failed; runtime fallback to GS is prohibited in native mode");
            }
            return std::nullopt;
        }
        return PS2OwnedPresentationFrame{
            composed->pixels,
            composed->width,
            composed->height,
            composed->strideBytes
        };
    });
}

MapViewSession::~MapViewSession() { Close(); }

void MapViewSession::Close() {
    if (!runtime_) return;
#if defined(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS) && defined(AOE2_HAS_GLES)
    runtime_->setNativeFrameProvider(nullptr);
#endif
    runtime_->setFrameCompositor(nullptr);
    map_view::Teardown(*runtime_);
    runtime_ = nullptr;
}

}  // namespace aoe2::game_hooks

