string(REPLACE "." "," PROJECT_VERSION_COMMAS "${GW_COMPANION_VERSION}")
configure_file(app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)

add_executable(GWCompanionLauncher WIN32
    main.cpp
    update.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/app.rc"
    "${PROJECT_SOURCE_DIR}/src/core/Fonts.cpp")
target_include_directories(GWCompanionLauncher PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_options(GWCompanionLauncher PRIVATE /W4 /WX)
set_target_properties(GWCompanionLauncher PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin/$<CONFIG>")
target_link_libraries(GWCompanionLauncher PRIVATE imgui fonts glaze::glaze d3d11 dxgi dwmapi shell32 psapi winhttp bcrypt)
# the launcher sits beside the DLL it loads
add_dependencies(GWCompanionLauncher GWCompanion)
