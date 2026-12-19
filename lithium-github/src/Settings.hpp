#pragma once
#include <array>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace li {

using Color4 = std::array<float, 4>;

enum class BindMode : int { Always = 0, Hold = 1, Toggle = 2 };

struct KeyBind {
    int key = 0;
    BindMode mode = BindMode::Always;
};

// Triggerbot tuning, the part that can differ per weapon. The global tuning applies to every weapon without a profile.
// headRadius and stopSpeed are user tuning knobs, not game data.
struct TriggerTuning {
    int delayMs = 25;
    int jitterMs = 0;
    int holdMs = 45;
    bool teamCheck = true;
    bool onlyHead = false;      // fire only while the crosshair ray passes through a sphere around the head bone
    float headRadius = 5.0f;    // units, radius of that sphere
    bool onlyVisible = false;   // fire only at targets the game reports as spotted by you
    bool autoStop = false;      // counter-strafe below stopSpeed before shooting
    float stopSpeed = 30.0f;    // units / s, horizontal
};

// A per-weapon override of the global triggerbot tuning.
struct WeaponTrigger {
    std::string weapon;   // designer name of the active weapon, e.g. "weapon_ak47"
    bool enabled = true;  // profile in use; off falls back to the global tuning
    bool allow = true;    // false: the triggerbot never fires while this weapon is active
    TriggerTuning tuning;
};

// Every feature starts disabled. Widget positions are fractions of the game window (top-left corner).
struct Settings {
    struct Esp {
        bool enabled = false;
        KeyBind bind;
        bool boxes = true;
        int boxStyle = 0;  // 0 full, 1 corners
        float boxThickness = 1.5f;
        bool boxOutline = true;
        bool boxFill = false;
        float fillAlpha = 1.0f;  // opacity at the bottom edge of the gradient fill; it fades to clear towards the top
        bool health = true;
        bool healthText = false;
        bool names = true;
        bool distance = true;
        bool headDot = true;
        float headDotSize = 2.5f;
        bool snaplines = false;
        int snapOrigin = 0;  // 0 bottom, 1 center, 2 top
        float snapThickness = 1.0f;
        bool teammates = false;
        float maxDistance = 0.0f;  // meters, 0 = unlimited
        float textScale = 1.0f;
        bool skeleton = false;
        float skeletonThickness = 1.0f;
        bool bombCarrier = false;  // tag the player carrying the bomb (drawn even for a teammate), uses the bomb color
        bool visibleColorOn = false;  // tint enemies the game reports as visible to you
        Color4 visibleColor{1.00f, 0.90f, 0.30f, 1.00f};
        float smoothing = 0.35f;  // 0 = raw capture, higher = steadier boxes (world-space filter, up to ~50 ms)
        Color4 enemyColor{0.33f, 0.85f, 0.55f, 1.0f};
        Color4 teamColor{0.55f, 0.70f, 1.00f, 1.0f};
    } esp;

    struct Bomb {
        bool enabled = false;
        KeyBind bind;
        bool worldMarker = true;
        bool banner = true;
        float bannerY = 18.0f;  // pixels from the top
        Color4 color{1.00f, 0.35f, 0.35f, 1.0f};
    } bomb;

    // Weapons lying on the ground.
    struct Weapons {
        bool enabled = false;
        KeyBind bind;
        bool marker = true;
        bool names = true;
        bool distance = true;
        float maxDistance = 0.0f;  // meters, 0 = unlimited
        float textScale = 1.0f;
        Color4 color{0.95f, 0.85f, 0.40f, 1.0f};
    } weapons;

    // Arrows on a ring around the crosshair pointing at players outside the screen.
    struct Arrows {
        bool enabled = false;
        KeyBind bind;
        float radius = 220.0f;  // pixels from the screen centre
        float size = 14.0f;     // pixels, tip to base
        bool outline = true;
        bool teammates = false;
        bool showDistance = false;
        float maxDistance = 0.0f;  // meters, 0 = unlimited
        float opacity = 0.9f;
    } arrows;

    // Thrown grenade trails and predicted flight, plus the preview for the grenade in hand.
    struct Trajectory {
        bool enabled = false;
        KeyBind bind;
        bool trail = true;          // where a thrown grenade has been
        bool prediction = true;     // where a thrown grenade is going, free flight without bounces
        bool heldPreview = true;    // arc of the grenade in hand, needs grenade_throw_speed in overrides.json
        bool floorAtFeet = true;    // the held preview ends at the height of your feet (no collision data is read)
        bool landingMarker = true;
        float trailSeconds = 1.5f;
        float predictSeconds = 2.5f;
        float thickness = 1.5f;
        Color4 trailColor{0.55f, 0.70f, 1.00f, 1.0f};
        Color4 predictColor{1.00f, 0.55f, 0.30f, 1.0f};
        Color4 previewColor{0.95f, 0.95f, 0.95f, 1.0f};
    } trajectory;

    struct Aim {
        bool enabled = false;
        KeyBind bind{VK_XBUTTON1, BindMode::Hold};
        float fov = 4.0f;
        float smoothMs = 70.0f;
        bool targetTeam = false;
        int aimPoint = 0;          // 0 head, 1 custom height
        float customHeight = 0.8f; // fraction of eye height above the origin
        bool compensateRecoil = true;
        bool onlyWhileFiring = false;
        float stickiness = 0.6f;   // fov multiplier for the locked target, lower = stickier
        bool drawFov = true;
        bool predict = true;       // lead moving targets so the smoothing lag does not trail them
        bool drawTarget = false;   // ring on the point being aimed at
        Color4 fovColor{0.33f, 0.85f, 0.55f, 0.6f};
    } aim;

    // Rage aim: overrides the regular aimbot while its bind is active.
    struct Rage {
        bool enabled = false;
        KeyBind bind{VK_XBUTTON1, BindMode::Hold};
        float fov = 0.0f;          // degrees, 0 = whole view; 360 covers every direction
        bool priority = true;      // visible first, then lowest health, then closest (overrides targetMode)
        bool onlyVisible = false;  // skip targets the game does not report as visible
        int targetMode = 0;        // 0 closest to crosshair, 1 closest distance, 2 lowest health
        int hitbox = 0;            // 0 head, 1 chest, 2 pelvis
        float bodyHeight = 0.55f;  // fallback body point when no skeleton is readable: fraction of eye height above the origin
        int baimBelowHp = 0;       // 0 = off; head aim switches to the chest at or under this health
        bool stickyTarget = true;  // keep the current target while it stays valid
        bool fireOnlyVisible = false;  // aim at everything in range, shoot only at targets the game reports visible
        int fireDelayMs = 0;       // wait this long after locking a target before the first shot
        bool drawTarget = false;   // ring on the point rage aims at
        float smoothMs = 0.0f;     // 0 = instant snap
        bool targetTeam = false;
        float maxDistance = 0.0f;  // metres, 0 = unlimited
        bool autoStop = false;     // counter-strafe (with the trigger's movement keys) until under stopSpeed before auto fire
        float stopSpeed = 30.0f;   // units / s, horizontal
        bool autoFire = true;
        int fireIntervalMs = 90;
        float fireToleranceDeg = 0.8f;
        int fireHoldMs = 35;
    } rage;

    struct Rcs {
        bool enabled = false;
        KeyBind bind;
        float pitchScale = 2.0f;
        float yawScale = 2.0f;
    } rcs;

    // The TriggerTuning base is the global tuning.
    struct Trigger : TriggerTuning {
        bool enabled = false;
        KeyBind bind{VK_XBUTTON2, BindMode::Hold};
        // Keys auto stop presses to brake; set them to your own movement binds.
        int forwardKey = 'W';
        int backKey = 'S';
        int leftKey = 'A';
        int rightKey = 'D';
        std::vector<WeaponTrigger> weapons;
    } trigger;

    struct Bhop {
        bool enabled = false;
        KeyBind bind;
        bool autoHold = true;  // release as soon as the game registers the jump (takeoff seen) instead of a fixed hold
        int holdMs = 20;  // how long each jump press is held before it is released again
    } bhop;

    struct Hit {
        bool enabled = false;
        KeyBind bind;
        bool killSound = false;
        std::string hitSoundName;   // an .mp4 from Sounds (file name without extension); empty = system beep
        std::string killSoundName;
        float volume = 0.7f;
    } hit;

    struct NoFlash {
        bool enabled = false;
        KeyBind bind;
        float maxAlpha = 0.0f;  // flash alpha cap written to the pawn
    } noFlash;

    struct Fov {
        bool enabled = false;
        KeyBind bind;
        int fov = 90;
    } fov;

    struct Spectators {
        bool enabled = false;
        KeyBind bind;
        float x = 0.84f;
        float y = 0.10f;
    } spectators;

    struct Spotify {
        bool enabled = false;
        float x = 0.01f;
        float y = 0.88f;
    } spotify;

    struct Watermark {
        bool enabled = false;
        float x = 0.006f;  // fractions of the screen, used while anchor == 0 (drag it with the menu open)
        float y = 0.012f;
        int anchor = 0;         // 0 free (dragged), 1 top left, 2 top right, 3 bottom left, 4 bottom right, 5 top centre
        float margin = 12.0f;   // pixels from the screen edge for the anchored positions

        // content
        bool showText = true;
        std::string text = "lithium";
        bool showFps = true;
        bool showFrameTime = false;
        bool showClock = false;
        bool clock24h = true;
        bool showSeconds = false;
        bool showDate = false;
        bool showStatus = false;  // game attached / not running
        int separator = 0;        // 0 "|", 1 "-", 2 "/", 3 "::", 4 "·"

        // look
        float scale = 1.0f;
        float padding = 8.0f;
        float rounding = 0.0f;
        float bgOpacity = 0.9f;
        bool border = true;
        int accentBar = 1;  // 0 none, 1 top, 2 bottom, 3 left
        float accentThickness = 2.0f;
        bool textShadow = false;
        bool useThemeAccent = true;
        Color4 accentColor{0.18f, 0.55f, 0.38f, 1.0f};
        Color4 textColor{0.88f, 0.88f, 0.88f, 1.0f};
        Color4 bgColor{0.085f, 0.085f, 0.09f, 1.0f};
    } watermark;

    struct Theme {
        Color4 accent{0.18f, 0.55f, 0.38f, 1.0f};  // pine
    } theme;

    int menuKey = VK_INSERT;
    bool allowBuildMismatch = false;
};

struct ResolvedTrigger {
    const TriggerTuning* tuning;     // never null
    bool allowed;                    // false: do not fire with the active weapon
    const WeaponTrigger* profile;    // null when the global tuning applies
};

// The weapon's own profile when one exists and is enabled, otherwise the global tuning (applies to every weapon).
inline ResolvedTrigger ResolveTrigger(const Settings::Trigger& t, std::string_view activeWeapon) {
    if (!activeWeapon.empty()) {
        for (const WeaponTrigger& w : t.weapons)
            if (w.enabled && w.weapon == activeWeapon) return {&w.tuning, w.allow, &w};
    }
    return {&t, true, nullptr};
}

class SettingsStore {
public:
    Settings Get() const {
        std::lock_guard lock(mutex_);
        return value_;
    }
    void Set(const Settings& s) {
        std::lock_guard lock(mutex_);
        value_ = s;
    }

private:
    mutable std::mutex mutex_;
    Settings value_;
};

// JSON persistence. Missing keys keep their defaults, so old configs survive new options.
bool SaveSettings(const Settings& s, const std::wstring& path);
bool LoadSettings(Settings& s, const std::wstring& path);

}  // namespace li
