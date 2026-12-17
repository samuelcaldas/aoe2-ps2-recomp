#pragma once
// Decodes one SLP 2.0N frame (as relocated in guest memory) into an IndexedImage.
// Command lengths follow the guest's skip walker 0x181E40 (owner decomp commit
// 84f354ff0, src/trade/trade_action_stream_opcodes.cpp). Pixel semantics follow the SLP
// 2.0N format and are verified at runtime by diffing against the guest's own span loop.

#include <aoe2/renderer/map_draw_list.hpp>

#include <cstdint>
#include <memory>
#include <span>

namespace aoe2::renderer {

/// A frame as the guest span loop 0x17E350 addresses it (read from its MIPS, gp 0x4EA7C0):
/// a0 = frame base, t2 = outline table offset (2 bytes per row: u8 left, u8 right),
/// t1 = command table offset (one entry per row of D_004E3088 = 2 or 4 bytes, an
/// offset from the frame base plus D_004E3084 (gp-0x773C), the stream bias set by 0x1820C0).
struct SlpFrameLocation {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t base = 0;                 // a0
    uint32_t outline_offset = 0;       // t2
    uint32_t command_offset = 0;       // t1
    uint32_t command_entry_size = 4;   // D_004E3088: 2 (u16) or 4 (u32)
    uint32_t stream_bias = 0;          // D_004E3084 (0x1820C0), added to every row offset
};

struct DecodedSlpFrame {
    std::shared_ptr<const IndexedImage> image;
    uint32_t unsupported_commands = 0;  // extended 0x?E control commands left transparent
};

/// Throws std::out_of_range for reads outside memory and std::runtime_error for
/// rows that overrun the frame width or lack an end-of-row command.
DecodedSlpFrame DecodeSlpFrame(std::span<const uint8_t> memory, const SlpFrameLocation& location);

}  // namespace aoe2::renderer
