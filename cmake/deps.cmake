include_guard()
include(FetchContent)

# ---- GWCA: the library that reads and hooks the Guild Wars client. Vendored as the prebuilt release (see NOTICE.md).
set(GWCA_FOLDER "${PROJECT_SOURCE_DIR}/third_party/GWCA")
find_package(minhook CONFIG REQUIRED)
add_library(gwca SHARED IMPORTED GLOBAL)
set_target_properties(gwca PROPERTIES
    IMPORTED_IMPLIB "${GWCA_FOLDER}/lib/gwca.lib"
    IMPORTED_LOCATION "${GWCA_FOLDER}/bin/gwca.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${GWCA_FOLDER}/include")
target_link_libraries(gwca INTERFACE minhook::minhook)

find_package(glaze CONFIG REQUIRED)
find_package(directxtex CONFIG REQUIRED)

# ---- Dear ImGui (docking branch)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.7-docking)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_demo.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
    "${PROJECT_SOURCE_DIR}/third_party/imgui_backends/imgui_impl_win32.cpp")
# our patched Win32 backend comes first
target_include_directories(imgui PUBLIC "${PROJECT_SOURCE_DIR}/third_party/imgui_backends" "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_compile_options(imgui PRIVATE /W0)

# ---- Embedded fonts (Source Sans Pro and Font Awesome) and the Font Awesome icon codepoint header
FetchContent_Declare(
    imgui_fonts
    GIT_REPOSITORY https://github.com/HasKha/imgui-fonts.git
    GIT_TAG 51e143ae864d141d919194af74ff916d5e6d383a)
FetchContent_MakeAvailable(imgui_fonts)
