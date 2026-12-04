#include "ui_coverage_trace.hpp"

#include <cassert>
#include <limits>
#include <string>
#include <thread>
#include <vector>

using namespace aoe2::game_hooks::ui_coverage;

int main(int argc, char** argv) {
    assert(argc == 2);
    assert(Enabled() == (std::string_view(argv[1]) == "on"));
    if (!Enabled()) return 0;

    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    std::array<uint8_t, PS2_SCRATCHPAD_SIZE> scratch{};
    ps2SetScratchpadHostPtr(scratch.data());
    ram[0x24] = 0xab;
    scratch[0x24] = 0xcd;
    for (const uint32_t base : {0x20u, 0x20000020u, 0x30000020u, 0x80000020u, 0xa0000020u})
        assert(Read(ram.data(), base, 4) == 0xab);
    assert(Read(ram.data(), 0x70000020, 4) == 0xcd);
    assert(Read(ram.data(), 0xf0000020, 4) == 0xcd);
    assert(Field(Read(ram.data(), 0x28)) == "00000000");
    for (const uint32_t invalid : {0u, 0x10000020u, 0xbfc00020u, 0xc0000020u, 0x73ffffffu})
        assert(Field(Read(ram.data(), invalid, 4)) == "?");
    assert(!Read(ram.data(), 0xa0000020, std::numeric_limits<uint32_t>::max()));
    assert(!Read(ram.data(), 0x83fffffd));
    assert(!Read(ram.data(), 0xf0003ffd));

    R5900Context ctx{};
    ctx.r[11] = _mm_set_epi32(0, 0, 0, 0xaaaa0280);
    ctx.r[29] = _mm_set_epi32(0, 0, 0, 0xf0000024);
    const auto extent = ReadUploadExtent(ram.data(), &ctx);
    assert(extent.width == 640 && extent.height == 0xcd);
    ps2SetScratchpadHostPtr(nullptr);
    assert(!ReadUploadExtent(ram.data(), &ctx).height);
    constexpr uint64_t tex = (uint64_t{0x1f40} << 37) | (uint64_t{0x13} << 20) | 0x28c0;
    ctx.r[5] = _mm_set_epi32(-1, -1, tex >> 32, uint32_t(tex));
    const auto texture = ReadIndexedTexture(&ctx);
    assert(texture.textureBase == 0x28c0 && texture.paletteBase == 0x1f40 && texture.format == 0x13);

    Trace sample;
    FILE* output = std::tmpfile();
    assert(output);
    sample.Record(output, "shape-draw", "01234567", "fixture");
    sample.Record(output, "submit", "01234567", "fixture");
    constexpr unsigned frames = 64;
    std::thread host([&] {
        for (unsigned frame = 0; frame < frames; ++frame)
            sample.Record(output, "present", "?", "size=640x448");
    });
    for (unsigned frame = 0; frame < frames; ++frame)
        sample.Record(output, "submit", "01234567", "fixture");
    host.join();

    std::rewind(output);
    char line[160];
    unsigned submits = 0;
    unsigned presents = 0;
    for (unsigned sequence = 1; sequence <= 2 + 2 * frames; ++sequence) {
        assert(std::fgets(line, sizeof(line), output));
        const std::string_view record(line);
        if (record.find("event=submit") != std::string_view::npos) ++submits;
        assert(record.starts_with("[ui-coverage] seq=" + std::to_string(sequence) +
                                  " submit=" + std::to_string(submits) + " "));
        if (record.find("event=present") != std::string_view::npos) {
            ++presents;
            assert(record.ends_with("size=640x448 frame=" + std::to_string(presents) + "\n"));
        }
    }
    assert(submits == frames + 1);
    assert(presents == frames);
    assert(!std::fgets(line, sizeof(line), output));
    std::fclose(output);
}
