cmake_minimum_required(VERSION 3.24)
project(lithium LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
FetchContent_MakeAvailable(json)

# Dear ImGui (renderer backend and HUD drawing) and zgui (the control panel), both MIT and vendored in third_party.
set(IMGUI ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui_lib STATIC
    ${IMGUI}/imgui.cpp
    ${IMGUI}/imgui_draw.cpp
    ${IMGUI}/imgui_tables.cpp
    ${IMGUI}/imgui_widgets.cpp
    ${IMGUI}/backends/imgui_impl_win32.cpp
    ${IMGUI}/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui_lib PUBLIC ${IMGUI} ${IMGUI}/backends)
target_compile_definitions(imgui_lib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
if(MSVC)
    target_compile_options(imgui_lib PRIVATE /utf-8 /W1)
endif()


add_library(lithium_core STATIC
    src/Process.cpp src/Http.cpp src/Offsets.cpp src/Game.cpp src/Spotify.cpp src/Settings.cpp src/Profiles.cpp)
target_include_directories(lithium_core PUBLIC src)
target_include_directories(lithium_core PRIVATE third_party/stb)
target_link_libraries(lithium_core PUBLIC nlohmann_json::nlohmann_json winhttp windowsapp)
target_compile_definitions(lithium_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
if(MSVC)
    target_compile_options(lithium_core PUBLIC /W4 /permissive- /utf-8)
endif()

# Every .mp4 in src/sounds is embedded into the exe as a LITHIUMSOUND resource (re-scanned on each configure).
file(GLOB LITHIUM_SOUNDS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sounds/*.mp4)
set(SOUNDS_RC ${CMAKE_CURRENT_BINARY_DIR}/sounds.rc)
set(SOUNDS_RC_TEXT "// generated: embedded sounds
")
foreach(f ${LITHIUM_SOUNDS})
    get_filename_component(fname ${f} NAME)
    # rc.exe rejects a space inside a quoted resource name; Sounds.cpp turns %20 back into a space
    string(REPLACE " " "%20" rid "${fname}")
    string(APPEND SOUNDS_RC_TEXT "\"${rid}\" LITHIUMSOUND \"${f}\"
")
endforeach()
file(GENERATE OUTPUT ${SOUNDS_RC} CONTENT "${SOUNDS_RC_TEXT}")
set_source_files_properties(${SOUNDS_RC} PROPERTIES GENERATED TRUE)

add_executable(lithium WIN32
    src/main.cpp src/Overlay.cpp src/Ui.cpp src/Menu.cpp src/Features.cpp src/Binds.cpp src/Sounds.cpp src/resources.rc ${SOUNDS_RC})
target_link_libraries(lithium PRIVATE lithium_core imgui_lib d3d11 dxgi dwmapi winmm mfplat mfreadwrite mfuuid shlwapi ole32)

target_include_directories(lithium PRIVATE src)

enable_testing()
add_executable(test_math tests/test_math.cpp)
target_link_libraries(test_math PRIVATE lithium_core)
add_test(NAME math COMMAND test_math)
