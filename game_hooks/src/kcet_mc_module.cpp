// Native memory-card boundary: the statically linked Sony libmc (sceMc*).
// The guest library talks to the IOP mcserv over SIF RPC; the emulated IOP has no
// card device (GetInfo returns -11), so the boot stays on the memory card screen.
// These entry points are routed to our fully native host-backed memory card model
// (aoe2::mc::NativeHostMemoryCard), persisting directly into files and folders in mc0/mc1.
// sceMcInit stays on the guest code on purpose: it creates the library semaphore and binds
// the RPC, and every guest sceMc* entry polls that semaphore first (without it they return -200).
#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/runtime_settings.h"
#include "native_input_module_support.hpp"
#include <aoe2/mc/native_host_mc.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>

namespace {

class DirectRdramAccess final : public aoe2::runtime::GuestAccess {
public:
    explicit DirectRdramAccess(uint8_t* rdram) : rdram_(rdram) {}

    uint8_t Load8(uint32_t address) override { return rdram_[address & 0x01FFFFFF]; }
    uint16_t Load16(uint32_t address) override {
        uint16_t val;
        std::memcpy(&val, &rdram_[address & 0x01FFFFFF], 2);
        return val;
    }
    uint32_t Load32(uint32_t address) override {
        uint32_t val;
        std::memcpy(&val, &rdram_[address & 0x01FFFFFF], 4);
        return val;
    }
    void Store8(uint32_t address, uint8_t value) override { rdram_[address & 0x01FFFFFF] = value; }
    void Store16(uint32_t address, uint16_t value) override {
        std::memcpy(&rdram_[address & 0x01FFFFFF], &value, 2);
    }
    void Store32(uint32_t address, uint32_t value) override {
        std::memcpy(&rdram_[address & 0x01FFFFFF], &value, 4);
    }
    void ReadBytes(uint32_t address, uint8_t* out, std::size_t count) override {
        std::memcpy(out, &rdram_[address & 0x01FFFFFF], count);
    }
    void WriteBytes(uint32_t address, const uint8_t* in, std::size_t count) override {
        std::memcpy(&rdram_[address & 0x01FFFFFF], in, count);
    }
    void ReportAssertion(std::string_view, int, std::string_view) override {}

private:
    uint8_t* rdram_{nullptr};
};

std::string ReadGuestString(uint8_t* rdram, uint32_t addr, std::size_t max_len = 1024) {
    if (addr == 0 || !rdram) return {};
    std::string str;
    for (std::size_t i = 0; i < max_len; ++i) {
        const char c = static_cast<char>(rdram[(addr + i) & 0x01FFFFFF]);
        if (c == '\0') break;
        str.push_back(c);
    }
    return str;
}

void FinishCall(R5900Context* ctx, int32_t return_val = 0) {
    setReturnS32(ctx, return_val);
    ctx->pc = getRegU32(ctx, 31);
}

void NativeSceMcGetInfo(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const uint32_t type_ptr = getRegU32(ctx, 6);
    const uint32_t free_ptr = getRegU32(ctx, 7);
    // The translated libmc call seam exposes this output pointer in t0.
    const uint32_t formatted_ptr = getRegU32(ctx, 8);
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcGetInfo(port, slot, type_ptr, free_ptr, formatted_ptr, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcSync(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t mode = static_cast<int32_t>(getRegU32(ctx, 4));
    const uint32_t cmd_ptr = getRegU32(ctx, 5);
    const uint32_t result_ptr = getRegU32(ctx, 6);
    const int32_t res = aoe2::mc::NativeHostMemoryCard::Instance().SceMcSync(mode, cmd_ptr, result_ptr, mem);
    FinishCall(ctx, res);
}

void NativeSceMcGetDir(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    const uint32_t mode = getRegU32(ctx, 7);
    const int32_t max_entries = static_cast<int32_t>(getRegU32(ctx, 8));
    const uint32_t table_guest_addr = getRegU32(ctx, 9);
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcGetDir(port, slot, path, mode, max_entries, table_guest_addr, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcOpen(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    const uint32_t flags = getRegU32(ctx, 7);
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcOpen(port, slot, path, flags, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcClose(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcClose(fd);
    FinishCall(ctx, 0);
}

void NativeSceMcSeek(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t offset = static_cast<int32_t>(getRegU32(ctx, 5));
    const int32_t whence = static_cast<int32_t>(getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcSeek(fd, offset, whence);
    FinishCall(ctx, 0);
}

void NativeSceMcRead(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
    const uint32_t buffer_guest_addr = getRegU32(ctx, 5);
    const int32_t size = static_cast<int32_t>(getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcRead(fd, buffer_guest_addr, size, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcWrite(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
    const uint32_t buffer_guest_addr = getRegU32(ctx, 5);
    const int32_t size = static_cast<int32_t>(getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcWrite(fd, buffer_guest_addr, size, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcFlush(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcFlush(fd);
    FinishCall(ctx, 0);
}

void NativeSceMcMkdir(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcMkdir(port, slot, path);
    FinishCall(ctx, 0);
}

void NativeSceMcChdir(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    const uint32_t current_dir_ptr = getRegU32(ctx, 7);
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcChdir(port, slot, path, current_dir_ptr, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcSetFileInfo(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    DirectRdramAccess mem(rdram);
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    const uint32_t info_guest_addr = getRegU32(ctx, 7);
    const uint32_t flags = getRegU32(ctx, 8);
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcSetFileInfo(port, slot, path, info_guest_addr, flags, mem);
    FinishCall(ctx, 0);
}

void NativeSceMcDelete(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcDelete(port, slot, path);
    FinishCall(ctx, 0);
}

void NativeSceMcFormat(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcFormat(port, slot);
    FinishCall(ctx, 0);
}

void NativeSceMcUnformat(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcUnformat(port, slot);
    FinishCall(ctx, 0);
}

void NativeSceMcGetEntSpace(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string path = ReadGuestString(rdram, getRegU32(ctx, 6));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcGetEntSpace(port, slot, path);
    FinishCall(ctx, 0);
}

void NativeSceMcRename(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
    const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
    const std::string old_path = ReadGuestString(rdram, getRegU32(ctx, 6));
    const std::string new_path = ReadGuestString(rdram, getRegU32(ctx, 7));
    aoe2::mc::NativeHostMemoryCard::Instance().SceMcRename(port, slot, old_path, new_path);
    FinishCall(ctx, 0);
}

struct LibmcEntry {
    uint32_t address;
    PS2Runtime::RecompiledFunction handler;
    const char* name;
};

const std::array<LibmcEntry, 17> kEntries = {{
    {0x00110A78, &NativeSceMcGetInfo, "sceMcGetInfo"},
    {0x00110940, &NativeSceMcSync, "sceMcSync"},
    {0x00110C00, &NativeSceMcGetDir, "sceMcGetDir"},
    {0x001102A0, &NativeSceMcOpen, "sceMcOpen"},
    {0x00110410, &NativeSceMcClose, "sceMcClose"},
    {0x001104C8, &NativeSceMcSeek, "sceMcSeek"},
    {0x00110630, &NativeSceMcRead, "sceMcRead"},
    {0x00110750, &NativeSceMcWrite, "sceMcWrite"},
    {0x00111120, &NativeSceMcFlush, "sceMcFlush"},
    {0x001103D8, &NativeSceMcMkdir, "sceMcMkdir"},
    {0x00110DE0, &NativeSceMcChdir, "sceMcChdir"},
    {0x001111D8, &NativeSceMcSetFileInfo, "sceMcSetFileInfo"},
    {0x00110FF8, &NativeSceMcDelete, "sceMcDelete"},
    {0x00110F30, &NativeSceMcFormat, "sceMcFormat"},
    {0x00111518, &NativeSceMcUnformat, "sceMcUnformat"},
    {0x001115E0, &NativeSceMcGetEntSpace, "sceMcGetEntSpace"},
    {0x001113B0, &NativeSceMcRename, "sceMcRename"},
}};

// Opt-in libmc trace (AOE2_MC_TRACE=1 in runtime.ini): one line per native call with the
// argument registers and the path captured before the handler, v0 after it, and for GetInfo/Sync the
// values written to guest outputs (read only for addresses inside EE RAM).
constexpr uint32_t kTraceRamBytes = 32u * 1024u * 1024u;
constexpr unsigned kTraceLineLimit = 200;
unsigned g_trace_lines = 0;

std::string TraceWord(uint8_t* rdram, uint32_t address) {
    if (address == 0 || address >= kTraceRamBytes - 4u) return "-";
    uint32_t value;
    std::memcpy(&value, &rdram[address], 4);
    return std::to_string(static_cast<int32_t>(value));
}

bool TakesPath(const std::string& name) {
    static constexpr std::array<const char*, 8> kPathCalls = {"sceMcGetDir", "sceMcOpen",  "sceMcMkdir",       "sceMcChdir",
                                                              "sceMcDelete", "sceMcRename", "sceMcGetEntSpace", "sceMcSetFileInfo"};
    return std::find(kPathCalls.begin(), kPathCalls.end(), name) != kPathCalls.end();
}

void TraceOutputs(const std::string& name, uint8_t* rdram, const uint32_t (&args)[6]) {
    if (name == "sceMcGetInfo")
        std::cout << " type=" << TraceWord(rdram, args[2]) << " free=" << TraceWord(rdram, args[3])
                  << " format=" << TraceWord(rdram, args[4]);
    if (name == "sceMcSync")
        std::cout << " cmd=" << TraceWord(rdram, args[1]) << " result=" << TraceWord(rdram, args[2]);
}

template <std::size_t Index>
void TracedEntry(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const LibmcEntry& entry = kEntries[Index];
    const uint32_t args[6] = {getRegU32(ctx, 4), getRegU32(ctx, 5), getRegU32(ctx, 6),
                              getRegU32(ctx, 7), getRegU32(ctx, 8), getRegU32(ctx, 9)};
    const std::string path = TakesPath(entry.name) ? " path=\"" + ReadGuestString(rdram, args[2]) + "\"" : "";
    entry.handler(rdram, ctx, runtime);
    if (g_trace_lines >= kTraceLineLimit) return;
    ++g_trace_lines;
    std::cout << "[mc-trace] " << entry.name << " a0=" << args[0] << " a1=" << args[1] << std::hex
              << " a2=0x" << args[2] << " a3=0x" << args[3] << " t0=0x" << args[4] << std::dec
              << " -> v0=" << static_cast<int32_t>(getRegU32(ctx, 2));
    TraceOutputs(entry.name, rdram, args);
    std::cout << path;
    std::cout << '\n';
}

template <std::size_t... Index>
constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(Index)> MakeTraced(std::index_sequence<Index...>) {
    return {&TracedEntry<Index>...};
}

const auto kTracedEntries = MakeTraced(std::make_index_sequence<kEntries.size()>{});

bool TraceEnabled() {
    const auto value = RuntimeSettings::Get("AOE2_MC_TRACE");
    return value && *value == "1";
}

void InstallNativeMc(PS2Runtime& runtime) {
    const auto switches = aoe2::game_hooks::native_input::ReadSwitches();
    if (!switches.Enabled("memory_card")) {
        std::cout << "[aoe2] native libmc: off\n";
        return;
    }

    // The native card model defaults to relative `mc0`/`mc1` directories.
    // That is the process working directory, which is not necessarily the
    // configured game storage directory (on Switch it must be beside the ELF
    // under sdmc:/switch/aoe2). Keep the libmc backend on the same paths used
    // by the rest of the runtime.
    const auto& io_paths = PS2Runtime::getIoPaths();
    const auto mc0_root = io_paths.mcRoot.empty() ? io_paths.elfDirectory / "mc0" : io_paths.mcRoot;
    const auto mc1_root = mc0_root.parent_path() / "mc1";
    auto& memory_cards = aoe2::mc::NativeHostMemoryCard::Instance();
    memory_cards.SetRootDirectory(0, mc0_root);
    memory_cards.SetRootDirectory(1, mc1_root);
    std::cout << "[aoe2] native libmc roots: mc0=" << mc0_root.string()
              << " mc1=" << mc1_root.string() << '\n';

    const bool trace = TraceEnabled();
    std::size_t installed = 0;
    for (std::size_t i = 0; i < kEntries.size(); ++i) {
        const auto& entry = kEntries[i];
        if (!runtime.hasFunction(entry.address)) continue;
        if (runtime.replaceFunction(entry.address, trace ? kTracedEntries[i] : entry.handler)) ++installed;
    }
    if (trace) std::cout << "[mc-trace] enabled (first " << kTraceLineLimit << " calls)\n";
    std::cout << "[aoe2] native libmc: installed " << installed << "/" << kEntries.size() << " functions\n";
}

}  // namespace

PS2_REGISTER_GAME_OVERRIDE("aoe2 native libmc module", "AOK.ELF", 0, 0, InstallNativeMc)
