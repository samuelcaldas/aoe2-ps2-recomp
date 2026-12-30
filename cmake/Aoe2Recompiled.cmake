# Recompiled game targets: the generated code linked against the pinned
# PS2Recomp runtime, which is built from source here so the same build works
# on desktop, Android, and Switch toolchains.
#
#   aoe2_generated_game_code  OBJECT library with every generated unit
#   desktop_runtime_probe     headless init check; never runs guest code
#   aoe2_game                 playable runner (executable, or a shared
#                             library loaded by NativeActivity on Android)

set(GENERATED_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated/SLES-50282")
include("${CMAKE_CURRENT_LIST_DIR}/Aoe2Runtime.cmake")

set(AOE2_GENERATED_UNITY_BATCH 16 CACHE STRING "Generated units per unity translation unit (0 disables unity builds)")
if(NINTENDO_SWITCH AND AOE2_GENERATED_UNITY_BATCH EQUAL 16)
    set(AOE2_GENERATED_UNITY_BATCH 64 CACHE STRING "Generated units per unity translation unit (0 disables unity builds)" FORCE)
endif()
set(AOE2_GENERATED_OPTIMIZATION "-O1" CACHE STRING "Optimization flag for generated code; higher levels multiply compile time")

file(GLOB GENERATED_CPP_SOURCES CONFIGURE_DEPENDS "${GENERATED_SRC_DIR}/*.cpp")
list(LENGTH GENERATED_CPP_SOURCES GENERATED_COUNT)
if(GENERATED_COUNT EQUAL 0)
    message(FATAL_ERROR "No generated sources in ${GENERATED_SRC_DIR}; run tools/run_ps2recomp_pipeline.py")
endif()
message(STATUS "Discovered ${GENERATED_COUNT} generated C++ translation units.")

# register_functions.cpp contains 58k sequential assignment statements. Compiling
# it inside a unity batch under -O1/-O2 causes GCC optimization passes to take hours.
# Compiling it standalone under -O0 takes ~20 seconds.
set_source_files_properties("${GENERATED_SRC_DIR}/register_functions.cpp" PROPERTIES
    SKIP_UNITY_BUILD_INCLUSION TRUE
    COMPILE_OPTIONS "-O0"
)

add_library(aoe2_generated_game_code OBJECT ${GENERATED_CPP_SOURCES})
target_include_directories(aoe2_generated_game_code PRIVATE "${GENERATED_SRC_DIR}")
target_link_libraries(aoe2_generated_game_code PRIVATE aoe2_ps2_runtime)
if(NOT MSVC AND AOE2_GENERATED_OPTIMIZATION)
    target_compile_options(aoe2_generated_game_code PRIVATE "${AOE2_GENERATED_OPTIMIZATION}")
endif()
if(NINTENDO_SWITCH)
    target_compile_options(aoe2_generated_game_code PRIVATE -fexceptions -fasynchronous-unwind-tables -fvisibility=hidden)
endif()

if(AOE2_GENERATED_UNITY_BATCH GREATER 0)
    set_target_properties(aoe2_generated_game_code PROPERTIES
        UNITY_BUILD ON
        UNITY_BUILD_BATCH_SIZE "${AOE2_GENERATED_UNITY_BATCH}"
    )
endif()

# Disc overlays (tools/run_overlay_pipeline.py): one OBJECT library per overlay. Overlays share load
# addresses and generated names embed addresses, so each one force-includes its rename header; their
# register_functions.cpp is skipped because overlay_registration.cpp registers through the overlay API.
# The game's own loader reads each overlay from disc; the id in the loaded header selects the live table.
set(AOE2_OVERLAY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated/overlays")
set(AOE2_OVERLAY_TARGETS "")
option(AOE2_ENABLE_OVERLAYS "Link the recompiled disc overlays when generated/overlays exists" ON)
if(AOE2_ENABLE_OVERLAYS AND EXISTS "${AOE2_OVERLAY_DIR}/overlay_all.cpp")
    file(GLOB overlay_entries LIST_DIRECTORIES true CONFIGURE_DEPENDS "${AOE2_OVERLAY_DIR}/*")
    foreach(overlay_dir IN LISTS overlay_entries)
        if(NOT IS_DIRECTORY "${overlay_dir}")
            continue()
        endif()
        get_filename_component(overlay_name "${overlay_dir}" NAME)
        file(GLOB overlay_sources CONFIGURE_DEPENDS "${overlay_dir}/*.cpp")
        list(FILTER overlay_sources EXCLUDE REGEX "register_functions\\.cpp$")
        add_library(aoe2_overlay_${overlay_name} OBJECT ${overlay_sources})
        target_include_directories(aoe2_overlay_${overlay_name} PRIVATE "${overlay_dir}")
        target_link_libraries(aoe2_overlay_${overlay_name} PRIVATE aoe2_ps2_runtime)
        target_compile_options(aoe2_overlay_${overlay_name} PRIVATE -include "${overlay_dir}/overlay_rename.h")
        if(NINTENDO_SWITCH)
            target_compile_options(aoe2_overlay_${overlay_name} PRIVATE -fvisibility=hidden)
        endif()
        if(NOT MSVC AND AOE2_GENERATED_OPTIMIZATION)
            target_compile_options(aoe2_overlay_${overlay_name} PRIVATE "${AOE2_GENERATED_OPTIMIZATION}")
        endif()
        if(AOE2_GENERATED_UNITY_BATCH GREATER 0)
            set_target_properties(aoe2_overlay_${overlay_name} PROPERTIES
                UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE "${AOE2_GENERATED_UNITY_BATCH}")
        endif()
        list(APPEND AOE2_OVERLAY_TARGETS aoe2_overlay_${overlay_name})
    endforeach()
    add_library(aoe2_overlay_all OBJECT "${AOE2_OVERLAY_DIR}/overlay_all.cpp")
    target_link_libraries(aoe2_overlay_all PRIVATE aoe2_ps2_runtime)
    if(NOT AOE2_MODULAR_OVERLAYS)
        list(APPEND AOE2_OVERLAY_TARGETS aoe2_overlay_all)
    endif()
    if(TARGET aoe2_overlay_dispatch_tests)
        foreach(overlay_target IN LISTS AOE2_OVERLAY_TARGETS)
            target_sources(aoe2_overlay_dispatch_tests PRIVATE $<TARGET_OBJECTS:${overlay_target}>)
        endforeach()
        target_compile_definitions(aoe2_overlay_dispatch_tests PRIVATE AOE2_HAS_RECOMPILED_OVERLAYS=1)
    endif()
    list(LENGTH AOE2_OVERLAY_TARGETS overlay_target_count)
    message(STATUS "Recompiled overlays enabled: ${overlay_target_count} object libraries.")
endif()

if(AOE2_BUILD_DESKTOP_PROBE)
    # DispatchMessage contract against its owned generated original, with the overlay registration applied.
    add_executable(aoe2_message_dispatch_tests tests/cpp/message_dispatch_tests.cpp
        "${GENERATED_SRC_DIR}/FUN_00226630_0x226630.cpp" "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    foreach(overlay_target IN LISTS AOE2_OVERLAY_TARGETS)
        target_sources(aoe2_message_dispatch_tests PRIVATE $<TARGET_OBJECTS:${overlay_target}>)
    endforeach()
    if(NOT AOE2_OVERLAY_TARGETS)
        target_sources(aoe2_message_dispatch_tests PRIVATE game_hooks/src/overlay_stub.cpp)
    endif()
    target_include_directories(aoe2_message_dispatch_tests PRIVATE "${GENERATED_SRC_DIR}")
    target_link_libraries(aoe2_message_dispatch_tests PRIVATE aoe2_ps2_runtime)
    add_test(NAME message_dispatch COMMAND aoe2_message_dispatch_tests)
    set_tests_properties(message_dispatch PROPERTIES TIMEOUT 30)
endif()

function(aoe2_link_recompiled target)
    target_sources(${target} PRIVATE $<TARGET_OBJECTS:aoe2_generated_game_code>)
    foreach(overlay_target IN LISTS AOE2_OVERLAY_TARGETS)
        target_sources(${target} PRIVATE $<TARGET_OBJECTS:${overlay_target}>)
    endforeach()
    target_link_libraries(${target} PRIVATE aoe2_ps2_runtime)
endfunction()

if(AOE2_BUILD_DESKTOP_PROBE)
    add_executable(desktop_runtime_probe platform/desktop/src/desktop_runtime_probe.cpp)
    aoe2_link_recompiled(desktop_runtime_probe)

    # Headless runtime initialization: loads the owned ELF and resolves the entry
    # point against the generated table without executing any guest code.
    add_test(NAME desktop_runtime_probe_init
        COMMAND desktop_runtime_probe
            --elf "${CMAKE_CURRENT_SOURCE_DIR}/game/SLES-50282/AOK.ELF"
            --function-map "${CMAKE_CURRENT_SOURCE_DIR}/analysis/generated/function_map.csv"
    )
    set_tests_properties(desktop_runtime_probe_init PROPERTIES
        PASS_REGULAR_EXPRESSION "runtime initialized: entry point resolved; guest code not executed"
        FAIL_REGULAR_EXPRESSION "\\[probe\\] error"
        TIMEOUT 120
    )
endif()

if(AOE2_BUILD_GAME)
    set(AOE2_RUNNER_MAIN ${AOE2_GAME_RUNNER_SOURCES})
    if(AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT OR AOE2_EXPERIMENTAL_NATIVE_GRAPHICS)
        list(APPEND AOE2_RUNNER_MAIN game_hooks/src/map_view_session.cpp)
    endif()
    if(ANDROID)
        add_library(aoe2_game SHARED ${AOE2_RUNNER_MAIN})
        target_link_options(aoe2_game PRIVATE "-Wl,--undefined=ANativeActivity_onCreate")
    else()
        add_executable(aoe2_game ${AOE2_RUNNER_MAIN})
    endif()
    aoe2_link_recompiled(aoe2_game)
    # Compiled into the executable (not a static library) so the self-registering
    # game override is never dropped by the linker.
    target_sources(aoe2_game PRIVATE
        game_hooks/src/kcet_hook_registry.cpp
        game_hooks/src/kcet_mouse_overrides.cpp
        game_hooks/src/kcet_keyboard.cpp
        game_hooks/src/kcet_net.cpp
        game_hooks/src/kcet_kernel.cpp
        game_hooks/src/kcet_pad_backend.cpp
        game_hooks/src/kcet_pad.cpp
        game_hooks/src/kcet_libpad.cpp
        game_hooks/src/native_input_services.cpp
        game_hooks/src/kcet_mouse_module.cpp
        game_hooks/src/kcet_keyboard_module.cpp
        game_hooks/src/kcet_file_module.cpp
        game_hooks/src/kcet_cdvd_module.cpp
        game_hooks/src/kcet_fileio_module.cpp
        game_hooks/src/kcet_mc_module.cpp
        game_hooks/src/kcet_hd_module.cpp
        game_hooks/src/kcet_gpu_module.cpp
        game_hooks/src/aoe2_shape_trace.cpp
        game_hooks/src/map_draw_capture.cpp
        game_hooks/src/map_gpu_capture.cpp
        game_hooks/src/ui_gpu_capture.cpp
        game_hooks/src/map_gpu_present.cpp
        game_hooks/src/map_gpu_skip_gs.cpp
        game_hooks/src/map_shadow_generation.cpp
        game_hooks/src/entry_point_hook.cpp
    )
    if(AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT OR AOE2_EXPERIMENTAL_NATIVE_GRAPHICS)
        target_sources(aoe2_game PRIVATE
            game_hooks/src/map_view_module.cpp
            game_hooks/src/map_view_observation.cpp)
        target_compile_definitions(aoe2_game PRIVATE AOE2_EXPERIMENTAL_MAP_VIEW=1)
    endif()
    if(AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT)
        target_compile_definitions(aoe2_game PRIVATE AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT=1)
    endif()
    if(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS)
        target_compile_definitions(aoe2_game PRIVATE AOE2_EXPERIMENTAL_NATIVE_GRAPHICS=1)
    endif()
    if(AOE2_MODULAR_OVERLAYS)
        target_sources(aoe2_game PRIVATE game_hooks/src/overlay_modular_dispatcher.cpp)
        target_compile_definitions(aoe2_game PRIVATE AOE2_MODULAR_OVERLAYS=1)
    elseif(NOT AOE2_OVERLAY_TARGETS)
        target_sources(aoe2_game PRIVATE game_hooks/src/overlay_stub.cpp)
    endif()
    if(NOT NINTENDO_SWITCH)
        target_sources(aoe2_game PRIVATE platform/desktop/src/udp_transport.cpp)
    endif()
    if(AOE2_RUNTIME_DIAGNOSTICS)
        target_sources(aoe2_game PRIVATE game_hooks/src/aoe2_diagnostics.cpp game_hooks/src/aoe2_call_trace.cpp)
        set_source_files_properties(game_hooks/src/aoe2_shape_trace.cpp PROPERTIES
            COMPILE_DEFINITIONS AOE2_LEGACY_SHAPE_TRACE=1)
    endif()
    if(NINTENDO_SWITCH)
        target_compile_definitions(aoe2_game PRIVATE AOE2_HAS_GLES=1)
        target_sources(aoe2_game PRIVATE platform/switch/src/switch_compat.c platform/switch/src/switch_early.cpp)
    endif()
    target_link_libraries(aoe2_game PRIVATE aoe2_interfaces)
    if(AOE2_ENABLE_HD_ASSETS)
        target_compile_definitions(aoe2_game PRIVATE AOE2_ENABLE_HD_ASSETS=1)
    endif()
    if(NINTENDO_SWITCH)
        target_link_options(aoe2_game PRIVATE -fuse-ld=lld)
        # Mesa's static GLES/EGL portlibs have cyclic references between the
        # entry points, glapi dispatch, and nouveau backend. Keep them in a
        # rescan group at the final executable link so the devkitPro linker can
        # resolve the full dependency cycle regardless of transitive link order.
        set(CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED TRUE)
        set(CMAKE_CXX_LINK_GROUP_USING_RESCAN
            "LINKER:--start-group" "LINKER:--end-group")
        target_link_libraries(aoe2_game PRIVATE
            "$<LINK_GROUP:RESCAN,EGL,GLESv2,glapi,drm_nouveau,nx>"
        )
    endif()
    if(AOE2_DEFAULT_BOOT_ELF)
        target_compile_definitions(aoe2_game PRIVATE PS2X_DEFAULT_BOOT_ELF="${AOE2_DEFAULT_BOOT_ELF}")
    endif()

    if(NINTENDO_SWITCH)
        # Homebrew package; the runtime boots AOK.ELF and reads the disc from the
        # NRO's directory (sdmc:/switch/aoe2/), so the boot path stays relative.
        # An embedded RomFS (even empty) is required so romfsInit() doesn't fail in Ryujinx HLE.
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/romfs_aoe2")
        nx_generate_nacp(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aoe2_game.nacp"
            NAME "AoE II Recomp" AUTHOR "aoe2-ps2-recomp" VERSION "0.1.0")
        # Icon derived from the owned game by tools/extract_nro_icon.py (git-ignored, never published).
        # Without it the NRO keeps devkitPro's default icon.
        set(AOE2_NRO_ICON "${CMAKE_SOURCE_DIR}/game/switch/icon.jpg" CACHE FILEPATH "256x256 JPEG for the NRO")
        if(EXISTS "${AOE2_NRO_ICON}")
            message(STATUS "NRO icon: ${AOE2_NRO_ICON}")
            nx_create_nro(aoe2_game
                NACP "${CMAKE_CURRENT_BINARY_DIR}/aoe2_game.nacp"
                ROMFS "${CMAKE_CURRENT_BINARY_DIR}/romfs_aoe2"
                ICON "${AOE2_NRO_ICON}")
        else()
            message(STATUS "NRO icon: devkitPro default (${AOE2_NRO_ICON} not found)")
            nx_create_nro(aoe2_game
                NACP "${CMAKE_CURRENT_BINARY_DIR}/aoe2_game.nacp"
                ROMFS "${CMAKE_CURRENT_BINARY_DIR}/romfs_aoe2")
        endif()

        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_custom_command(TARGET aoe2_game POST_BUILD
            COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/check_tls_alignment.py" "$<TARGET_FILE:aoe2_game>"
            VERBATIM)
        if(CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_STRIP)
            add_custom_command(TARGET aoe2_game POST_BUILD
                COMMAND "${CMAKE_STRIP}" --strip-debug "$<TARGET_FILE:aoe2_game>"
                COMMENT "Removing debug sections from the Switch Release ELF"
                VERBATIM)
        endif()
    endif()
endif()
