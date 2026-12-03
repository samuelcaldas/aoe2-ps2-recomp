#include <aoe2/renderer/slp_frame_decoder.hpp>

#include <stdexcept>
#include <vector>

namespace aoe2::renderer {
namespace {

constexpr uint32_t kMaxRowCommands = 4096;  // guards against runaway streams

class GuestReader {
public:
    explicit GuestReader(std::span<const uint8_t> memory) : memory_(memory) {}
    uint8_t Byte(uint32_t address) const {
        if (address >= memory_.size()) throw std::out_of_range("slp: read outside guest memory");
        return memory_[address];
    }
    uint16_t Half(uint32_t address) const { return uint16_t(Byte(address) | Byte(address + 1) << 8); }
    uint32_t Word(uint32_t address) const { return uint32_t(Half(address)) | uint32_t(Half(address + 2)) << 16; }

private:
    std::span<const uint8_t> memory_;
};

// Decodes the commands of one row into indices/classes starting at its left edge.
class RowDecoder {
public:
    RowDecoder(const GuestReader& reader, uint32_t cursor, uint32_t row_start, uint32_t width,
               std::vector<uint8_t>& indices, std::vector<TexelClass>& classes)
        : reader_(reader), cursor_(cursor), row_start_(row_start), width_(width),
          indices_(indices), classes_(classes) {}

    // Returns the number of unsupported commands; throws on malformed rows.
    uint32_t Run(uint32_t left) {
        x_ = left;
        for (uint32_t step = 0; step < kMaxRowCommands; ++step)
            if (!Step()) return unsupported_;
        throw std::runtime_error("slp: row without end command");
    }

private:
    uint8_t Next() { return reader_.Byte(cursor_++); }

    // Counts packed in the high nibble, or in the next byte when that nibble is zero.
    uint32_t NibbleCount(uint8_t command) {
        const uint32_t count = command >> 4;
        return count ? count : Next();
    }

    uint32_t BigCount(uint8_t command) { return uint32_t(command & 0xF0) << 4 | Next(); }

    void Put(TexelClass texel_class, uint8_t index) {
        if (x_ >= width_) throw std::runtime_error("slp: row overruns frame width");
        indices_[row_start_ + x_] = index;
        classes_[row_start_ + x_] = texel_class;
        ++x_;
    }

    void Copy(uint32_t count, TexelClass texel_class) { while (count--) Put(texel_class, Next()); }
    void Repeat(uint32_t count, TexelClass texel_class, uint8_t index) { while (count--) Put(texel_class, index); }
    void Skip(uint32_t count) {
        x_ += count;
        if (x_ > width_) throw std::runtime_error("slp: skip overruns frame width");
    }

    bool Step() {
        const uint8_t command = Next();
        switch (command & 0x0F) {
        case 0x0: case 0x4: case 0x8: case 0xC: Copy(command >> 2, TexelClass::Opaque); return true;
        case 0x1: case 0x5: case 0x9: case 0xD: Skip(command >> 2); return true;
        case 0x2: Copy(BigCount(command), TexelClass::Opaque); return true;
        case 0x3: Skip(BigCount(command)); return true;
        case 0x6: Copy(NibbleCount(command), TexelClass::PlayerColor); return true;
        case 0x7: { const uint32_t n = NibbleCount(command); Repeat(n, TexelClass::Opaque, Next()); return true; }
        case 0xA: { const uint32_t n = NibbleCount(command); Repeat(n, TexelClass::PlayerColor, Next()); return true; }
        case 0xB: Repeat(NibbleCount(command), TexelClass::Shadow, 0); return true;
        case 0xE: Extended(command); return true;
        default: return false;  // 0x0F ends the row
        }
    }

    void Extended(uint8_t command) {
        switch (command >> 4) {
        case 0x4: case 0x6: Repeat(1, TexelClass::Outline, 0); return;
        case 0x5: case 0x7: Repeat(Next(), TexelClass::Outline, 0); return;
        case 0x8: { const uint32_t n = Next(); cursor_ += n; ++unsupported_; return; }  // length per 0x181E40
        default: ++unsupported_; return;  // 0x0E..0x3E: conditional/mirror control for the next command
        }
    }

    const GuestReader& reader_;
    uint32_t cursor_;
    uint32_t row_start_;
    uint32_t width_;
    std::vector<uint8_t>& indices_;
    std::vector<TexelClass>& classes_;
    uint32_t x_ = 0;
    uint32_t unsupported_ = 0;
};

}  // namespace

namespace {

uint32_t RowStream(const GuestReader& reader, const SlpFrameLocation& location, uint32_t row) {
    const uint32_t entry = location.base + location.command_offset + row * location.command_entry_size;
    const uint32_t offset = location.command_entry_size == 2 ? reader.Half(entry) : reader.Word(entry);
    return location.base + location.stream_bias + offset;
}

}  // namespace

DecodedSlpFrame DecodeSlpFrame(std::span<const uint8_t> memory, const SlpFrameLocation& location) {
    if (location.width == 0 || location.height == 0 || location.width > 4096 || location.height > 4096)
        throw std::invalid_argument("slp: invalid frame extent");
    if (location.command_entry_size != 2 && location.command_entry_size != 4)
        throw std::invalid_argument("slp: command entry size must be 2 or 4");
    const GuestReader reader(memory);
    const size_t texels = size_t(location.width) * location.height;
    std::vector<uint8_t> indices(texels, 0);
    std::vector<TexelClass> classes(texels, TexelClass::Transparent);
    uint32_t unsupported = 0;
    for (uint32_t row = 0; row < location.height; ++row) {
        const uint8_t left = reader.Byte(location.base + location.outline_offset + row * 2);
        const uint32_t cursor = RowStream(reader, location, row);
        RowDecoder decoder(reader, cursor, row * location.width, location.width, indices, classes);
        unsupported += decoder.Run(left);
    }
    auto image = std::make_shared<IndexedImage>(location.width, location.height, std::move(indices),
                                                std::move(classes));
    return {std::move(image), unsupported};
}

}  // namespace aoe2::renderer
