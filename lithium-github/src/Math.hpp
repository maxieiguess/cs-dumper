#pragma once
// Coordinate system: Source 2 world space. Z is up, right-handed, units are engine units.
// Angles are degrees. pitch > 0 looks down, yaw 0 looks along +X and increases counter-clockwise.
// Matrix4 is row-major; clip = M * (x, y, z, 1). All functions are pure.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace li {

struct Vec2 {
    float x{};
    float y{};
};

struct Vec3 {
    float x{};
    float y{};
    float z{};
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

struct Angles {
    float pitch{};
    float yaw{};
};

using Matrix4 = std::array<float, 16>;

constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

inline bool IsFinite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline bool IsFinite(Angles a) { return std::isfinite(a.pitch) && std::isfinite(a.yaw); }

inline float Length(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline float Distance(Vec3 a, Vec3 b) { return Length(a - b); }

inline std::optional<Vec2> WorldToScreen(const Matrix4& m, Vec3 p, float width, float height) {
    const float clipW = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
    if (!(clipW > 0.001f)) return std::nullopt;  // behind the camera or degenerate
    const float clipX = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3];
    const float clipY = m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7];
    const float ndcX = clipX / clipW;
    const float ndcY = clipY / clipW;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return std::nullopt;
    return Vec2{(width * 0.5f) * (1.0f + ndcX), (height * 0.5f) * (1.0f - ndcY)};
}

inline float NormalizeYaw(float yaw) {
    yaw = std::fmod(yaw + 180.0f, 360.0f);
    if (yaw < 0.0f) yaw += 360.0f;
    return yaw - 180.0f;
}

inline Angles NormalizeAngles(Angles a) {
    a.yaw = NormalizeYaw(a.yaw);
    a.pitch = std::clamp(a.pitch, -89.0f, 89.0f);
    return a;
}

inline Angles CalcAngles(Vec3 from, Vec3 to) {
    const Vec3 d = to - from;
    const float flat = std::sqrt(d.x * d.x + d.y * d.y);
    return {-std::atan2(d.z, flat) * kRadToDeg, std::atan2(d.y, d.x) * kRadToDeg};
}

// Shortest signed rotation that takes `from` to `to`.
inline Angles Delta(Angles from, Angles to) {
    return {to.pitch - from.pitch, NormalizeYaw(to.yaw - from.yaw)};
}

// FOV measure used by the aimbot: angular distance in degrees between two view directions,
// approximated as the Euclidean norm of the (pitch, yaw) delta.
inline float AngularDistance(Angles a, Angles b) {
    const Angles d = Delta(a, b);
    return std::sqrt(d.pitch * d.pitch + d.yaw * d.yaw);
}

// Frame-rate independent approach: covers 1 - exp(-dt/tau) of the remaining delta.
// tauMs <= 0 snaps to the target.
inline Angles ApproachAngles(Angles current, Angles target, float dtMs, float tauMs) {
    if (tauMs <= 0.0f) return NormalizeAngles(target);
    const float alpha = 1.0f - std::exp(-dtMs / tauMs);
    const Angles d = Delta(current, target);
    return NormalizeAngles({current.pitch + d.pitch * alpha, current.yaw + d.yaw * alpha});
}

}  // namespace li
