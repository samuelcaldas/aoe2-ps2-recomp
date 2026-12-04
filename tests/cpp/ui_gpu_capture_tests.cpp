#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <thread>

#include "ui_gpu_capture.hpp"
#include "ui_coverage_trace.hpp"

#include <aoe2/renderer/gles_context.hpp>
#include <aoe2/renderer/gles_ui_renderer.hpp>

using namespace aoe2::game_hooks::ui_gpu;
using namespace aoe2::renderer;

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string_view mode(argv[1]);
    assert(Enabled() == (mode != "off"));
    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    R5900Context ctx{};
    const auto reg = [&](int index, uint64_t value) {
        ctx.r[index] = _mm_set_epi32(0, 0, value >> 32, uint32_t(value));
    };
    const auto call = [&](Entry entry, uint32_t pc) {
        ctx.pc = pc;
        Observe(entry, ram.data(), ctx);
    };
    const auto put = [&](size_t address, const auto& value) {
        std::memcpy(ram.data() + address, &value, sizeof(value));
    };

    if (mode == "present") {
        GlesContext context;
        if (!context.Initialize(8, 8)) return 77;
        std::thread guest([&] {
            reg(5, 1 << 11);
            reg(7, 8);
            reg(8, 8);
            call(Entry::TargetState, 0x21e370);
            put(200, std::array<int32_t, 4>{0, 0, 8, 8});
            reg(6, 0x805c29eb);
            reg(7, 200);
            call(Entry::Fill, 0x21d2c0);
            reg(5, 0);
            reg(7, 8);
            call(Entry::TargetState, 0x21e370);
            reg(6, 0x80ff0000);
            reg(7, 200);
            call(Entry::Fill, 0x21d2c0);
            Submit(2, 1 << 9, (1 << 9) | 1); // Circuit 2 scans base 1; the last draw targets base 0.
        });
        guest.join();

        const auto frame = LatestFrame();
        assert(frame && frame->generation == 1);
        GlesUiRenderer renderer;
        assert(renderer.initialize());
        const auto output = renderer.render_for_display(frame->draws, frame->displayTarget);
        assert(output && output->texture && output->width == 8 && output->height == 8);
        const auto key = std::get<UiDraw>(frame->draws.Commands().front()).target;
        std::vector<UiColor> actual(64);
        assert(frame->draws.Surfaces().size() == 2 && frame->displayTarget == key);
        assert(output->texture == renderer.target_texture(key));
        assert(renderer.read_rgba(key, actual));
        assert(actual == std::vector<UiColor>(64, UiColor{235, 41, 92, 128}));
        return 0;
    }

    put(32, uint16_t{1});
    put(100, std::array<uint8_t, 4>{1, 2, 3, 4});
    reg(5, 0x123);
    reg(6, 0);
    reg(8, 100);
    reg(11, 1);
    reg(29, 32);
    call(Entry::Upload, 0x21df50);

    put(200, std::array<int32_t, 4>{0, 0, 1, 1});
    reg(6, 0x800000ff);
    reg(7, 200);
    call(Entry::Fill, 0x21d2c0);

    reg(7, 0x80808080);
    reg(8, 200);
    reg(9, 200);
    call(Entry::Quad, 0x21cfb0);
    put(100, std::array<uint8_t, 4>{9, 8, 7, 6});
    reg(6, 0);
    reg(8, 100);
    reg(9, 0);
    call(Entry::Upload, 0x21df50);
    reg(8, 200);
    reg(9, 200);
    call(Entry::Quad, 0x21cfb0);
    call(Entry::Shape, 0x25e640);
    call(Entry::Shape, 0x25eb10);
    call(Entry::MemoryBlit, 0x21b130);
    MissingHook(0x21c990);
    assert(!LatestFrame());
    Submit(1, 1 << 9, 0);
    if (!Enabled()) {
        assert(!LatestFrame());
        return 0;
    }

    std::shared_ptr<const Frame> first;
    std::thread consumer([&] { first = LatestFrame(); });
    consumer.join();
    assert(first && first->generation == 1);
    const auto& commands = first->draws.Commands();
    assert(commands.size() == 7);
    const auto& fill = std::get<UiFill>(std::get<UiDraw>(commands[0]).operation);
    assert((fill.color == UiColor{255, 0, 0, 128}));
    const auto source = [&](size_t command) {
        return std::get<UiTexture>(std::get<UiDraw>(commands[command]).operation).source;
    };
    assert(first->draws.Surfaces().at(source(1)).pixels == (std::vector<uint8_t>{1, 2, 3, 4}));
    assert(first->draws.Surfaces().at(source(2)).pixels == (std::vector<uint8_t>{9, 8, 7, 6}));
    assert(std::get<UiUnsupported>(commands[3]).producer == 0x25e640);
    assert(std::get<UiUnsupported>(commands[4]).producer == 0x25eb10);
    assert(std::get<UiUnsupported>(commands[5]).issue == UiIssue::Copy);
    assert(std::get<UiUnsupported>(commands[6]).issue == UiIssue::MissingHook);

    call(Entry::Quad, 0x21cfb0);
    Submit(3, 1 << 9, (1 << 9) | 1);
    const auto second = LatestFrame();
    assert(second->generation == 2 && !second->displayTarget && second->draws.Commands().size() == 2);
    assert(second->draws.Surfaces().contains(source(2)));
    assert(first->draws.Commands().size() == 7);

    put(32, uint16_t{16});
    put(1000 + 16 * 4, UiColor{99, 23, 42, 128}); // swizzled slot for logical index 8
    reg(5, 0x1f00);
    reg(6, 0);
    reg(8, 1000);
    reg(9, 0);
    reg(11, 16);
    call(Entry::Upload, 0x21df50);

    put(32, uint16_t{1});
    put(100, uint8_t{8});
    reg(5, 0x28c0);
    reg(6, 0x13);
    reg(8, 100);
    reg(11, 1);
    call(Entry::Upload, 0x21df50);

    reg(5, 0x800);
    reg(7, 320);
    reg(8, 200);
    call(Entry::TargetState, 0x21e370);

    put(220, std::array<int16_t, 4>{0, 0, 1, 1});
    put(240, std::array<int16_t, 2>{20, 20});
    put(248, std::array<int16_t, 2>{21, 20});
    put(256, std::array<int16_t, 2>{20, 21});
    put(264, std::array<int16_t, 2>{21, 21});
    reg(5, (uint64_t{0x1f00} << 37) | (uint64_t{0x13} << 20) | 0x28c0);
    reg(7, 0x80808080);
    reg(8, 220);
    reg(9, 240);
    call(Entry::IndexedQuad, 0x21c990);

    // A partial overwrite invalidates the earlier source for subsequent draws.
    reg(5, 0x28c0);
    reg(8, 100);
    reg(9, 1);
    call(Entry::Upload, 0x21df50);
    reg(5, (uint64_t{0x1f00} << 37) | (uint64_t{0x13} << 20) | 0x28c0);
    reg(8, 220);
    reg(9, 240);
    call(Entry::IndexedQuad, 0x21c990);
    Submit(1, (uint64_t{1} << 32) | (1 << 9) | 1, 0);
    const auto third = LatestFrame();
    const auto& indexedCommands = third->draws.Commands();
    assert(third->generation == 3 && !third->displayTarget && indexedCommands.size() == 4);
    const auto& indexed = std::get<UiDraw>(indexedCommands[0]);
    const auto& texture = std::get<UiTexture>(indexed.operation);
    assert(indexed.target != std::get<UiDraw>(commands[0]).target);
    assert(indexed.clip.right == 320 && indexed.clip.bottom == 200);
    assert(indexed.destination.left == 20 && indexed.destination.bottom == 21);
    assert(third->draws.Surfaces().at(texture.source).pixels == std::vector<uint8_t>{8});
    assert((third->draws.Palettes().at(*texture.palette)[8] == UiColor{99, 23, 42, 128}));
    assert(std::get<UiUnsupported>(indexedCommands[1]).issue == UiIssue::Upload);
    assert(std::get<UiUnsupported>(indexedCommands[2]).issue == UiIssue::Quad);
}
