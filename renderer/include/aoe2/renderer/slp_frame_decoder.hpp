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

/// Where a relocated frame lives in guest memory: per-row outline edges (u16 left,
/// u16 right; left 0x8000 = empty row) and per-row absolute command pointers.
struct SlpFrameLocation {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t outline_table = 0;   // guest address of height * {u16 left, u16 right}
    uint32_t command_table = 0;   // guest address of height * u32 command pointer
};

struct DecodedSlpFrame {
    std::shared_ptr<const IndexedImage> image;
    uint32_t unsupported_commands = 0;  // extended 0x?E control commands left transparent
};

/// Throws std::out_of_range for reads outside memory and std::runtime_error for
/// rows that overrun the frame width or lack an end-of-row command.
DecodedSlpFrame DecodeSlpFrame(std::span<const uint8_t> memory, const SlpFrameLocation& location);

}  // namespace aoe2::renderer
