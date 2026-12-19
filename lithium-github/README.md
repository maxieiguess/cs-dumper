# lithium

Windows x64 / C++20 project using MSVC, CMake, Dear ImGui, and nlohmann/json.

## Build on Windows

Install Visual Studio 2022 with **Desktop development with C++**, the Windows 10/11 SDK, and CMake 3.24 or newer.

Run `build.cmd`, or run these commands from this directory:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The executable is `build/Release/lithium.exe`.

## Dependency / offline note

Dear ImGui, stb_image, Font Awesome, and the sound resources are included in this repository. The current source uses nlohmann/json 3.11.3 through CMake FetchContent, so the first configure needs internet access unless that dependency is already present in CMake's FetchContent cache. This repository is not fully offline/self-contained yet.

GitHub Actions builds the project on Windows and publishes the executable as a workflow artifact.
