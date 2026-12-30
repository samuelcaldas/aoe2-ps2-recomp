// Native file service boundary: the statically linked Sony file library (sceOpen, sceClose, ...).
// The guest library talks to the IOP FILEIO service over SIF RPC, which the runtime does not serve, and
// it retries that connection forever. The game uses it to load the save module by name, so without
// these overrides "Save > OK" never ends. Only the five calls the game makes are routed, to the
// runtime's virtual file system; they complete at once, as the synchronous originals do.
#include "game_overrides.h"
#include "ps2_runtime.h"
#include "ps2_stubs.h"

#include <array>
#include <cstdint>
#include <iostream>

namespace {

template <PS2Runtime::RecompiledFunction Service>
void CallAndReturn(uint8_t* rdram, R5900Context* context, PS2Runtime* runtime) {
    Service(rdram, context, runtime);
    context->pc = getRegU32(context, 31);
}

struct FileIoEntry {
    uint32_t address;
    PS2Runtime::RecompiledFunction handler;
};

const std::array<FileIoEntry, 5> kFileIoEntries = {{
    {0x00108D38u, &CallAndReturn<&ps2_stubs::sceOpen>},
    {0x00108FC0u, &CallAndReturn<&ps2_stubs::sceClose>},
    {0x00109140u, &CallAndReturn<&ps2_stubs::sceLseek>},
    {0x00109378u, &CallAndReturn<&ps2_stubs::sceRead>},
    {0x001095E8u, &CallAndReturn<&ps2_stubs::sceWrite>},
}};

void InstallNativeFileIo(PS2Runtime& runtime) {
    std::size_t installed = 0;
    for (const auto& entry : kFileIoEntries) {
        if (!runtime.hasFunction(entry.address)) continue;
        if (runtime.replaceFunction(entry.address, entry.handler)) ++installed;
    }
    std::cout << "[aoe2] native file service: installed " << installed << "/" << kFileIoEntries.size()
              << " functions\n";
}

}  // namespace

PS2_REGISTER_GAME_OVERRIDE("aoe2 native file service", "AOK.ELF", 0, 0, InstallNativeFileIo)
