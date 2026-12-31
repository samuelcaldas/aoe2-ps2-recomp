include_guard(GLOBAL)

set(PS2X_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/PS2Recomp")
set(PS2X_RUNTIME_DIR "${PS2X_DIR}/ps2xRuntime")
if(NOT EXISTS "${PS2X_RUNTIME_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "PS2Recomp missing; run tools/bootstrap_dependencies.py")
endif()

if(NINTENDO_SWITCH)
    add_compile_definitions(_GNU_SOURCE MA_NO_RUNTIME_LINKING)
    set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
    set(SUPPORT_MODULE_RAUDIO OFF CACHE BOOL "" FORCE)
endif()
if(NOT MSVC AND NOT ANDROID AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    string(APPEND CMAKE_C_FLAGS " -march=x86-64-v2")
    string(APPEND CMAKE_CXX_FLAGS " -march=x86-64-v2")
endif()

option(AOE2_RUNTIME_DIAGNOSTICS "Verbose runtime traces and stop-on-missing-function" OFF)
option(AOE2_GAME_TTY "Enable the EE DECI2 TTY host" ON)
foreach(disabled IN ITEMS PS2X_BUILD_RECOMP PS2X_BUILD_ANALYZER PS2X_BUILD_TEST
                         PS2X_BUILD_STUDIO PS2X_ENABLE_DEBUG_UI PS2X_ENABLE_SCCACHE)
    set(${disabled} OFF CACHE BOOL "Disabled by aoe2_ps2_recomp" FORCE)
endforeach()
set(PS2X_ENABLE_AGRESSIVE_LOGS ${AOE2_RUNTIME_DIAGNOSTICS} CACHE BOOL "Runtime diagnostics" FORCE)
set(PS2X_ENABLE_IOP_RPC_TRACE ${AOE2_RUNTIME_DIAGNOSTICS} CACHE BOOL "IOP diagnostics" FORCE)
set(PS2X_BUILD_RUNTIME ON CACHE BOOL "Enabled by aoe2_ps2_recomp" FORCE)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND AOE2_EXPERIMENTAL_NATIVE_GRAPHICS
        AND EGL_FOUND AND GLESv2_FOUND)
    # Raylib's GLFW backend requests an EGL context for this graphics API.
    set(OPENGL_VERSION "OFF" CACHE STRING "Raylib OpenGL version")
    set(OPENGL_VERSION "ES 2.0")
endif()
add_subdirectory("${PS2X_DIR}" "${CMAKE_BINARY_DIR}/ps2recomp" EXCLUDE_FROM_ALL)
if(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS)
    target_compile_definitions(ps2_runtime PRIVATE AOE2_EXPERIMENTAL_NATIVE_GRAPHICS=1)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND EGL_FOUND AND GLESv2_FOUND)
        target_compile_definitions(ps2_runtime PRIVATE AOE2_HAS_GLES=1)
    endif()
endif()
if(AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT)
    target_compile_definitions(ps2_runtime PUBLIC AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT=1)
endif()
if(AOE2_SWITCH_DEKO3D_GS)
    target_compile_definitions(ps2_runtime PUBLIC PS2X_GS_DEKO3D=1)
endif()

# Opt-in GS->deko3d presenter (Switch only). uam compiles one stage per call.
if(NINTENDO_SWITCH AND AOE2_SWITCH_DEKO3D_GS)
    find_program(AOE2_UAM_EXECUTABLE uam HINTS "$ENV{DEVKITPRO}/tools/bin" "/opt/devkitpro/tools/bin" REQUIRED)
    # Shaders go into the RomFS tree packed into the NRO and are read at runtime as romfs:/deko3d/.
    set(AOE2_DEKO3D_SHADER_DIR "${CMAKE_BINARY_DIR}/romfs_aoe2/deko3d")
    file(MAKE_DIRECTORY "${AOE2_DEKO3D_SHADER_DIR}")
    add_custom_command(
        OUTPUT "${AOE2_DEKO3D_SHADER_DIR}/present_vert.dksh"
        COMMAND "${AOE2_UAM_EXECUTABLE}" -o "${AOE2_DEKO3D_SHADER_DIR}/present_vert.dksh" -s vert
                "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/present.vert.glsl"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/present.vert.glsl"
        COMMENT "uam: present vertex stage")
    add_custom_command(
        OUTPUT "${AOE2_DEKO3D_SHADER_DIR}/present_frag.dksh"
        COMMAND "${AOE2_UAM_EXECUTABLE}" -o "${AOE2_DEKO3D_SHADER_DIR}/present_frag.dksh" -s frag
                "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/present.frag.glsl"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/present.frag.glsl"
        COMMENT "uam: present fragment stage")
    # GS primitive stages (B1): same RomFS route as the presenter.
    foreach(stage vert frag)
        set(AOE2_GS_SHADER_OUT "${AOE2_DEKO3D_SHADER_DIR}/gs_prim_${stage}.dksh")
        add_custom_command(
            OUTPUT "${AOE2_GS_SHADER_OUT}"
            COMMAND "${AOE2_UAM_EXECUTABLE}" -o "${AOE2_GS_SHADER_OUT}" -s ${stage}
                    "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/gs_prim.${stage}.glsl"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/shaders/gs_prim.${stage}.glsl"
            COMMENT "uam: GS primitive ${stage} stage")
    endforeach()
    add_custom_target(aoe2_deko3d_shaders DEPENDS
        "${AOE2_DEKO3D_SHADER_DIR}/present_vert.dksh"
        "${AOE2_DEKO3D_SHADER_DIR}/present_frag.dksh"
        "${AOE2_DEKO3D_SHADER_DIR}/gs_prim_vert.dksh"
        "${AOE2_DEKO3D_SHADER_DIR}/gs_prim_frag.dksh")
    add_dependencies(ps2_runtime aoe2_deko3d_shaders)
    target_sources(ps2_runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/src/deko3d/deko3d_presenter.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/src/deko3d/gs_deko3d_device.cpp")
    target_include_directories(ps2_runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/switch/src")
    target_link_libraries(ps2_runtime PRIVATE deko3d)
endif()

if(NINTENDO_SWITCH)
    target_include_directories(ps2_runtime PUBLIC
        /opt/devkitpro/portlibs/switch/include
        /opt/devkitpro/libnx/include
    )
    target_link_libraries(ps2_runtime PUBLIC
        EGL GLESv2 glapi drm_nouveau nx
    )
endif()

include("${CMAKE_CURRENT_LIST_DIR}/Aoe2Deci2.cmake")
aoe2_install_deci2(ps2_runtime "${PS2X_RUNTIME_DIR}/src/lib/Kernel/Syscalls/Deci2.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/Aoe2Sif.cmake")
aoe2_install_sif(ps2_runtime "${PS2X_RUNTIME_DIR}/src/lib/Kernel/Stubs/SIF.cpp")

add_library(aoe2_ps2_runtime INTERFACE)
target_link_libraries(aoe2_ps2_runtime INTERFACE ps2_runtime)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64|^arm|^ARM")
    include(FetchContent)
    FetchContent_GetProperties(sse2neon)
    if(NOT sse2neon_SOURCE_DIR)
        message(FATAL_ERROR "ARM target but PS2Recomp did not fetch sse2neon")
    endif()
    target_include_directories(aoe2_ps2_runtime INTERFACE "${sse2neon_SOURCE_DIR}")
    target_compile_definitions(aoe2_ps2_runtime INTERFACE USE_SSE2NEON)
endif()

set(AOE2_GAME_RUNNER_SOURCES
    platform/common/src/game_main.cpp
    platform/common/src/game_entry.cpp
    platform/common/src/game_logging.cpp
    platform/common/src/startup_check.cpp)
if(AOE2_BUILD_DECI2_RUNTIME_TESTS OR AOE2_BUILD_DESKTOP_PROBE)
    add_executable(aoe2_overlay_dispatch_tests tests/cpp/overlay_dispatch_tests.cpp
        "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    target_link_libraries(aoe2_overlay_dispatch_tests PRIVATE aoe2_ps2_runtime)
    add_test(NAME overlay_dispatch COMMAND aoe2_overlay_dispatch_tests)
    set_tests_properties(overlay_dispatch PROPERTIES TIMEOUT 30)
endif()

if(AOE2_BUILD_DECI2_RUNTIME_TESTS)
    add_executable(aoe2_deci2_runtime_tests tests/cpp/deci2_runtime_tests.cpp
        tests/cpp/deci2_session_tests.cpp
        tests/cpp/deci2_io_tests.cpp
        "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    target_link_libraries(aoe2_deci2_runtime_tests PRIVATE aoe2_ps2_runtime)
    add_test(NAME deci2_runtime COMMAND aoe2_deci2_runtime_tests)
    set_tests_properties(deci2_runtime PROPERTIES TIMEOUT 30)
    add_executable(aoe2_deci2_runner_tests ${AOE2_GAME_RUNNER_SOURCES}
        "${PS2X_DIR}/ps2xTest/src/test_function_table.cpp")
    target_link_libraries(aoe2_deci2_runner_tests PRIVATE aoe2_ps2_runtime)
    add_test(NAME deci2_runner_usage COMMAND aoe2_deci2_runner_tests)
    set_tests_properties(deci2_runner_usage PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
endif()
