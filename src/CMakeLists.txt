file(GLOB_RECURSE COMPANION_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

add_library(GWCompanion SHARED ${COMPANION_SOURCES})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${COMPANION_SOURCES})

# The archive decoders are third-party code (see gamedat/README.md); build them without warnings-as-errors
file(GLOB GAMEDAT_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/gamedat/*.cpp")
set_source_files_properties(${GAMEDAT_SOURCES} PROPERTIES COMPILE_FLAGS "/W0")

target_include_directories(GWCompanion PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(GWCompanion PRIVATE /W4 /WX /Gy)
target_compile_options(GWCompanion PRIVATE $<$<CONFIG:RelWithDebInfo>:/Zi>)
set_target_properties(GWCompanion PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin/$<CONFIG>")
target_link_options(GWCompanion PRIVATE
    /OPT:REF /SAFESEH:NO
    "/DELAYLOAD:gwca.dll")
target_link_libraries(GWCompanion PRIVATE
    imgui
    fonts
    gwca
    glaze::glaze
    Microsoft::DirectXTex
    d3d9 windowscodecs ole32 shell32 delayimp)

# gwca.dll is loaded by the host from beside GWCompanion.dll
add_custom_command(TARGET GWCompanion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GWCA_FOLDER}/bin/gwca.dll" "$<TARGET_FILE_DIR:GWCompanion>/gwca.dll")

# Next to the DLL, in assets/: all the art (assets/gw2, assets/ui and, if you have it, assets/gw1) and the map data (resources/)
add_custom_command(TARGET GWCompanion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:GWCompanion>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/resources" "$<TARGET_FILE_DIR:GWCompanion>/assets")
