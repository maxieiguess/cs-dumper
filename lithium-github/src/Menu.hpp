#pragma once
#include <string>
#include <vector>

#include <imgui.h>

#include "Settings.hpp"

namespace li {

struct MenuInfo {
    // inputs (filled by the app each frame)
    bool attached = false;
    bool offsetsLoading = false;
    std::string offsetStatus;
    std::string offsetSource;
    int dumpBuild = -1;
    std::string dumpTimestamp;
    int runningBuild = -1;
    std::string gate;
    std::string boneStatus;
    std::string configPath;
    std::vector<std::string> missing;
    std::vector<std::string> overridden;
    std::vector<std::string> profiles;  // saved config profile names, sorted
    std::vector<int> profileKeys;       // hotkey of each profile (virtual key, 0 = none), parallel to profiles
    std::string activeProfile;          // last profile loaded this run
    std::string profileStatus;          // result of the last profile action
    std::string activeWeapon;           // designer name of the weapon in the local player's hands, "" when unknown
    // outputs (set by the menu)
    enum class ProfileAction { None, Load, Save, Delete };
    ProfileAction profileAction = ProfileAction::None;
    std::string profileName;  // target of profileAction
    bool profileHotkeyChanged = false;
    std::string profileHotkeyName;
    int profileHotkeyKey = 0;
    bool refetchRequested = false;
    bool saveRequested = false;
    bool loadRequested = false;
    bool resetRequested = false;
    bool quitRequested = false;
};

// The control panel: an ImGui window whose widgets are drawn by hand with the window's draw list (rounded rectangles,
// multi-stop gradients, Font Awesome icons) and animated with ImLerp.
class Menu {
public:
    // Registers every font (must run before the first ImGui frame): the HUD font becomes ImGui's default.
    void Setup();
    void SelectTab(int tab);  // 0..7, used by the offscreen self-test
    // Draws the panel. Returns true when a setting was edited.
    bool Draw(Settings& cfg, MenuInfo& info, ImVec2 screen);

private:
    bool placed_ = false;
    int tab_ = 0;
    ImVec2 pos_{0, 0};
};

}  // namespace li
