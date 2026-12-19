#pragma once
// Hit / kill sounds from .mp4 files: the ones embedded into the exe at build time (src/sounds/*.mp4) plus any .mp4
// next to the exe. The audio track is decoded once in the background with Windows Media Foundation.
#include <string>
#include <vector>

namespace li::sounds {

void Init();                        // scans and starts decoding in the background (call once)
std::vector<std::string> Names();   // available sounds, lower-case file names without extension
bool Play(const std::string& name, float volume);  // false if the name is unknown or not decoded yet

}  // namespace li::sounds
