#pragma once
// Named config profiles. Each profile is a full settings file, <dir>/<name>.json; the hotkey that switches to a
// profile lives in <dir>/hotkeys.json (profile name -> virtual key) so loading a profile never moves its own hotkeys.
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "Settings.hpp"

namespace li {

// What a profile must not overwrite when it is loaded: the menu key (it would move under the user's hand), the build
// mismatch override and the interface theme. Everything else comes from the profile.
inline Settings ApplyProfile(const Settings& current, Settings profile) {
    profile.menuKey = current.menuKey;
    profile.allowBuildMismatch = current.allowBuildMismatch;
    profile.theme = current.theme;
    return profile;
}

class ProfileStore {
public:
    explicit ProfileStore(std::filesystem::path dir);

    // A file-name-safe profile name: letters, digits, space, '-', '_' and '.', at most 40 characters, trimmed. Empty
    // when nothing usable is left or the name is reserved (the hotkey file, Windows device names).
    static std::string SanitizeName(const std::string& raw);

    std::vector<std::string> List() const;  // sorted, case-insensitive
    bool Save(const std::string& name, const Settings& s) const;
    bool Load(const std::string& name, Settings& out) const;  // out is untouched on failure
    bool Delete(const std::string& name);                      // also drops the profile's hotkey

    int Hotkey(const std::string& name) const;  // 0 = none
    void SetHotkey(const std::string& name, int vk);
    const std::map<std::string, int>& Hotkeys() const { return keys_; }

private:
    std::filesystem::path PathFor(const std::string& name) const;
    void SaveKeys() const;

    std::filesystem::path dir_;
    std::map<std::string, int> keys_;
};

}  // namespace li
