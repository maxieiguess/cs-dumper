#pragma once
// Pure helpers for the world features: dropped weapons, out-of-view arrows and grenade trajectories.
// Nothing here touches the game or ImGui, so every function can be checked without CS2 running.
// Coordinate system and units are those of Math.hpp (Source 2 world, Z up, degrees, engine units, seconds).
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Math.hpp"

namespace li {

// ---------- entity classification (designer names read from the entity list) ----------

enum class WorldKind : uint8_t { None, Weapon, Projectile };

inline bool StartsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }
inline bool EndsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

// "weapon_ak47" is a weapon entity (lying on the ground or carried: the owner handle decides), "*_projectile" is a
// thrown grenade. Everything else is ignored.
inline WorldKind ClassifyDesignerName(std::string_view name) {
    if (StartsWith(name, "weapon_") && name.size() > 7) return WorldKind::Weapon;
    if (EndsWith(name, "_projectile") && name.size() > 11) return WorldKind::Projectile;
    return WorldKind::None;
}

// Designer names of the throwable weapons (game strings, not offsets). Used to recognise the grenade in the local
// player's hands.
inline bool IsGrenadeWeaponName(std::string_view name) {
    static constexpr std::string_view kNames[] = {"weapon_flashbang", "weapon_hegrenade", "weapon_smokegrenade",
                                                  "weapon_molotov",   "weapon_incgrenade", "weapon_decoy"};
    return std::find(std::begin(kNames), std::end(kNames), name) != std::end(kNames);
}

// Label shown on screen: the designer name without its "weapon_" prefix or "_projectile" suffix, underscores as spaces.
inline std::string DisplayName(std::string_view designer) {
    std::string_view n = designer;
    if (StartsWith(n, "weapon_")) n.remove_prefix(7);
    else if (EndsWith(n, "_projectile")) n.remove_suffix(11);
    std::string out(n);
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

// ---------- out-of-view arrows ----------

struct ArrowPlacement {
    Vec2 pos;  // arrow centre, screen pixels
    Vec2 dir;  // unit vector the tip points along, screen space (y grows downwards)
};

inline bool OnScreen(const std::optional<Vec2>& s, float width, float height, float margin) {
    return s && s->x >= margin && s->x <= width - margin && s->y >= margin && s->y <= height - margin;
}

// nullopt when the target is on screen or has no usable horizontal direction. Otherwise the arrow sits on a circle of
// `radius` pixels around the screen centre and points towards the target's yaw relative to the view yaw: straight
// ahead is up, a target to the left (yaw greater than the view yaw) is left.
inline std::optional<ArrowPlacement> PlaceArrow(Vec3 viewer, Angles view, Vec3 target, const Matrix4& m, float width, float height,
                                                float radius, float margin = 0.0f) {
    if (!(width > 1.0f) || !(height > 1.0f) || !IsFinite(viewer) || !IsFinite(target) || !IsFinite(view)) return std::nullopt;
    if (OnScreen(WorldToScreen(m, target, width, height), width, height, margin)) return std::nullopt;
    const float dx = target.x - viewer.x;
    const float dy = target.y - viewer.y;
    if (dx * dx + dy * dy < 1.0f) return std::nullopt;
    const float rel = NormalizeYaw(std::atan2(dy, dx) * kRadToDeg - view.yaw) / kRadToDeg;
    const Vec2 dir{-std::sin(rel), -std::cos(rel)};
    const float r = std::clamp(radius, 0.0f, 0.5f * std::min(width, height));
    return ArrowPlacement{{width * 0.5f + dir.x * r, height * 0.5f + dir.y * r}, dir};
}

// ---------- grenade flight ----------

struct TrackSample {
    double t = 0.0;  // seconds, any monotonic clock
    Vec3 p{};
};

struct FlightFit {
    Vec3 position;     // fitted position at the newest sample
    Vec3 velocity;     // fitted velocity at the newest sample, units / second
    double gravity;    // downward acceleration, units / second^2 (positive = falling)
    double rmsError;   // worst per-axis residual, units
};

// Least-squares fit of a free flight to timestamped positions: straight lines in X and Y, a parabola in Z. Rejects
// windows that are too short, too few, or do not fit (a bounce or a teleport inside the window shows as residual).
inline std::optional<FlightFit> FitFlight(const std::vector<TrackSample>& s, double minSpan = 0.15, size_t minSamples = 6,
                                          double maxRms = 1.5) {
    const size_t n = s.size();
    if (n < minSamples) return std::nullopt;
    const double t0 = s.front().t;
    const double span = s.back().t - t0;
    if (!(span >= minSpan)) return std::nullopt;

    double tm = 0.0;
    for (const auto& q : s) tm += q.t - t0;
    tm /= static_cast<double>(n);
    double s2 = 0.0, s3 = 0.0, s4 = 0.0;
    double xm = 0.0, ym = 0.0;
    for (const auto& q : s) {
        const double u = (q.t - t0) - tm;
        s2 += u * u;
        s3 += u * u * u;
        s4 += u * u * u * u;
        xm += q.p.x;
        ym += q.p.y;
    }
    const double dn = static_cast<double>(n);
    xm /= dn;
    ym /= dn;
    if (!(s2 > 1e-9)) return std::nullopt;

    double txu = 0.0, tyu = 0.0, tz0 = 0.0, tz1 = 0.0, tz2 = 0.0;
    for (const auto& q : s) {
        const double u = (q.t - t0) - tm;
        txu += u * (q.p.x - xm);
        tyu += u * (q.p.y - ym);
        tz0 += q.p.z;
        tz1 += u * q.p.z;
        tz2 += u * u * q.p.z;
    }
    const double vx = txu / s2;
    const double vy = tyu / s2;

    // normal equations for z = c0 + c1 u + c2 u^2 (the sum of u is zero by construction)
    const auto det3 = [](const double (&m)[3][3]) {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    };
    const double mat[3][3] = {{dn, 0.0, s2}, {0.0, s2, s3}, {s2, s3, s4}};
    const double rhs[3] = {tz0, tz1, tz2};
    const double det = det3(mat);
    if (!(std::fabs(det) > 1e-12)) return std::nullopt;
    double c[3];
    for (int col = 0; col < 3; ++col) {  // Cramer's rule: swap one column for the right-hand side
        double sub[3][3];
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k) sub[r][k] = (k == col) ? rhs[r] : mat[r][k];
        c[col] = det3(sub) / det;
    }
    const double c0 = c[0], c1 = c[1], c2 = c[2];

    double worst = 0.0;
    double sx = 0.0, sy = 0.0, sz = 0.0;
    for (const auto& q : s) {
        const double u = (q.t - t0) - tm;
        const double ex = q.p.x - (xm + vx * u);
        const double ey = q.p.y - (ym + vy * u);
        const double ez = q.p.z - (c0 + c1 * u + c2 * u * u);
        sx += ex * ex;
        sy += ey * ey;
        sz += ez * ez;
    }
    worst = std::max({std::sqrt(sx / dn), std::sqrt(sy / dn), std::sqrt(sz / dn)});
    if (!(worst <= maxRms)) return std::nullopt;

    const double ul = (s.back().t - t0) - tm;
    FlightFit fit;
    fit.position = {static_cast<float>(xm + vx * ul), static_cast<float>(ym + vy * ul), static_cast<float>(c0 + c1 * ul + c2 * ul * ul)};
    fit.velocity = {static_cast<float>(vx), static_cast<float>(vy), static_cast<float>(c1 + 2.0 * c2 * ul)};
    fit.gravity = -2.0 * c2;
    fit.rmsError = worst;
    if (!IsFinite(fit.position) || !IsFinite(fit.velocity) || !std::isfinite(fit.gravity)) return std::nullopt;
    return fit;
}

// Median of recent gravity estimates once at least `needed` of them agree within `tolerance` (fraction of the median).
inline std::optional<double> ConsensusGravity(std::vector<double> votes, size_t needed = 3, double tolerance = 0.05) {
    if (votes.size() < needed) return std::nullopt;
    std::sort(votes.begin(), votes.end());
    const double median = votes[votes.size() / 2];
    if (!(median > 0.0)) return std::nullopt;
    size_t agree = 0;
    for (double v : votes) agree += std::fabs(v - median) <= tolerance * median ? 1 : 0;
    return agree >= needed ? std::optional<double>(median) : std::nullopt;
}

// Free flight under constant gravity: no collision, so it ignores walls, the ground and bounces. Points every `step`
// seconds up to `maxSeconds`; when `floorZ` is given the path ends on that plane. The path always has at least the
// start point.
inline std::vector<Vec3> SimulateFlight(Vec3 start, Vec3 velocity, double gravity, float step, float maxSeconds,
                                        std::optional<float> floorZ = std::nullopt, size_t maxPoints = 400) {
    std::vector<Vec3> out{start};
    if (!IsFinite(start) || !IsFinite(velocity) || !std::isfinite(gravity) || !(step > 1e-4f) || !(maxSeconds > 0.0f)) return out;
    Vec3 prev = start;
    for (size_t k = 1; k < maxPoints; ++k) {
        const double t = static_cast<double>(k) * step;
        const Vec3 p{start.x + velocity.x * static_cast<float>(t), start.y + velocity.y * static_cast<float>(t),
                     start.z + velocity.z * static_cast<float>(t) - static_cast<float>(0.5 * gravity * t * t)};
        if (floorZ && p.z <= *floorZ) {
            const float dz = prev.z - p.z;
            const float f = dz > 1e-6f ? std::clamp((prev.z - *floorZ) / dz, 0.0f, 1.0f) : 1.0f;
            out.push_back(prev + (p - prev) * f);
            return out;
        }
        out.push_back(p);
        prev = p;
        if (t >= maxSeconds) break;
    }
    return out;
}

inline Vec3 ViewForward(Angles a) {
    const float p = a.pitch / kRadToDeg, y = a.yaw / kRadToDeg;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

// ---------- triggerbot helpers ----------

// True when the ray from `origin` along the unit vector `dir` passes within `radius` of `centre` in front of the origin.
// Head-only trigger: the crosshair ray against a sphere around the head bone.
inline bool RayHitsSphere(Vec3 origin, Vec3 dir, Vec3 centre, float radius) {
    if (!IsFinite(origin) || !IsFinite(dir) || !IsFinite(centre) || !(radius > 0.0f)) return false;
    const Vec3 to = centre - origin;
    const float along = to.x * dir.x + to.y * dir.y + to.z * dir.z;
    if (!(along > 0.0f)) return false;
    const Vec3 closest = origin + dir * along;
    return Distance(closest, centre) <= radius;
}

struct CounterKeys {
    bool forward = false, back = false, left = false, right = false;
    bool any() const { return forward || back || left || right; }
};

// Movement keys that push against the current horizontal velocity (auto stop). The velocity is split into the player's
// forward and right axes using the view yaw; a component inside `deadzone` presses nothing.
inline CounterKeys CounterStrafeKeys(Vec3 velocity, float yawDeg, float deadzone) {
    CounterKeys k;
    if (!IsFinite(velocity) || !std::isfinite(yawDeg)) return k;
    const float y = yawDeg / kRadToDeg;
    const float fx = std::cos(y), fy = std::sin(y);  // forward
    const float rx = fy, ry = -fx;                    // right: forward rotated -90 degrees about Z
    const float vf = velocity.x * fx + velocity.y * fy;
    const float vr = velocity.x * rx + velocity.y * ry;
    if (vf > deadzone) k.back = true;
    else if (vf < -deadzone) k.forward = true;
    if (vr > deadzone) k.left = true;
    else if (vr < -deadzone) k.right = true;
    return k;
}

// Launch speed for a held grenade. `full` is the speed at throw strength 1; with a minimum fraction the speed scales
// linearly from `full * minFraction` (strength 0) to `full` (strength 1), otherwise it stays at `full`.
inline float ThrowSpeed(float full, std::optional<float> minFraction, float strength) {
    if (!minFraction) return full;
    return full * (*minFraction + (1.0f - *minFraction) * std::clamp(strength, 0.0f, 1.0f));
}

// pitchBiasDeg is added to the view pitch (positive throws lower); inherit * playerVelocity is added to the launch.
inline Vec3 LaunchVelocity(Angles view, float speed, float pitchBiasDeg, Vec3 inheritedVelocity) {
    return ViewForward({view.pitch + pitchBiasDeg, view.yaw}) * speed + inheritedVelocity;
}

}  // namespace li
