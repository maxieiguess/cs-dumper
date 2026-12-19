Drop .mp4 files here (hit sounds, kill sounds). Every .mp4 in this folder is embedded into lithium.exe when it is built.
CMake scans this folder each time it configures, so re-run the build after adding or removing files.
At run time, .mp4 files that sit next to lithium.exe are picked up as well. Only the audio track is used.
