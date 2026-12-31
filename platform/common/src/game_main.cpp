#include "runtime/log_sink.h"
#include <exception>
#include <string>
#if defined(__SWITCH__)
#include <switch.h>
extern "C" void switch_early_terminate(void) noexcept;
#endif
// Runner behavior adapted from the pinned PS2Recomp runner (GPL-3.0).
#include "game_entry.hpp"
#include "startup_check.hpp"
#include "runtime/host_error_screen.h"
#include <aoe2/runtime/deci2_runtime_session.hpp>
#if defined(AOE2_EXPERIMENTAL_MAP_VIEW)
#include <aoe2/game_hooks/map_view_session.hpp>
#endif
#include "ps2_runtime.h"
#include "../../game_hooks/src/map_gpu_strict.hpp"
#if defined(__SWITCH__)
#include <switch.h>
#include <aoe2/platform/switch/cpu_clock.hpp>
#include <aoe2/platform/switch/switch_platform.hpp>
#endif
#ifdef _DEBUG
#include "ps2_log.h"
#endif

#include <iostream>
#include <filesystem>
#include <stdexcept>

namespace {
// The game reads sectors by their real disc LBN, which only a disc image can
// resolve; the extracted CD root covers file-name lookups only.
void use_disc_image(const std::filesystem::path& image) {
    if (image.empty()) return;
    PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
    paths.cdImage = image;
    PS2Runtime::setIoPaths(paths);
    std::cerr << "[main] disc image: " << image.string() << '\n';
}

#if defined(__SWITCH__)
void log_memory_use(const char* stage) {
    const auto line = aoe2::platform::switch_env::DescribeMemoryUse(stage);
    LogSink::DebugOut(line.c_str(), line.size());
}
#endif

void require_supported_presentation() {
    using namespace aoe2::game_hooks::map_gpu;
    if (!strict_requested()) return;

    constexpr auto reason = "GPU menus unavailable; GPU HUD unavailable";
    strict_failure(reason);
    throw std::runtime_error(reason);
}

// Only where a player has no terminal: a missing file would otherwise just close the app.
void stop_on_startup_problem(const std::filesystem::path& elf) {
#if !defined(__SWITCH__)
    if (!HostErrorScreen::Enabled()) return;
    const std::string problem = aoe2::platform::FindStartupProblem(elf);
    if (problem.empty()) return;
    InitWindow(1280, 720, "Age of Empires II");
    std::cerr << "[main] cannot start: " << problem << '\n';
    HostErrorScreen::Show(problem);
    CloseWindow();
    throw std::runtime_error(problem);
#else
    (void)elf;
#endif
}

[[noreturn]] void run_game(const std::filesystem::path& path, const std::filesystem::path& disc_image) {
#if defined(__SWITCH__)
    LogSink::DebugOut("[aoe2-switch] run_game START\n", 29);
    log_memory_use("run_game START");
#endif
    stop_on_startup_problem(path);
    require_supported_presentation();
    PS2Runtime runtime;
#if defined(__SWITCH__)
    LogSink::DebugOut("[aoe2-switch] PS2Runtime constructed\n", 37);
    log_memory_use("PS2Runtime constructed");
#endif
    aoe2::runtime::Deci2RuntimeSession tty(runtime);
    if (!runtime.initialize(aoe2::platform::game_window_title(path).c_str()))
        throw std::runtime_error("Failed to initialize PS2 runtime");
#if defined(__SWITCH__)
    LogSink::DebugOut("[aoe2-switch] PS2Runtime initialized\n", 37);
#endif
    tty.reset();
    if (!runtime.loadELF(path.string())) throw std::runtime_error("Failed to load ELF: " + path.string());
#if defined(__SWITCH__)
    // loadELF derives all I/O roots from the ELF; restore the user-facing SD
    // card root after that setup so both ports remain persistent across runs.
    {
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.mcRoot = "sdmc:/switch/aoe2/mc0";
        PS2Runtime::setIoPaths(paths);
        std::cerr << "[switch-storage] active mc0=" << paths.mcRoot.string()
                  << " mc1=sdmc:/switch/aoe2/mc1\n";
    }
    LogSink::DebugOut("[aoe2-switch] PS2Runtime ELF loaded\n", 36);
#endif
    // ELF loading makes runtime.ini settings available.
#if defined(__SWITCH__)
    aoe2::platform::switch_env::CpuClock::Instance().Hold(
        aoe2::platform::switch_env::CpuClockFromSetting(RuntimeSettings::Get("AOE2_SWITCH_CPU_MHZ")));
#endif
    require_supported_presentation();
    if (RuntimeSettings::Get("AOE2_GPU_UI") == "1") {
#if !defined(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS) || !defined(AOE2_HAS_GLES)
        throw std::runtime_error("AOE2_GPU_UI requires the experimental native GLES build");
#elif !defined(__SWITCH__)
        if (RuntimeSettings::Get("AOE2_MAP_GPU") != "1")
            throw std::runtime_error("AOE2_GPU_UI requires AOE2_MAP_GPU=1 to activate the desktop native presenter");
#endif
    }
#if defined(AOE2_EXPERIMENTAL_MAP_VIEW)
    aoe2::game_hooks::MapViewSession map_view_session(runtime);
#endif
    auto image = disc_image;
    if (image.empty()) {
        const auto adjacent = path.parent_path() / "aoe2.iso";
        if (std::filesystem::is_regular_file(adjacent)) image = adjacent;
    }
    use_disc_image(image);
#if defined(__SWITCH__)
    LogSink::DebugOut("[aoe2-switch] calling runtime.run()\n", 36);
    log_memory_use("calling runtime.run()");
#endif
    runtime.run();
#if defined(AOE2_EXPERIMENTAL_MAP_VIEW)
    map_view_session.Close();
#endif
    tty.verify_output();
    tty.close();
#if defined(__SWITCH__)
    aoe2::platform::switch_env::CpuClock::Instance().Release();
#endif
#ifdef _DEBUG
    ps2_log::print_saved_location();
#endif
    aoe2::platform::finish_game_process(HostErrorScreen::Reason().empty() ? 0 : 1);
}
}

int main(int count, char* arguments[]) {
  // First, so every later message (including the storage setup below) reaches LogSink and the session log.
  aoe2::platform::initialize_game_logging();
#if defined(__SWITCH__)
    LogSink::DebugOut("[aoe2-switch] Entering main() BEFORE EVERYTHING\n", 48);
    std::set_terminate(switch_early_terminate);
    aoe2::platform::switch_env::SwitchPlatform::Instance().Initialize(count, arguments);
    if (!LogSink::Instance().EnableHistory("sdmc:/switch/aoe2/logs"))
        std::cerr << "[switch-storage] could not open session log\n";
    LogSink::DebugOut("[aoe2-switch] SwitchPlatform initialized.\n", 42);
    {
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.mcRoot = "sdmc:/switch/aoe2/mc0";
        std::error_code ec;
        std::filesystem::create_directories(paths.mcRoot, ec);
        if (!ec) std::filesystem::create_directories("sdmc:/switch/aoe2/mc1", ec);
        if (ec) {
            std::cerr << "[switch-storage] failed to create memory card directory: " << ec.message() << '\n';
            LogSink::DebugOut("[aoe2-switch] memory card directory creation failed\n", 51);
            aoe2::platform::switch_env::SwitchPlatform::Instance().Shutdown();
            aoe2::platform::finish_game_process(1);
        }
        PS2Runtime::setIoPaths(paths);
        std::cerr << "[switch-storage] mc0=" << paths.mcRoot.string()
                  << " mc1=sdmc:/switch/aoe2/mc1\n";
    }
#endif
#if defined(__ANDROID__)
    // The game folder is readable over USB; Android's own log is not kept for long.
    if (!LogSink::Instance().EnableHistory(aoe2::platform::game_path(count, arguments).parent_path() / "logs"))
        std::cerr << "[main] could not open session log\n";
#endif
    try {
        run_game(aoe2::platform::game_path(count, arguments), aoe2::platform::disc_image_path(count, arguments));
    } catch (const std::exception& error) {
        std::cerr << "[main] fatal exception: " << error.what() << '\n';
    } catch (...) {
        std::cerr << "[main] fatal exception: unknown\n";
    }
#if defined(__SWITCH__)
    aoe2::platform::switch_env::CpuClock::Instance().Release();
    aoe2::platform::switch_env::SwitchPlatform::Instance().Shutdown();
#endif
    aoe2::platform::finish_game_process(1);
}
