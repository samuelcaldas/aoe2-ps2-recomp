#include <aoe2/renderer/slp_frame_decoder.hpp>

#include <iostream>
#include <stdexcept>
#include <vector>

using namespace aoe2::renderer;

namespace {

int g_failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::cerr << __FILE__ << ":" << __LINE__                           \
                      << ": CHECK failed: " << #condition << std::endl;        \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

// Builds guest memory holding one frame: outline table at 0x10, command table at 0x40,
// row streams from 0x80.
struct FrameBuilder {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x200, 0xCC);
    uint32_t width;
    uint32_t next_stream = 0x80;
    uint32_t row = 0;

    explicit FrameBuilder(uint32_t w) : width(w) {}

    void PutHalf(uint32_t at, uint16_t v) { memory[at] = uint8_t(v); memory[at + 1] = uint8_t(v >> 8); }
    void PutWord(uint32_t at, uint32_t v) { PutHalf(at, uint16_t(v)); PutHalf(at + 2, uint16_t(v >> 16)); }

    void Row(uint16_t left, std::vector<uint8_t> stream) {
        PutHalf(0x10 + row * 4, left);
        PutHalf(0x12 + row * 4, 0);
        PutWord(0x40 + row * 4, next_stream);
        for (uint8_t b : stream) memory[next_stream++] = b;
        ++row;
    }

    DecodedSlpFrame Decode() { return DecodeSlpFrame(memory, {width, row, 0x10, 0x40}); }
};

constexpr TexelClass T = TexelClass::Transparent, O = TexelClass::Opaque, P = TexelClass::PlayerColor,
                     S = TexelClass::Shadow, L = TexelClass::Outline;

void CheckRow(const IndexedImage& image, uint32_t y, std::vector<TexelClass> cls, std::vector<uint8_t> idx) {
    for (uint32_t x = 0; x < image.Width(); ++x) {
        CHECK(image.ClassAt(x, y) == cls[x]);
        if (cls[x] == O || cls[x] == P) CHECK(image.IndexAt(x, y) == idx[x]);
    }
}

void TestBasicCommands() {
    FrameBuilder f(8);
    f.Row(1, {0x08, 10, 20, 0x05, 0x27, 30, 0x0F});        // left 1, copy 2, skip 1, fill 2 x 30
    f.Row(0, {0x26, 1, 2, 0x1A, 9, 0x2B, 0x0F});          // player copy 2, player fill 1, shadow 2
    f.Row(0x8000, {});                                     // empty row
    f.Row(2, {0x4E, 0x5E, 2, 0x0F});                       // outline 1, outline span 2
    const DecodedSlpFrame d = f.Decode();
    CHECK(d.unsupported_commands == 0);
    CheckRow(*d.image, 0, {T, O, O, T, O, O, T, T}, {0, 10, 20, 0, 30, 30, 0, 0});
    CheckRow(*d.image, 1, {P, P, P, S, S, T, T, T}, {1, 2, 9, 0, 0, 0, 0, 0});
    CheckRow(*d.image, 2, {T, T, T, T, T, T, T, T}, {});
    CheckRow(*d.image, 3, {T, T, L, L, L, T, T, T}, {});
}

void TestExtendedCountsAndBigCommands() {
    FrameBuilder f(300);
    std::vector<uint8_t> stream{0x13, 0x00};  // big skip 0x100
    stream.push_back(0x02);                   // big copy count 3
    stream.push_back(0x03);
    stream.insert(stream.end(), {7, 8, 9});
    stream.insert(stream.end(), {0x07, 4, 5});  // fill with count in next byte (4) of color 5
    stream.insert(stream.end(), {0x0E, 0x8E, 2, 0xAA, 0xBB, 0x0F});  // control + 0x8E skipping 2 bytes
    f.Row(0, stream);
    const DecodedSlpFrame d = f.Decode();
    CHECK(d.unsupported_commands == 2);
    CHECK(d.image->ClassAt(255, 0) == T && d.image->IndexAt(256, 0) == 7 && d.image->IndexAt(258, 0) == 9);
    CHECK(d.image->ClassAt(259, 0) == O && d.image->IndexAt(262, 0) == 5 && d.image->ClassAt(263, 0) == T);
}

void TestMalformedRowsThrow() {
    bool threw = false;
    FrameBuilder overrun(2);
    overrun.Row(0, {0x0C, 1, 2, 3, 0x0F});  // copy 3 into width 2
    try { overrun.Decode(); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);

    threw = false;
    FrameBuilder outside(4);
    outside.Row(0, {0x0F});
    outside.PutWord(0x40, 0x10000);  // command pointer outside memory
    try { outside.Decode(); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);

    threw = false;
    try { DecodeSlpFrame(std::vector<uint8_t>(16), {0, 1, 0, 0}); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}

}  // namespace

int main() {
    TestBasicCommands();
    TestExtendedCountsAndBigCommands();
    TestMalformedRowsThrow();
    if (g_failures) { std::cerr << g_failures << " failure(s)\n"; return 1; }
    std::cout << "slp_frame_decoder: all tests passed\n";
    return 0;
}
