cmake_minimum_required(VERSION 3.20)
project(aoe2_ps2_recomp LANGUAGES C CXX)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Platform-neutral interface library
add_library(aoe2_interfaces STATIC
    assets/src/asset_path_resolver.cpp
    assets/src/loose_hd_asset_provider.cpp
    assets/src/jasc_palette.cpp
    assets/src/slp_decoder.cpp
    assets/src/slp4k_reader.cpp
    assets/src/asset_resolver.cpp
    input/src/actions.cpp
    input/src/guest_keyboard.cpp
    input/src/guest_mouse.cpp
    input/src/input_routing.cpp
    input/src/presentation_transform.cpp
    input/src/surface_mapping.cpp
    input/src/touch_gestures.cpp
    input/src/usb_mouse.cpp
    input/src/usb_mouse_rpc.cpp
    input/src/usb_keyboard_rpc.cpp
    game_hooks/src/kcet_hook_config.cpp
    game_hooks/src/native_module_switches.cpp
    kernel/src/vsync_model.cpp
    kernel/src/thread_model.cpp
    keyboard/src/kt_keybd_leaf.cpp
    keyboard/src/kt_keybd_mid.cpp
    keyboard/src/kt_keybd_top.cpp
    mouse/src/kt_mouse_leaf.cpp
    mouse/src/kt_mouse_mid.cpp
    mouse/src/kt_mouse_top.cpp
    file/src/kt_file_model.cpp
    cdvd/src/cdvd_model.cpp
    mc/src/kt_mc_model.cpp
    mc/src/mc_storage_model.cpp
    mc/src/native_host_mc.cpp
    gpu/src/kt_gpu_model.cpp
    hd/src/kt_hd_model.cpp
    hd/src/hd_storage_model.cpp
    pad/src/pad_report.cpp
    pad/src/kt_libpad_math.cpp
    pad/src/kt_libpad_model.cpp
    pad/src/kt_libpad_state.cpp
    pad/src/pad_device.cpp
    pad/src/host_button_map.cpp
    net/src/ilink_address.cpp
    net/src/ilink_socket_model.cpp
    net/src/in_memory_hub.cpp
    net/src/lan_discovery.cpp
    net/src/null_transport.cpp
    renderer/src/null_renderer.cpp
    renderer/src/gles_context.cpp
    renderer/src/gles_shader.cpp
    renderer/src/gles_batch.cpp
    renderer/src/gles_font.cpp
    renderer/src/gles_renderer.cpp
    renderer/src/hud_layout.cpp
    renderer/src/map_view_layout.cpp
    renderer/src/map_view_compositor.cpp
    renderer/src/map_draw_list.cpp
    renderer/src/ui_draw_list.cpp
    renderer/src/gles_shape_atlas.cpp
    renderer/src/gles_functions.cpp
    renderer/src/gles_map_renderer.cpp
    renderer/src/gles_ui_renderer.cpp
    renderer/src/gles_map_composer.cpp
    renderer/src/slp_frame_decoder.cpp
    renderer/src/map_generation_assembler.cpp
    game_hooks/src/map_view_config.cpp
    game_hooks/src/map_view_state.cpp
    input/src/hud_inverse_mapper.cpp
    input/src/map_input_router.cpp
    platform/switch/src/cpu_clock.cpp
    platform/switch/src/switch_platform.cpp
    platform/switch/src/switch_input.cpp
    runtime/src/guest_memory.cpp
)

target_include_directories(aoe2_interfaces PUBLIC
    assets/include
    core/include
    input/include
    net/include
    renderer/include
    runtime/include
    platform/desktop/include
    platform/switch/include
    game_hooks/include
    kernel/include
    pad/include
    mouse/include
    keyboard/include
    file/include
    cdvd/include
    mc/include
    hd/include
    gpu/include
    tests/cpp
)
option(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS "Enable experimental native map/UI renderer in place of GS presentation" OFF)
if(NINTENDO_SWITCH)
    target_include_directories(aoe2_interfaces PUBLIC /opt/devkitpro/portlibs/switch/include)
    target_link_libraries(aoe2_interfaces PUBLIC EGL GLESv2)
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(EGL QUIET IMPORTED_TARGET egl)
        pkg_check_modules(GLESv2 QUIET IMPORTED_TARGET glesv2)
        if(EGL_FOUND AND GLESv2_FOUND)
            target_compile_definitions(aoe2_interfaces PUBLIC AOE2_HAS_GLES=1)
            target_link_libraries(aoe2_interfaces PUBLIC PkgConfig::EGL PkgConfig::GLESv2)
        endif()
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND AOE2_EXPERIMENTAL_NATIVE_GRAPHICS
            AND NOT (EGL_FOUND AND GLESv2_FOUND))
        message(FATAL_ERROR "Experimental native graphics on Linux requires pkg-config modules egl and glesv2")
    endif()
endif()

add_executable(aoe2_kt_mouse_model_tests tests/cpp/kt_mouse_model_tests.cpp)
target_link_libraries(aoe2_kt_mouse_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_mouse_model COMMAND aoe2_kt_mouse_model_tests)

add_executable(aoe2_kt_keybd_model_tests
    tests/cpp/kt_keybd_model_tests.cpp
    tests/cpp/kt_keybd_processing_tests.cpp
)
target_link_libraries(aoe2_kt_keybd_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_keybd_model COMMAND aoe2_kt_keybd_model_tests)

# Desktop host smoke test executable
add_executable(aoe2_smoke_test
    platform/desktop/src/main.cpp
)

target_link_libraries(aoe2_smoke_test PRIVATE aoe2_interfaces)

enable_testing()
add_library(aoe2_deci2_host STATIC runtime/src/deci2_host.cpp runtime/src/deci2_tty_packet.cpp)
target_include_directories(aoe2_deci2_host PUBLIC runtime/include)
add_executable(aoe2_deci2_host_tests tests/cpp/deci2_host_tests.cpp)
target_link_libraries(aoe2_deci2_host_tests PRIVATE aoe2_deci2_host)
add_test(NAME deci2_host COMMAND aoe2_deci2_host_tests)
option(AOE2_BUILD_CDVD_RUNTIME_TESTS "Test media contract against owned generated originals" OFF)
if(AOE2_BUILD_CDVD_RUNTIME_TESTS)
    include(cmake/Aoe2CdvdTests.cmake)
endif()
option(AOE2_BUILD_DECI2_RUNTIME_TESTS "Build DECI2 scheduler tests without generated game code" OFF)
if(AOE2_BUILD_DECI2_RUNTIME_TESTS)
    include(cmake/Aoe2Runtime.cmake)
endif()

# Recompiled game targets (generated code + PS2Recomp runtime built from source)
option(AOE2_BUILD_DESKTOP_PROBE "Build the headless runtime-initialization probe for generated code" OFF)
option(AOE2_BUILD_GAME "Build the playable recompiled game runner (aoe2_game)" OFF)
option(AOE2_ENABLE_HD_ASSETS "Enable optional HD asset loader initialization" OFF)
option(AOE2_MODULAR_OVERLAYS "Build overlays as separate loadable payloads/modules instead of monolithic linking" OFF)
option(AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT "Enable experimental expanded map viewport hooks" OFF)
option(AOE2_SWITCH_DEKO3D_GS "Enable the opt-in GS->deko3d backend (PS2X_GS_BACKEND=deko3d); CPU GS stays the default" OFF)
if(NINTENDO_SWITCH)
    set(AOE2_MODULAR_OVERLAYS ON CACHE BOOL "Build modular overlays on Switch" FORCE)
endif()
set(AOE2_DEFAULT_BOOT_ELF "" CACHE STRING "Boot ELF path baked into aoe2_game when no argument is given (required on Android/Switch)")

if(AOE2_BUILD_DESKTOP_PROBE OR AOE2_BUILD_GAME)
    enable_testing()
    include(cmake/Aoe2Recompiled.cmake)
endif()

# Focused C++ interface link and behavior test
enable_testing()
add_test(NAME smoke_test COMMAND aoe2_smoke_test)

# Touch-to-guest-mouse input translation tests
add_executable(aoe2_input_tests
    tests/cpp/input_tests.cpp
)

target_link_libraries(aoe2_input_tests PRIVATE aoe2_interfaces)
add_test(NAME input_tests COMMAND aoe2_input_tests)

add_executable(aoe2_presented_signal_tests tests/cpp/presented_signal_tests.cpp)
target_include_directories(aoe2_presented_signal_tests PRIVATE game_hooks/include)
add_test(NAME presented_signal COMMAND aoe2_presented_signal_tests)

add_executable(aoe2_skip_pass_policy_tests tests/cpp/skip_pass_policy_tests.cpp)
target_include_directories(aoe2_skip_pass_policy_tests PRIVATE game_hooks/include)
add_test(NAME skip_pass_policy COMMAND aoe2_skip_pass_policy_tests)

add_executable(aoe2_map_gpu_bookkeeping_tests tests/cpp/map_gpu_bookkeeping_tests.cpp)
target_include_directories(aoe2_map_gpu_bookkeeping_tests PRIVATE game_hooks/include)
add_test(NAME map_gpu_bookkeeping COMMAND aoe2_map_gpu_bookkeeping_tests)

add_executable(aoe2_map_palette_normalizer_tests tests/cpp/map_palette_normalizer_tests.cpp)
target_include_directories(aoe2_map_palette_normalizer_tests PRIVATE game_hooks/include)
add_test(NAME map_palette_normalizer COMMAND aoe2_map_palette_normalizer_tests)

add_executable(aoe2_guest_memory_tests tests/cpp/guest_memory_tests.cpp)
target_link_libraries(aoe2_guest_memory_tests PRIVATE aoe2_interfaces)
add_test(NAME guest_memory COMMAND aoe2_guest_memory_tests)

# Shared window <-> GS frame <-> logical screen presentation transform
add_executable(aoe2_presentation_transform_tests tests/cpp/presentation_transform_tests.cpp)
target_link_libraries(aoe2_presentation_transform_tests PRIVATE aoe2_interfaces)
add_test(NAME presentation_transform COMMAND aoe2_presentation_transform_tests)

# Shape-draw trace model (identity of drawn SLP shapes)
add_executable(aoe2_shape_trace_model_tests tests/cpp/shape_trace_model_tests.cpp)
target_include_directories(aoe2_shape_trace_model_tests PRIVATE game_hooks/src)
add_test(NAME shape_trace_model COMMAND aoe2_shape_trace_model_tests)

# The guest ABI fixture uses the same PS2Recomp x86 register definitions as the PC game.
set(AOE2_TRACE_RUNTIME_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/PS2Recomp/ps2xRuntime/include")
if(NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"
   AND EXISTS "${AOE2_TRACE_RUNTIME_INCLUDE}/ps2_runtime.h")
    add_executable(aoe2_ui_coverage_trace_tests tests/cpp/ui_coverage_trace_tests.cpp)
    target_include_directories(aoe2_ui_coverage_trace_tests PRIVATE game_hooks/src "${AOE2_TRACE_RUNTIME_INCLUDE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/PS2Recomp/ps2xIOP/include")
    if(NOT MSVC)
        target_compile_options(aoe2_ui_coverage_trace_tests PRIVATE -msse4.1)
    endif()
    add_executable(aoe2_ui_gpu_capture_tests
        tests/cpp/ui_gpu_capture_tests.cpp game_hooks/src/ui_gpu_capture.cpp)
    target_include_directories(aoe2_ui_gpu_capture_tests PRIVATE game_hooks/src "${AOE2_TRACE_RUNTIME_INCLUDE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/PS2Recomp/ps2xIOP/include")
    target_link_libraries(aoe2_ui_gpu_capture_tests PRIVATE aoe2_interfaces)
    if(NOT MSVC)
        target_compile_options(aoe2_ui_gpu_capture_tests PRIVATE -msse4.1)
    endif()
    add_test(NAME ui_gpu_capture COMMAND ${CMAKE_COMMAND} -E env AOE2_GPU_UI=1
             $<TARGET_FILE:aoe2_ui_gpu_capture_tests> on)
    add_test(NAME ui_gpu_capture_present COMMAND ${CMAKE_COMMAND} -E env AOE2_GPU_UI=1
             $<TARGET_FILE:aoe2_ui_gpu_capture_tests> present)
    set_tests_properties(ui_gpu_capture_present PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME ui_gpu_capture_default_off COMMAND ${CMAKE_COMMAND} -E env --unset=AOE2_GPU_UI
             $<TARGET_FILE:aoe2_ui_gpu_capture_tests> off)
    add_test(NAME ui_gpu_capture_explicit_off COMMAND ${CMAKE_COMMAND} -E env AOE2_GPU_UI=0
             $<TARGET_FILE:aoe2_ui_gpu_capture_tests> off)
    add_test(NAME ui_coverage_trace COMMAND ${CMAKE_COMMAND} -E env AOE2_UI_COVERAGE_TRACE=1
             $<TARGET_FILE:aoe2_ui_coverage_trace_tests> on)
    add_test(NAME ui_coverage_trace_default_off COMMAND ${CMAKE_COMMAND} -E env --unset=AOE2_UI_COVERAGE_TRACE
             $<TARGET_FILE:aoe2_ui_coverage_trace_tests> off)
    add_test(NAME ui_coverage_trace_explicit_off COMMAND ${CMAKE_COMMAND} -E env AOE2_UI_COVERAGE_TRACE=0
             $<TARGET_FILE:aoe2_ui_coverage_trace_tests> off)
endif()

# PS2 "4.2k" shape container: frame table reader
add_executable(aoe2_slp4k_reader_tests tests/cpp/slp4k_reader_tests.cpp)
target_link_libraries(aoe2_slp4k_reader_tests PRIVATE aoe2_interfaces)
add_test(NAME slp4k_reader COMMAND aoe2_slp4k_reader_tests)

# Native Nintendo Switch platform services and input bridge tests
add_executable(aoe2_switch_platform_tests tests/cpp/switch_platform_tests.cpp)
target_link_libraries(aoe2_switch_platform_tests PRIVATE aoe2_interfaces)
add_test(NAME switch_platform COMMAND aoe2_switch_platform_tests)

# Decoupled HD asset provider tests
add_executable(aoe2_asset_tests
    tests/cpp/asset_tests.cpp
)

target_link_libraries(aoe2_asset_tests PRIVATE aoe2_interfaces)
add_test(NAME asset_tests COMMAND aoe2_asset_tests)

# Strict host-only KCET hook configuration parser tests
add_executable(aoe2_kcet_hook_config_tests tests/cpp/kcet_hook_config_tests.cpp)
target_link_libraries(aoe2_kcet_hook_config_tests PRIVATE aoe2_interfaces)
add_test(NAME kcet_hook_config_tests COMMAND aoe2_kcet_hook_config_tests)

add_executable(aoe2_native_module_switches_tests tests/cpp/native_module_switches_tests.cpp)
target_link_libraries(aoe2_native_module_switches_tests PRIVATE aoe2_interfaces)
add_test(NAME native_module_switches COMMAND aoe2_native_module_switches_tests)

add_executable(aoe2_vsync_model_tests tests/cpp/vsync_model_tests.cpp)
target_link_libraries(aoe2_vsync_model_tests PRIVATE aoe2_interfaces)
add_test(NAME vsync_model COMMAND aoe2_vsync_model_tests)

add_executable(aoe2_thread_model_tests tests/cpp/thread_model_tests.cpp)
target_link_libraries(aoe2_thread_model_tests PRIVATE aoe2_interfaces)
add_test(NAME thread_model COMMAND aoe2_thread_model_tests)

add_executable(aoe2_pad_report_tests tests/cpp/pad_report_tests.cpp)
target_link_libraries(aoe2_pad_report_tests PRIVATE aoe2_interfaces)
add_test(NAME pad_report COMMAND aoe2_pad_report_tests)
add_executable(aoe2_kt_libpad_model_tests tests/cpp/kt_libpad_model_tests.cpp)
target_link_libraries(aoe2_kt_libpad_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_libpad_model COMMAND aoe2_kt_libpad_model_tests)

add_executable(aoe2_input_synthetic_tests tests/cpp/input_synthetic_tests.cpp)
target_include_directories(aoe2_input_synthetic_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_input_synthetic_tests PRIVATE aoe2_interfaces)
add_test(NAME input_synthetic COMMAND aoe2_input_synthetic_tests)

add_executable(aoe2_state_snapshot_tests tests/cpp/state_snapshot_tests.cpp)
target_include_directories(aoe2_state_snapshot_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_state_snapshot_tests PRIVATE aoe2_interfaces)
add_test(NAME state_snapshot COMMAND aoe2_state_snapshot_tests)

add_executable(aoe2_pad_device_tests tests/cpp/pad_device_tests.cpp)
target_link_libraries(aoe2_pad_device_tests PRIVATE aoe2_interfaces)
add_test(NAME pad_device COMMAND aoe2_pad_device_tests)
add_executable(aoe2_host_button_map_tests tests/cpp/host_button_map_tests.cpp)
target_link_libraries(aoe2_host_button_map_tests PRIVATE aoe2_interfaces)
add_test(NAME host_button_map COMMAND aoe2_host_button_map_tests)

# i.LINK socket model tests (in-memory network)
add_executable(aoe2_net_tests tests/cpp/net_tests.cpp)
target_link_libraries(aoe2_net_tests PRIVATE aoe2_interfaces)
add_test(NAME net_tests COMMAND aoe2_net_tests)

# LAN session discovery codec and directory over the shared network transport
add_executable(aoe2_lan_discovery_tests tests/cpp/lan_discovery_tests.cpp)
target_link_libraries(aoe2_lan_discovery_tests PRIVATE aoe2_interfaces)
add_test(NAME lan_discovery COMMAND aoe2_lan_discovery_tests)

add_executable(aoe2_startup_check_tests tests/cpp/startup_check_tests.cpp platform/common/src/startup_check.cpp)
target_include_directories(aoe2_startup_check_tests PRIVATE platform/common/src)
add_test(NAME startup_check COMMAND aoe2_startup_check_tests)

# POSIX UDP backend for the i.LINK socket model (not available on Switch)
if(UNIX AND NOT NINTENDO_SWITCH)
    add_library(aoe2_udp_transport STATIC platform/desktop/src/udp_transport.cpp)
    target_link_libraries(aoe2_udp_transport PUBLIC aoe2_interfaces)
    add_executable(aoe2_udp_transport_tests tests/cpp/udp_transport_tests.cpp)
    target_link_libraries(aoe2_udp_transport_tests PRIVATE aoe2_udp_transport)
    add_test(NAME udp_transport_tests COMMAND aoe2_udp_transport_tests)
endif()

add_executable(aoe2_guest_access_tests tests/cpp/guest_access_tests.cpp)
target_link_libraries(aoe2_guest_access_tests PRIVATE aoe2_interfaces)
add_test(NAME guest_access COMMAND aoe2_guest_access_tests)

add_executable(aoe2_native_input_adapter_tests tests/cpp/native_input_adapter_tests.cpp)
target_include_directories(aoe2_native_input_adapter_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_native_input_adapter_tests PRIVATE aoe2_interfaces)
add_test(NAME native_input_adapters COMMAND aoe2_native_input_adapter_tests)

add_executable(aoe2_file_snapshot_tests tests/cpp/file_snapshot_tests.cpp)
target_include_directories(aoe2_file_snapshot_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_file_snapshot_tests PRIVATE aoe2_interfaces)
add_test(NAME file_snapshot COMMAND aoe2_file_snapshot_tests)

add_executable(aoe2_kt_file_model_tests tests/cpp/kt_file_model_tests.cpp)
target_link_libraries(aoe2_kt_file_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_file_model COMMAND aoe2_kt_file_model_tests)

add_executable(aoe2_cdvd_model_tests tests/cpp/cdvd_model_tests.cpp tests/cpp/cdvd_read_tests.cpp)
target_link_libraries(aoe2_cdvd_model_tests PRIVATE aoe2_interfaces)
add_test(NAME cdvd_model COMMAND aoe2_cdvd_model_tests)
if(TARGET aoe2_ps2_runtime)
    target_sources(aoe2_cdvd_model_tests PRIVATE game_hooks/src/kcet_cdvd_module.cpp
        "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    target_link_libraries(aoe2_cdvd_model_tests PRIVATE aoe2_ps2_runtime)
    target_compile_definitions(aoe2_cdvd_model_tests PRIVATE AOE2_TEST_NATIVE_CDVD=1)
    add_executable(aoe2_cdvd_rpc_tests tests/cpp/cdvd_rpc_tests.cpp
        "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    target_link_libraries(aoe2_cdvd_rpc_tests PRIVATE aoe2_ps2_runtime)
    target_include_directories(aoe2_cdvd_rpc_tests PRIVATE tests/cpp)
    add_test(NAME cdvd_rpc COMMAND aoe2_cdvd_rpc_tests)
    set_tests_properties(cdvd_rpc PROPERTIES TIMEOUT 30)
    add_executable(aoe2_gs_backend_tests tests/cpp/gs_backend_tests.cpp)
    target_link_libraries(aoe2_gs_backend_tests PRIVATE aoe2_ps2_runtime)
    target_compile_definitions(aoe2_gs_backend_tests PRIVATE GS_BACKEND_TESTS_WITH_FACTORY=1)
    add_test(NAME gs_backend COMMAND aoe2_gs_backend_tests)
endif()

add_executable(aoe2_native_file_adapter_tests tests/cpp/native_file_adapter_tests.cpp)
target_include_directories(aoe2_native_file_adapter_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_native_file_adapter_tests PRIVATE aoe2_interfaces)
add_test(NAME native_file_adapters COMMAND aoe2_native_file_adapter_tests)

add_executable(aoe2_file_differential_tests tests/cpp/file_differential_tests.cpp)
target_link_libraries(aoe2_file_differential_tests PRIVATE aoe2_interfaces)
add_test(NAME file_differential COMMAND aoe2_file_differential_tests)

add_executable(aoe2_mc_snapshot_tests tests/cpp/mc_snapshot_tests.cpp)
target_include_directories(aoe2_mc_snapshot_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_mc_snapshot_tests PRIVATE aoe2_interfaces)
add_test(NAME mc_snapshot COMMAND aoe2_mc_snapshot_tests)

add_executable(aoe2_kt_mc_model_tests tests/cpp/kt_mc_model_tests.cpp)
target_link_libraries(aoe2_kt_mc_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_mc_model COMMAND aoe2_kt_mc_model_tests)

add_executable(aoe2_mc_storage_model_tests tests/cpp/mc_storage_model_tests.cpp)
target_link_libraries(aoe2_mc_storage_model_tests PRIVATE aoe2_interfaces)
add_test(NAME mc_storage_model COMMAND aoe2_mc_storage_model_tests)

add_executable(aoe2_native_host_mc_tests tests/cpp/native_host_mc_tests.cpp)
target_link_libraries(aoe2_native_host_mc_tests PRIVATE aoe2_interfaces)
add_test(NAME native_host_mc COMMAND aoe2_native_host_mc_tests)

add_executable(aoe2_native_mc_adapter_tests tests/cpp/native_mc_adapter_tests.cpp)
target_include_directories(aoe2_native_mc_adapter_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_native_mc_adapter_tests PRIVATE aoe2_interfaces)
add_test(NAME native_mc_adapters COMMAND aoe2_native_mc_adapter_tests)

add_executable(aoe2_mc_differential_tests tests/cpp/mc_differential_tests.cpp)
target_link_libraries(aoe2_mc_differential_tests PRIVATE aoe2_interfaces)
add_test(NAME mc_differential COMMAND aoe2_mc_differential_tests)

add_executable(aoe2_hd_snapshot_tests tests/cpp/hd_snapshot_tests.cpp)
target_include_directories(aoe2_hd_snapshot_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_hd_snapshot_tests PRIVATE aoe2_interfaces)
add_test(NAME hd_snapshot COMMAND aoe2_hd_snapshot_tests)

add_executable(aoe2_kt_hd_model_tests tests/cpp/kt_hd_model_tests.cpp)
target_link_libraries(aoe2_kt_hd_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_hd_model COMMAND aoe2_kt_hd_model_tests)

add_executable(aoe2_hd_storage_model_tests tests/cpp/hd_storage_model_tests.cpp)
target_link_libraries(aoe2_hd_storage_model_tests PRIVATE aoe2_interfaces)
add_test(NAME hd_storage_model COMMAND aoe2_hd_storage_model_tests)

add_executable(aoe2_native_hd_adapter_tests tests/cpp/native_hd_adapter_tests.cpp)
target_include_directories(aoe2_native_hd_adapter_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_native_hd_adapter_tests PRIVATE aoe2_interfaces)
add_test(NAME native_hd_adapters COMMAND aoe2_native_hd_adapter_tests)

add_executable(aoe2_hd_differential_tests tests/cpp/hd_differential_tests.cpp)
target_link_libraries(aoe2_hd_differential_tests PRIVATE aoe2_interfaces)
add_test(NAME hd_differential COMMAND aoe2_hd_differential_tests)

add_executable(aoe2_gpu_snapshot_tests tests/cpp/gpu_snapshot_tests.cpp)
target_include_directories(aoe2_gpu_snapshot_tests PRIVATE game_hooks/src)
target_link_libraries(aoe2_gpu_snapshot_tests PRIVATE aoe2_interfaces)
add_test(NAME gpu_snapshot COMMAND aoe2_gpu_snapshot_tests)



















add_executable(aoe2_kt_gpu_model_tests tests/cpp/kt_gpu_model_tests.cpp)
target_link_libraries(aoe2_kt_gpu_model_tests PRIVATE aoe2_interfaces)
add_test(NAME kt_gpu_model COMMAND aoe2_kt_gpu_model_tests)

add_executable(aoe2_hud_layout_tests tests/cpp/hud_layout_tests.cpp)
target_link_libraries(aoe2_hud_layout_tests PRIVATE aoe2_interfaces)
add_test(NAME hud_layout COMMAND aoe2_hud_layout_tests)

add_executable(aoe2_map_view_tests tests/cpp/map_view_tests.cpp)
target_link_libraries(aoe2_map_view_tests PRIVATE aoe2_interfaces)
add_test(NAME map_view COMMAND aoe2_map_view_tests)

add_executable(aoe2_map_view_compositor_tests tests/cpp/map_view_compositor_tests.cpp)
target_link_libraries(aoe2_map_view_compositor_tests PRIVATE aoe2_interfaces)
add_test(NAME map_view_compositor COMMAND aoe2_map_view_compositor_tests)

add_executable(aoe2_map_input_router_tests tests/cpp/map_input_router_tests.cpp)
target_link_libraries(aoe2_map_input_router_tests PRIVATE aoe2_interfaces)
add_test(NAME map_input_router COMMAND aoe2_map_input_router_tests)

add_executable(aoe2_jasc_palette_tests tests/cpp/jasc_palette_tests.cpp)
target_link_libraries(aoe2_jasc_palette_tests PRIVATE aoe2_interfaces)
add_test(NAME jasc_palette COMMAND aoe2_jasc_palette_tests)

add_executable(aoe2_slp_decoder_tests tests/cpp/slp_decoder_tests.cpp)
target_link_libraries(aoe2_slp_decoder_tests PRIVATE aoe2_interfaces)
add_test(NAME slp_decoder COMMAND aoe2_slp_decoder_tests)

add_executable(aoe2_gles_renderer_tests tests/cpp/gles_renderer_tests.cpp)
target_link_libraries(aoe2_gles_renderer_tests PRIVATE aoe2_interfaces)
add_test(NAME gles_renderer COMMAND aoe2_gles_renderer_tests)

# Ordered map draw commands and the reference rasterizer the GPU path must match
add_executable(aoe2_map_draw_list_tests tests/cpp/map_draw_list_tests.cpp)
target_link_libraries(aoe2_map_draw_list_tests PRIVATE aoe2_interfaces)
add_test(NAME map_draw_list COMMAND aoe2_map_draw_list_tests)
add_executable(aoe2_gles_map_composer_tests tests/cpp/gles_map_composer_tests.cpp)
target_link_libraries(aoe2_gles_map_composer_tests PRIVATE aoe2_interfaces)
add_test(NAME gles_map_composer COMMAND aoe2_gles_map_composer_tests)
set_tests_properties(gles_map_composer PROPERTIES SKIP_RETURN_CODE 77)
add_executable(aoe2_gles_map_renderer_tests tests/cpp/gles_map_renderer_tests.cpp)
target_link_libraries(aoe2_gles_map_renderer_tests PRIVATE aoe2_interfaces)
add_test(NAME gles_map_renderer COMMAND aoe2_gles_map_renderer_tests)
set_tests_properties(gles_map_renderer PROPERTIES SKIP_RETURN_CODE 77)
add_executable(aoe2_slp_frame_decoder_tests tests/cpp/slp_frame_decoder_tests.cpp)
target_link_libraries(aoe2_slp_frame_decoder_tests PRIVATE aoe2_interfaces)
add_test(NAME slp_frame_decoder COMMAND aoe2_slp_frame_decoder_tests)
add_executable(aoe2_map_generation_assembler_tests tests/cpp/map_generation_assembler_tests.cpp)
target_link_libraries(aoe2_map_generation_assembler_tests PRIVATE aoe2_interfaces)
add_test(NAME map_generation_assembler COMMAND aoe2_map_generation_assembler_tests)

add_executable(aoe2_asset_resolver_tests tests/cpp/asset_resolver_tests.cpp)
target_link_libraries(aoe2_asset_resolver_tests PRIVATE aoe2_interfaces)
add_test(NAME asset_resolver COMMAND aoe2_asset_resolver_tests)

add_executable(aoe2_gpu_native_draw_tests tests/cpp/gpu_native_draw_tests.cpp)
target_link_libraries(aoe2_gpu_native_draw_tests PRIVATE aoe2_interfaces)
add_test(NAME gpu_native_draw COMMAND aoe2_gpu_native_draw_tests)

option(AOE2_BUILD_GPU_DIFFERENTIAL_TESTS "Compare native GPU with owned generated originals" OFF)
if(AOE2_BUILD_GPU_DIFFERENTIAL_TESTS)
    include(cmake/Aoe2GpuTests.cmake)
endif()

option(AOE2_BUILD_HD_RUNTIME_TESTS "Compare HD runtime handlers with owned generated originals" OFF)
if(AOE2_BUILD_HD_RUNTIME_TESTS)
    include(cmake/Aoe2HdTests.cmake)
endif()

if(NOT NINTENDO_SWITCH AND NOT ANDROID)
    add_executable(aoe2_ui_draw_list_tests
        tests/cpp/ui_draw_list_tests.cpp tests/cpp/ui_reference_rasterizer.cpp)
    target_link_libraries(aoe2_ui_draw_list_tests PRIVATE aoe2_interfaces)
    add_test(NAME ui_draw_list COMMAND aoe2_ui_draw_list_tests)
endif()

if(NOT NINTENDO_SWITCH AND NOT ANDROID)
    add_executable(aoe2_gles_ui_renderer_tests
        tests/cpp/gles_ui_renderer_tests.cpp tests/cpp/ui_reference_rasterizer.cpp)
    target_link_libraries(aoe2_gles_ui_renderer_tests PRIVATE aoe2_interfaces)
    add_test(NAME gles_ui_renderer COMMAND aoe2_gles_ui_renderer_tests)
    add_test(NAME gles_ui_renderer_es2 COMMAND aoe2_gles_ui_renderer_tests --gles2)
    set_tests_properties(gles_ui_renderer gles_ui_renderer_es2 PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(gles_ui_renderer_es2 PROPERTIES ENVIRONMENT "MESA_GLES_VERSION_OVERRIDE=2.0")
endif()
