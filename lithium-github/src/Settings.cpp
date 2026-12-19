#include "Settings.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace li {

NLOHMANN_JSON_SERIALIZE_ENUM(BindMode, {{BindMode::Always, "always"}, {BindMode::Hold, "hold"}, {BindMode::Toggle, "toggle"}})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(KeyBind, key, mode)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Esp, enabled, bind, boxes, boxStyle, boxThickness, boxOutline,
                                                boxFill, fillAlpha, health, healthText, names, distance, headDot,
                                                headDotSize, snaplines, snapOrigin, snapThickness, teammates,
                                                maxDistance, textScale, smoothing, skeleton, skeletonThickness, bombCarrier, visibleColorOn, visibleColor, enemyColor, teamColor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Bomb, enabled, bind, worldMarker, banner, bannerY, color)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Weapons, enabled, bind, marker, names, distance, maxDistance, textScale, color)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Arrows, enabled, bind, radius, size, outline, teammates, showDistance,
                                                maxDistance, opacity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Trajectory, enabled, bind, trail, prediction, heldPreview, floorAtFeet,
                                                landingMarker, trailSeconds, predictSeconds, thickness, trailColor, predictColor,
                                                previewColor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Aim, enabled, bind, fov, smoothMs, targetTeam, aimPoint,
                                                customHeight, compensateRecoil, onlyWhileFiring, stickiness, drawFov,
                                                predict, drawTarget, fovColor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Rage, enabled, bind, fov, priority, onlyVisible, targetMode, hitbox, bodyHeight,
                                                smoothMs, targetTeam, maxDistance, autoStop, stopSpeed, autoFire,
                                                fireIntervalMs, fireToleranceDeg, fireHoldMs, baimBelowHp, stickyTarget,
                                                fireOnlyVisible, fireDelayMs, drawTarget)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Rcs, enabled, bind, pitchScale, yawScale)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TriggerTuning, delayMs, jitterMs, holdMs, teamCheck, onlyHead, headRadius, onlyVisible,
                                                autoStop, stopSpeed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WeaponTrigger, weapon, enabled, allow, tuning)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Trigger, enabled, bind, delayMs, jitterMs, holdMs, teamCheck, onlyHead,
                                                headRadius, onlyVisible, autoStop, stopSpeed, forwardKey, backKey, leftKey, rightKey,
                                                weapons)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Bhop, enabled, bind, autoHold, holdMs)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Hit, enabled, bind, killSound, hitSoundName, killSoundName, volume)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::NoFlash, enabled, bind, maxAlpha)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Fov, enabled, bind, fov)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Spectators, enabled, bind, x, y)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Spotify, enabled, x, y)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Watermark, enabled, x, y, anchor, margin, showText, text, showFps,
                                                showFrameTime, showClock, clock24h, showSeconds, showDate, showStatus,
                                                separator, scale, padding, rounding, bgOpacity, border, accentBar,
                                                accentThickness, textShadow, useThemeAccent, accentColor, textColor, bgColor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings::Theme, accent)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings, esp, bomb, weapons, arrows, trajectory, aim, rage, rcs, trigger, bhop, hit, noFlash, fov,
                                                spectators, spotify, watermark, theme, menuKey, allowBuildMismatch)

bool SaveSettings(const Settings& s, const std::wstring& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const nlohmann::json j = s;
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << j.dump(2);
    return static_cast<bool>(out);
}

bool LoadSettings(Settings& s, const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    try {
        Settings loaded = j.get<Settings>();
        s = loaded;
    } catch (const nlohmann::json::exception&) {
        return false;
    }
    return true;
}

}  // namespace li
