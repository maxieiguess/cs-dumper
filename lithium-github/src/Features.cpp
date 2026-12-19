#include "Features.hpp"
#include "RageAim.hpp"
#include "Sounds.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <limits>
#include <random>
#include <map>
#include <memory>
#include <numbers>
#include <unordered_map>

#include <mmsystem.h>

namespace li {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kOnGroundFlag = 1u << 0;  // FL_ONGROUND
constexpr float kLatencySec = 0.012f;         // capture to game-frame delay added to the target lead
constexpr float kLockDeg = 0.15f;             // inside this error the aimbot snaps the last bit

bool KeyDown(int vk) { return vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool GameIsForeground(DWORD pid) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == pid;
}

void SendMouseLeft(bool down) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &in, sizeof(in));
}

void SendSpace(bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_SPACE, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof(in));
}

void SendKey(int vk, bool down) {
    if (vk <= 0) return;
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
    if (in.ki.wScan == 0) return;
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof(in));
}

// Plays the chosen .mp4 sound (decoded in the background); falls back to a system beep when none is chosen.
void PlayCue(const std::string& name, float volume, UINT fallback) {
    if (name.empty() || !sounds::Play(name, volume)) MessageBeep(fallback);
}

struct State {
    Clock::time_point lastStatusCapture{};
    // triggerbot
    uintptr_t seenPawn = 0;
    Clock::time_point seenAt{};
    int seenDelayMs = 0;
    bool trigDown = false;
    Clock::time_point trigReleaseAt{};
    Clock::time_point lastShot{};
    // triggerbot auto-stop: the counter-strafe keys currently held by us (virtual keys, 0 = not held)
    std::array<int, 4> stopKeys{};
    Clock::time_point stopSince{};
    // rage auto-stop keeps its own state so it cannot be released by the triggerbot branch
    std::array<int, 4> rageStopKeys{};
    Clock::time_point rageStopSince{};
    bool rageStopBlocked = false;
    Clock::time_point rageLockSince{};
    bool stopBlocked = false;  // the stop timed out on this target: no firing until the target is lost
    // aimbot
    struct Track {
        Vec3 last{};
        Vec3 vel{};
        Clock::time_point lastChange{};
        bool valid = false;
    };
    std::unordered_map<uintptr_t, Track> tracks;
    // hit sounds: last seen enemy health per pawn, and when the local player last held fire
    std::unordered_map<uintptr_t, int> enemyHealth;
    Clock::time_point lastFireAt{};
    uintptr_t lockedPawn = 0;
    Clock::time_point lastAimTick{};
    // rcs
    Angles oldPunch{};
    bool rcsActive = false;
    // sounds
    std::optional<int> lastDamage;
    std::optional<int> lastKills;
    // fov: the original is saved before the first write and only restored on the same controller
    bool fovSaved = false;
    uintptr_t fovController = 0;
    int32_t fovOrig = 0;
    Clock::time_point lastFov{};
};

// World-space velocity of a target point, estimated from how it changed between captures. Only a changed position
// updates the estimate: the game moves players once per frame while the capture loop runs faster than that.
Vec3 TrackVelocity(State& st, uintptr_t pawn, Vec3 point, Clock::time_point now) {
    State::Track& t = st.tracks[pawn];
    if (!t.valid) {
        t = {point, {}, now, true};
        return {};
    }
    const float moved = Distance(point, t.last);
    const float dt = std::chrono::duration<float>(now - t.lastChange).count();
    if (moved > 0.01f) {
        if (dt > 0.0005f && dt < 0.25f) {
            const Vec3 inst = (point - t.last) * (1.0f / dt);
            t.vel = t.vel + (inst - t.vel) * 0.5f;
            const float speed = Length(t.vel);
            if (speed > 600.0f) t.vel = t.vel * (600.0f / speed);  // teleports and respawns are not motion
        } else {
            t.vel = {};
        }
        t.last = point;
        t.lastChange = now;
    } else if (dt > 0.04f) {  // a few frames without movement: the old velocity would lead the aim past the target
        t.vel = {};
    }
    return t.vel;
}

// Prediction lead for a point, capped so a stale or spiky velocity estimate cannot push the aim off the hitbox
// (strafe reversals and stops are where the estimate lags). 4 units is a tuning value, not game data.
Vec3 Lead(Vec3 vel, float seconds) {
    // Under 40 u/s the estimate is mostly bone and tick noise: leading by it makes the aim shake on a standing target.
    // Ramp the lead in between 40 and 80 u/s instead of switching it on: a hard threshold made the aim point jump
    // every time the noisy estimate crossed it, which showed up as jitter.
    const float speed = Length(vel);
    if (speed < 40.0f) return {};
    const float ramp = std::min((speed - 40.0f) / 40.0f, 1.0f);
    Vec3 d = vel * (seconds * ramp);
    const float len = Length(d);
    constexpr float kMaxLead = 4.0f;
    return len > kMaxLead ? d * (kMaxLead / len) : d;
}

}  // namespace

FeatureRunner::FeatureRunner(const Process& process, std::shared_ptr<const OffsetSet> offsets,
                             const SettingsStore& settings, BindEngine& binds, SnapshotHub& hub)
    : proc_(process), offsets_(offsets), settings_(settings), binds_(binds), hub_(hub), reader_(process, offsets) {
    thread_ = std::jthread([this](std::stop_token st) { Loop(st); });
    bhopThread_ = std::jthread([this](std::stop_token st) { BhopLoop(st); });
}

FeatureRunner::~FeatureRunner() {
    thread_.request_stop();
    bhopThread_.request_stop();
    if (thread_.joinable()) thread_.join();
    if (bhopThread_.joinable()) bhopThread_.join();
}

void FeatureRunner::Loop(std::stop_token stop) {
    State st;
    const OffsetSet& o = *offsets_;
    std::mt19937 rng{std::random_device{}()};
    timeBeginPeriod(1);

    const auto releaseStop = [&] {
        for (int& vk : st.stopKeys) {
            if (vk != 0) SendKey(vk, false);
            vk = 0;
        }
    };
    const auto releaseRageStop = [&] {
        for (int& vk : st.rageStopKeys) {
            if (vk != 0) SendKey(vk, false);
            vk = 0;
        }
    };
    const auto releaseHeld = [&] {
        releaseStop();
        releaseRageStop();
        st.rageStopBlocked = false;
        st.stopBlocked = false;
        if (st.trigDown) {
            SendMouseLeft(false);
            st.trigDown = false;
        }
        st.lockedPawn = 0;
        st.rcsActive = false;
    };

    while (!stop.stop_requested()) {
        const auto now = Clock::now();
        const Settings cfg = settings_.Get();
        const bool focused = GameIsForeground(proc_.Pid());
        if (!proc_.IsAlive()) break;

        binds_.Poll(cfg, focused);
        const auto on = [&](bool enabled, BindId id) { return enabled && binds_.Active(id); };
        const bool rageOn = on(cfg.rage.enabled, BindId::Rage);
        const bool aimOn = on(cfg.aim.enabled, BindId::Aim) && !rageOn;  // rage takes over from the legacy aimbot
        const bool rcsOn = on(cfg.rcs.enabled, BindId::Rcs);
        const bool trigOn = on(cfg.trigger.enabled, BindId::Trigger);
        const bool hitOn = on(cfg.hit.enabled, BindId::Hit);
        const bool flashOn = on(cfg.noFlash.enabled, BindId::NoFlash);
        const bool fovOn = on(cfg.fov.enabled, BindId::Fov) && o.desiredFov.Has();

        // A held trigger click is always released on schedule or when the game loses focus.
        if (st.trigDown && (!focused || now >= st.trigReleaseAt)) {
            SendMouseLeft(false);
            st.trigDown = false;
        }

        const bool anyActive = rageOn || aimOn || rcsOn || trigOn || hitOn || flashOn || fovOn;
        const bool weaponsOn = cfg.weapons.enabled && binds_.Active(BindId::Weapons);
        const bool arrowsOn = cfg.arrows.enabled && binds_.Active(BindId::Arrows);
        const bool trajOn = cfg.trajectory.enabled && binds_.Active(BindId::Trajectory);
        WorldWant world;
        world.weapons = weaponsOn;
        world.projectiles = trajOn && (cfg.trajectory.trail || cfg.trajectory.prediction);
        world.heldGrenade = trajOn && cfg.trajectory.heldPreview;
        world.bombCarrier = cfg.esp.enabled && binds_.Active(BindId::Esp) && cfg.esp.bombCarrier;
        world.activeWeapon = cfg.trigger.enabled;  // also feeds the menu's "add profile for current weapon" button
        const bool hudWanted = (cfg.esp.enabled && binds_.Active(BindId::Esp)) || (cfg.bomb.enabled && binds_.Active(BindId::Bomb)) ||
                               (cfg.spectators.enabled && binds_.Active(BindId::Spectators)) || weaponsOn || arrowsOn || trajOn;
        if (!anyActive && !hudWanted && !st.fovSaved) {
            releaseHeld();
            st.lastDamage.reset();
            st.lastKills.reset();
            if (now - st.lastStatusCapture > std::chrono::milliseconds(500)) {  // keeps the menu's status line fresh
                st.lastStatusCapture = now;
                WorldWant idle;
                idle.activeWeapon = world.activeWeapon;
                hub_.Publish(reader_.Capture(cfg.allowBuildMismatch, idle));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }

        const Snapshot snap = reader_.Capture(cfg.allowBuildMismatch, world);
        hub_.Publish(snap);  // the overlay draws this copy; it never touches game memory itself
        if (!snap.gate.empty() || !snap.localAlive) {
            releaseHeld();
            st.lastDamage.reset();
            st.lastKills.reset();
            st.fovSaved = false;  // pawn is gone or unverifiable: never write saved values back blindly
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        // World FOV through the controller's desired FOV.
        if (o.desiredFov.Has()) {
            const uintptr_t addr = snap.localController + o.desiredFov.Get();
            if (fovOn) {
                if (!st.fovSaved || st.fovController != snap.localController) {
                    if (auto v = proc_.Read<int32_t>(addr); v && *v > 0 && *v < 180) {
                        st.fovOrig = *v;
                        st.fovController = snap.localController;
                        st.fovSaved = true;
                    }
                }
                if (st.fovSaved && now - st.lastFov > std::chrono::milliseconds(50)) {
                    const int32_t want = std::clamp(cfg.fov.fov, 30, 160);
                    if (auto v = proc_.Read<int32_t>(addr); v && *v != want) proc_.Write<int32_t>(addr, want);
                    st.lastFov = now;
                }
            } else if (st.fovSaved) {
                if (st.fovController == snap.localController) proc_.Write<int32_t>(addr, st.fovOrig);
                st.fovSaved = false;
            }
        }

        // Sounds. The match-stats counters only change when the game syncs them at round start, so hits are detected
        // live instead: an enemy's health dropped within a short window after the local player fired.
        if (KeyDown(VK_LBUTTON) || st.trigDown) st.lastFireAt = now;
        if (hitOn && focused) {
            constexpr auto kFireWindow = std::chrono::milliseconds(250);  // tuning value, covers shot-to-damage latency
            const bool recentlyFired = st.lastFireAt != Clock::time_point{} && now - st.lastFireAt <= kFireWindow;
            bool hitSeen = false, killSeen = false;
            std::unordered_map<uintptr_t, int> health;
            for (const auto& p : snap.players) {
                if (p.team == snap.localTeam) continue;
                health[p.pawn] = p.health;
                const auto prev = st.enemyHealth.find(p.pawn);
                if (prev == st.enemyHealth.end() || !recentlyFired) continue;
                if (prev->second > 0 && p.health < prev->second) {
                    if (p.health <= 0) killSeen = true;
                    else hitSeen = true;
                }
            }
            st.enemyHealth = std::move(health);
            if (killSeen && cfg.hit.killSound) PlayCue(cfg.hit.killSoundName, cfg.hit.volume, MB_ICONEXCLAMATION);
            else if (killSeen || hitSeen) PlayCue(cfg.hit.hitSoundName, cfg.hit.volume, MB_ICONASTERISK);
        } else {
            st.enemyHealth.clear();
        }

        // No flash: cap the flash alpha on the local pawn.
        if (flashOn && o.flashMaxAlpha.Has()) {
            const uintptr_t addr = snap.localPawn + o.flashMaxAlpha.Get();
            const float cap = std::clamp(cfg.noFlash.maxAlpha, 0.0f, 255.0f);
            auto alpha = proc_.Read<float>(addr);
            if (alpha && std::isfinite(*alpha) && std::fabs(*alpha - cap) > 0.01f) proc_.Write<float>(addr, cap);
        }

        if (!focused) {
            releaseHeld();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }

        // Triggerbot: the active weapon's own profile when there is one, otherwise the global tuning.
        if (!trigOn) {
            releaseStop();
            st.stopBlocked = false;
        } else if (!st.trigDown) {
            const ResolvedTrigger rt = ResolveTrigger(cfg.trigger, snap.activeWeapon);
            const TriggerTuning& tt = *rt.tuning;
            const PlayerInfo* target = nullptr;
            if (rt.allowed && snap.crosshairPawn != 0) {
                for (const auto& p : snap.players) {
                    if (p.pawn == snap.crosshairPawn) {
                        target = &p;
                        break;
                    }
                }
            }
            bool valid = target && (!tt.teamCheck || target->team != snap.localTeam) && target->health > 0;
            if (valid && tt.onlyVisible && !target->visible) valid = false;
            if (valid && tt.onlyHead) {
                // The crosshair ray (view + recoil punch) must pass through a sphere around the head bone.
                valid = false;
                if (target->head) {
                    Angles aim = snap.viewAngles;
                    if (snap.punch) {
                        aim.pitch += snap.punch->pitch * 2.0f;
                        aim.yaw += snap.punch->yaw * 2.0f;
                    }
                    valid = RayHitsSphere(snap.localEye, ViewForward(aim), *target->head, tt.headRadius);
                }
            }

            if (!valid) {
                st.seenPawn = 0;
                st.stopBlocked = false;
                releaseStop();
            } else {
                if (st.seenPawn != target->pawn) {
                    st.seenPawn = target->pawn;
                    st.seenAt = now;
                    st.seenDelayMs = tt.delayMs + (tt.jitterMs > 0 ? static_cast<int>(rng() % (tt.jitterMs + 1)) : 0);
                    st.stopBlocked = false;
                }

                // Auto-stop: counter-strafe until the local speed is under the threshold, then fire.
                bool moving = false;
                if (tt.autoStop && snap.localVelocity) {
                    const Vec3 v = *snap.localVelocity;
                    const float speed = std::sqrt(v.x * v.x + v.y * v.y);
                    moving = speed > tt.stopSpeed;
                }
                if (moving && !st.stopBlocked) {
                    const bool wasStopping = std::any_of(st.stopKeys.begin(), st.stopKeys.end(), [](int k) { return k != 0; });
                    if (!wasStopping) st.stopSince = now;
                    if (now - st.stopSince > std::chrono::milliseconds(400)) {
                        st.stopBlocked = true;  // could not stop in time: let go, do not fire on this target
                        releaseStop();
                    } else {
                        const CounterKeys ck = CounterStrafeKeys(*snap.localVelocity, snap.viewAngles.yaw, std::max(tt.stopSpeed * 0.5f, 5.0f));
                        const int want[4] = {ck.forward ? cfg.trigger.forwardKey : 0, ck.back ? cfg.trigger.backKey : 0,
                                             ck.left ? cfg.trigger.leftKey : 0, ck.right ? cfg.trigger.rightKey : 0};
                        for (int i = 0; i < 4; ++i) {
                            if (want[i] == st.stopKeys[i]) continue;
                            if (st.stopKeys[i] != 0) SendKey(st.stopKeys[i], false);
                            if (want[i] != 0) SendKey(want[i], true);
                            st.stopKeys[i] = want[i];
                        }
                    }
                } else {
                    releaseStop();
                }

                if (!moving && !st.stopBlocked && now - st.seenAt >= std::chrono::milliseconds(st.seenDelayMs) &&
                    now - st.lastShot >= std::chrono::milliseconds(tt.holdMs + 10)) {
                    SendMouseLeft(true);
                    st.trigDown = true;
                    st.trigReleaseAt = now + std::chrono::milliseconds(tt.holdMs);
                    st.lastShot = now;
                }
            }
        }

        // Aimbot: frame-rate independent approach toward the best target inside the FOV.
        const float dtMs = std::chrono::duration<float, std::milli>(now - st.lastAimTick).count();
        st.lastAimTick = now;
        bool aiming = false;
        const bool aimAllowed = aimOn && (!cfg.aim.onlyWhileFiring || KeyDown(VK_LBUTTON));
        if (aimAllowed && dtMs < 100.0f) {
            const PlayerInfo* best = nullptr;
            Angles bestDesired{};
            float bestFov = cfg.aim.fov;
            for (const auto& p : snap.players) {
                if (!cfg.aim.targetTeam && p.team == snap.localTeam) continue;
                Vec3 point;
                if (cfg.aim.aimPoint == 1) point = p.origin + (p.eye - p.origin) * cfg.aim.customHeight;
                else point = p.head ? *p.head : p.eye;  // eye position stands in for the head until bones calibrate
                if (cfg.aim.predict) {
                    const Vec3 vel = TrackVelocity(st, p.pawn, point, now);
                    point = point + Lead(vel, cfg.aim.smoothMs * 0.001f + kLatencySec);
                }
                Angles desired = CalcAngles(snap.localEye, point);
                if (snap.punch && cfg.aim.compensateRecoil) {
                    desired.pitch -= snap.punch->pitch * cfg.rcs.pitchScale;
                    desired.yaw -= snap.punch->yaw * cfg.rcs.yawScale;
                }
                desired = NormalizeAngles(desired);
                float fov = AngularDistance(snap.viewAngles, desired);
                if (p.pawn == st.lockedPawn) fov *= cfg.aim.stickiness;
                if (fov < bestFov) {
                    bestFov = fov;
                    best = &p;
                    bestDesired = desired;
                }
            }
            if (best) {
                st.lockedPawn = best->pawn;
                // Inside a small error the view lands exactly on the target instead of creeping towards it.
                const Angles next = bestFov < kLockDeg ? bestDesired : ApproachAngles(snap.viewAngles, bestDesired, dtMs, cfg.aim.smoothMs);
                if (IsFinite(next)) proc_.Write<Angles>(snap.viewAnglesAddress, next);
                aiming = true;
            } else {
                st.lockedPawn = 0;
            }
        } else {
            st.lockedPawn = 0;
        }

        // Rage aim: instant (or smoothed) snap to the chosen target, optional auto-fire once the view has been locked on it.
        if (rageOn && dtMs < 100.0f) {
            const Settings::Rage& r = cfg.rage;
            const PlayerInfo* best = nullptr;
            Angles bestDesired{};
            float bestScore = std::numeric_limits<float>::max();
            float bestDist = 0.0f;
            const PlayerInfo* lockedCand = nullptr;
            Angles lockedDesired{};
            for (const auto& p : snap.players) {
                if ((!r.targetTeam && p.team == snap.localTeam) || p.health <= 0) continue;
                if (r.onlyVisible && !p.visible) continue;
                const float distM = Distance(snap.localEye, p.origin) * 0.0254f;
                if (r.maxDistance > 0.0f && distM > r.maxDistance) continue;
                const auto aimPoint = RageAimPoint(p, r.hitbox, r.baimBelowHp, r.bodyHeight);
                if (!aimPoint) continue;  // no bone (still calibrating, or the read failed) means no aim, not a guess
                Angles desired = NormalizeAngles(CalcAngles(snap.localEye, *aimPoint));
                const float err = AngularDistance(snap.viewAngles, desired);
                if (r.fov > 0.0f && err > r.fov) continue;
                // Priority: visible players first; among them the lowest health; equal health goes to the closest.
                // Without priority the chosen target mode scores on its own.
                const float score = r.priority ? (p.visible ? 0.0f : 1.0e6f) + static_cast<float>(p.health)
                                               : (r.targetMode == 1 ? distM : (r.targetMode == 2 ? static_cast<float>(p.health) : err));
                if (p.pawn == st.lockedPawn) {
                    lockedCand = &p;
                    lockedDesired = desired;
                }
                const bool better = score < bestScore || (r.priority && score == bestScore && distM < bestDist);
                if (better) {
                    bestScore = score;
                    bestDist = distM;
                    best = &p;
                    bestDesired = desired;
                }
            }
            // The current target keeps the lock while it still passes every filter; a new pick only happens once it
            // dies, leaves the fov or distance limit, or loses visibility. Stops the lock hopping between near-equal targets.
            if (r.stickyTarget && lockedCand) {
                best = lockedCand;
                bestDesired = lockedDesired;
            }
            if (best) {
                const bool wasLocked = st.lockedPawn == best->pawn;
                if (!wasLocked) st.rageLockSince = now;
                st.lockedPawn = best->pawn;
                // Inside a hundredth of a degree the view is already on the point: rewriting it every millisecond only
                // fights the game's own view update and the recoil sampling, which is what made the aim shake.
                constexpr float kRageDeadzoneDeg = 0.01f;
                if (AngularDistance(snap.viewAngles, bestDesired) >= kRageDeadzoneDeg) {
                    const Angles next = r.smoothMs <= 0.0f ? bestDesired : ApproachAngles(snap.viewAngles, bestDesired, dtMs, r.smoothMs);
                    if (IsFinite(next)) proc_.Write<Angles>(snap.viewAnglesAddress, next);
                }
                aiming = true;

                // Auto-stop: counter-strafe until the local speed is under the threshold; auto fire waits for it.
                bool moving = false;
                if (r.autoStop && snap.localVelocity) {
                    const Vec3 v = *snap.localVelocity;
                    moving = std::sqrt(v.x * v.x + v.y * v.y) > r.stopSpeed;
                }
                if (moving && !st.rageStopBlocked) {
                    const bool wasStopping = std::any_of(st.rageStopKeys.begin(), st.rageStopKeys.end(), [](int k) { return k != 0; });
                    if (!wasStopping) st.rageStopSince = now;
                    if (now - st.rageStopSince > std::chrono::milliseconds(400)) {
                        st.rageStopBlocked = true;  // could not stop in time: let go, no firing until the target is lost
                        releaseRageStop();
                    } else {
                        const CounterKeys ck = CounterStrafeKeys(*snap.localVelocity, snap.viewAngles.yaw, std::max(r.stopSpeed * 0.5f, 5.0f));
                        const int want[4] = {ck.forward ? cfg.trigger.forwardKey : 0, ck.back ? cfg.trigger.backKey : 0,
                                             ck.left ? cfg.trigger.leftKey : 0, ck.right ? cfg.trigger.rightKey : 0};
                        for (int i = 0; i < 4; ++i) {
                            if (want[i] == st.rageStopKeys[i]) continue;
                            if (st.rageStopKeys[i] != 0) SendKey(st.rageStopKeys[i], false);
                            if (want[i] != 0) SendKey(want[i], true);
                            st.rageStopKeys[i] = want[i];
                        }
                    }
                } else {
                    releaseRageStop();
                }

                if (r.autoFire && wasLocked && (!r.fireOnlyVisible || best->visible) && !moving && !st.rageStopBlocked && !st.trigDown &&
                    now - st.rageLockSince >= std::chrono::milliseconds(r.fireDelayMs) &&
                    AngularDistance(snap.viewAngles, bestDesired) <= r.fireToleranceDeg &&
                    now - st.lastShot >= std::chrono::milliseconds(std::max(r.fireIntervalMs, r.fireHoldMs + 5))) {
                    SendMouseLeft(true);
                    st.trigDown = true;
                    st.trigReleaseAt = now + std::chrono::milliseconds(r.fireHoldMs);
                    st.lastShot = now;
                }
            } else {
                releaseRageStop();
                st.rageStopBlocked = false;
                if (!aiming) st.lockedPawn = 0;
            }
        } else {
            releaseRageStop();
            st.rageStopBlocked = false;
        }

        for (auto it = st.tracks.begin(); it != st.tracks.end();) {
            it = (now - it->second.lastChange > std::chrono::seconds(2)) ? st.tracks.erase(it) : std::next(it);
        }

        // Recoil control while firing and not aiming.
        const bool firing = KeyDown(VK_LBUTTON) && snap.shotsFired && *snap.shotsFired > 1;
        if (rcsOn && snap.punch && firing && !aiming) {
            const Angles punch{snap.punch->pitch * cfg.rcs.pitchScale, snap.punch->yaw * cfg.rcs.yawScale};
            if (st.rcsActive) {
                Angles next{snap.viewAngles.pitch + st.oldPunch.pitch - punch.pitch,
                            snap.viewAngles.yaw + st.oldPunch.yaw - punch.yaw};
                next = NormalizeAngles(next);
                if (IsFinite(next)) proc_.Write<Angles>(snap.viewAnglesAddress, next);
            }
            st.oldPunch = punch;
            st.rcsActive = true;
        } else {
            st.rcsActive = false;
            st.oldPunch = {};
        }

        // Input features want ~1 kHz; a HUD-only load runs at ~300 Hz, which keeps the boxes current without
        // saturating a core with memory reads.
        std::this_thread::sleep_for(std::chrono::milliseconds(anyActive ? 1 : 2));
    }

    hub_.Clear();
    // Shutdown: release input, then restore the FOV write only if the same controller is still live.
    releaseHeld();
    if (st.fovSaved) {
        const Snapshot snap = reader_.Capture(settings_.Get().allowBuildMismatch);
        if (snap.gate.empty()) {
            if (st.fovSaved && o.desiredFov.Has() && st.fovController == snap.localController)
                proc_.Write<int32_t>(snap.localController + o.desiredFov.Get(), st.fovOrig);
        }
    }
    timeEndPeriod(1);
}

// Bunny hop on its own thread. Each pass reads one value (the local pawn's flags), so the jump press lands within a
// fraction of a millisecond of touching the ground instead of waiting for a full capture. The press is released after
// the configured hold, which gives the game a fresh key-down edge on every landing.
void FeatureRunner::BhopLoop(std::stop_token stop) {
    const OffsetSet& o = *offsets_;
    timeBeginPeriod(1);
    UniqueHandle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    const auto pause = [&](int micros) {
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(micros) * 10;
            if (SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer.get(), 50);
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::microseconds(micros));
    };

    bool down = false;
    Clock::time_point pressedAt{};
    Clock::time_point lastRefresh{};
    Settings cfg;
    uintptr_t pawn = 0;
    bool usable = false;

    const auto release = [&] {
        if (down) {
            SendSpace(false);
            down = false;
        }
    };

    while (!stop.stop_requested()) {
        const auto now = Clock::now();
        if (now - lastRefresh > std::chrono::milliseconds(20)) {
            lastRefresh = now;
            cfg = settings_.Get();
            const auto snap = hub_.Latest();
            pawn = snap && snap->gate.empty() && snap->localAlive ? snap->localPawn : 0;
            usable = cfg.bhop.enabled && binds_.Active(BindId::Bhop) && o.flags.Has() && pawn != 0;
        }
        if (!proc_.IsAlive()) break;

        if (!usable || !KeyDown(VK_SPACE) || !GameIsForeground(proc_.Pid())) {
            release();
            pause(4000);
            continue;
        }

        const auto flags = proc_.Read<uint32_t>(pawn + o.flags.Get());
        if (!flags) {
            release();
            pause(2000);
            continue;
        }
        const auto hold = std::chrono::milliseconds(std::clamp(cfg.bhop.holdMs, 5, 80));
        const bool grounded = (*flags & kOnGroundFlag) != 0;
        if (down) {
            // auto: let go once we have seen the feet leave the ground (min 4 ms so the press is a real edge,
            // 80 ms cap in case the jump was swallowed); fixed: the configured hold.
            const auto held = now - pressedAt;
            const bool airborne = !grounded && held >= std::chrono::milliseconds(4);
            if (cfg.bhop.autoHold ? (airborne || held >= std::chrono::milliseconds(80)) : held >= hold) release();
        }
        if (!down && grounded) {
            SendSpace(true);
            down = true;
            pressedAt = now;
        }
        pause(250);
    }
    release();
    timeEndPeriod(1);
}

}  // namespace li
