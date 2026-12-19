#pragma once
// Small drawing helpers on top of ImDrawList: multi-stop gradients that respect rounded corners, and time-based
// easing stored in ImGui's per-window state so widgets can animate hover and toggle changes with ImLerp.
#define IMGUI_DEFINE_MATH_OPERATORS
#include <algorithm>
#include <cfloat>
#include <cmath>

#include <imgui.h>
#include <imgui_internal.h>

namespace li::gfx {

struct Stop {
    float t;  // 0..1 along the gradient axis
    ImU32 col;
};

inline ImU32 WithAlpha(ImU32 c, float a) {
    const float v = ((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a, 0.0f, 1.0f);
    return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(v + 0.5f) << IM_COL32_A_SHIFT);
}

inline ImU32 Lerp(ImU32 a, ImU32 b, float t) {
    return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a), ImGui::ColorConvertU32ToFloat4(b), std::clamp(t, 0.0f, 1.0f)));
}

inline ImU32 EvalStops(const Stop* stops, int n, float t) {
    if (n <= 0) return 0;
    if (t <= stops[0].t) return stops[0].col;
    for (int i = 1; i < n; ++i) {
        if (t <= stops[i].t) {
            const float span = stops[i].t - stops[i - 1].t;
            return Lerp(stops[i - 1].col, stops[i].col, span > 1e-6f ? (t - stops[i - 1].t) / span : 1.0f);
        }
    }
    return stops[n - 1].col;
}

// Recolours the vertices added since `firstVertex` by their position along the box's axis. The original vertex alpha
// is kept, so the anti-aliased fringe of a rounded shape still fades out.
inline void ShadeVertices(ImDrawList* dl, int firstVertex, ImVec2 a, ImVec2 b, bool vertical, const Stop* stops, int n) {
    const float span = vertical ? b.y - a.y : b.x - a.x;
    const float inv = std::fabs(span) > 1e-4f ? 1.0f / span : 0.0f;
    for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float t = std::clamp(((vertical ? v.pos.y - a.y : v.pos.x - a.x)) * inv, 0.0f, 1.0f);
        const ImU32 c = EvalStops(stops, n, t);
        const ImU32 alpha = static_cast<ImU32>(((c >> IM_COL32_A_SHIFT) & 0xFF) * ((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255);
        v.col = (c & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
    }
}

// Rounded rectangle filled with a multi-stop linear gradient (vertical: top to bottom, otherwise left to right).
inline void RoundedGradient(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImDrawFlags flags, const Stop* stops, int n, bool vertical) {
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, rounding, flags);
    ShadeVertices(dl, first, a, b, vertical, stops, n);
}

// Soft shadow made of stacked, fading rounded rectangles.
inline void Shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col, ImVec2 offset = ImVec2(0, 6)) {
    constexpr int kLayers = 8;
    for (int i = kLayers; i >= 1; --i) {
        const float g = spread * static_cast<float>(i) / kLayers;
        const float alpha = 0.16f * (1.0f - static_cast<float>(i - 1) / kLayers);
        dl->AddRectFilled(ImVec2(a.x - g, a.y - g) + offset, ImVec2(b.x + g, b.y + g) + offset, WithAlpha(col, alpha * alpha * 4.0f), rounding + g);
    }
}

// Value that eases towards `target` with an exponential time constant (speed in 1/s). It starts at the target so
// nothing animates on the first frame. State lives in the current window's storage under `id`.
inline float Ease(ImGuiID id, float target, float speed = 16.0f) {
    ImGuiStorage* st = ImGui::GetStateStorage();
    float v = st->GetFloat(id, FLT_MAX);
    if (v == FLT_MAX) v = target;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    v = ImLerp(v, target, 1.0f - std::exp(-speed * dt));
    if (std::fabs(v - target) < 0.0005f) v = target;
    st->SetFloat(id, v);
    return v;
}

}  // namespace li::gfx
