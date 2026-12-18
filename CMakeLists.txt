cmake_minimum_required(VERSION 3.29)

if(NOT CMAKE_GENERATOR MATCHES "Ninja|Makefile")
    set(CMAKE_GENERATOR_PLATFORM win32)
endif()

project(gw_companion LANGUAGES C CXX)

set(GW_COMPANION_VERSION "0.10.0")

if(NOT(CMAKE_SIZEOF_VOID_P EQUAL 4))
    message(FATAL_ERROR "Guild Wars is a 32-bit game, so GW Companion is a 32-bit build. Configure with the 'vcpkg' preset or `-A Win32`.")
endif()

# Everything links the static runtime, like the vcpkg triplet does
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

add_compile_definitions(
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
    # glaze's float writer uses an x64-only intrinsic when SSE is detected; this is an x86 build
    ZMIJ_USE_SIMD=0
    "GW_COMPANION_VERSION=\"${GW_COMPANION_VERSION}\""
)
add_compile_options(/permissive- /utf-8 /constexpr:depth2048 /constexpr:steps10000000 /bigobj)
# what we hand out names only its debug file, not the folders of the machine that built it
add_link_options(/PDBALTPATH:%_PDB%)

include(deps)

add_subdirectory(src)
add_subdirectory(launcher)
