#pragma once

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <span>

namespace aoe2::game_hooks::ui_coverage {

inline bool Enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("AOE2_UI_COVERAGE_TRACE");
        return value && std::string_view(value) == "1";
    }();
    return enabled;
}

inline std::span<const uint8_t> ReadBytes(const uint8_t* ram, uint32_t base, uint32_t offset, size_t count) {
    if (!base) return {};

    const bool scratch = ps2IsScratchpadAddress(base);
    uint32_t address = base;
    if (scratch) {
        address = ps2ScratchpadOffset(base);
        ram = ps2GetScratchpadHostPtr();
    } else if (Ps2IsUncachedRamMirrorAddress(base)) {
        address = base & PS2_RAM_MASK;
    } else if (Ps2IsKseg01Address(base)) {
        address = Ps2DirectMappedPhysicalAddress(base);
    }

    const auto size = scratch ? PS2_SCRATCHPAD_SIZE : PS2_RAM_SIZE;
    // Check the full field within its original region, with no wrapping or MMIO access.
    if (!ram || uint64_t{address} + offset + count > size) return {};
    return {ram + address + offset, count};
}

template<class T = uint32_t>
std::optional<T> Read(const uint8_t* ram, uint32_t base, uint32_t offset = 0) {
    const auto bytes = ReadBytes(ram, base, offset, sizeof(T));
    if (bytes.empty()) return std::nullopt;
    T value;
    std::memcpy(&value, bytes.data(), sizeof(T));
    return value;
}

inline std::string Field(std::optional<uint32_t> value, const char* format = "%08x") {
    if (!value) return "?";
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), format, *value);
    return buffer;
}

struct UploadExtent {
    uint32_t width;
    std::optional<uint16_t> height;
};

inline UploadExtent ReadUploadExtent(const uint8_t* ram, const R5900Context* ctx) {
    return {getRegU32(ctx, 11) & 0xffff, Read<uint16_t>(ram, getRegU32(ctx, 29))};
}

struct IndexedTexture {
    uint32_t textureBase;
    uint32_t paletteBase;
    uint32_t format;
};

inline IndexedTexture ReadIndexedTexture(const R5900Context* ctx) {
    const uint64_t tex = GPR_U64(ctx, 5);
    return {unsigned(tex & 0x3fff), unsigned((tex >> 37) & 0x3fff), unsigned((tex >> 20) & 0x3f)};
}

class Trace {
public:
    // Both guest and host records use this lock so line order matches sequence order.
    void Record(FILE* output, std::string_view event, const char* ra, const char* details) {
        std::lock_guard lock(m_mutex);
        if (event == "submit") ++m_submit;
        char frame[32] = "";
        if (event == "present") std::snprintf(frame, sizeof(frame), " frame=%llu", ++m_present);
        std::fprintf(output, "[ui-coverage] seq=%llu submit=%llu event=%.*s ra=%s %s%s\n",
                     ++m_sequence, m_submit, static_cast<int>(event.size()), event.data(), ra, details, frame);
    }

private:
    std::mutex m_mutex;
    unsigned long long m_sequence = 0;
    unsigned long long m_submit = 0;
    unsigned long long m_present = 0;
};

inline Trace trace;

template<class... Args>
void Record(const char* event, const R5900Context* ctx, const char* fields, Args... args) {
    char details[512];
    std::snprintf(details, sizeof(details), fields, args...);
    const auto ra = Field(ctx ? std::optional{getRegU32(ctx, 31)} : std::nullopt);
    trace.Record(stderr, event, ra.c_str(), details);
}

} // namespace aoe2::game_hooks::ui_coverage
