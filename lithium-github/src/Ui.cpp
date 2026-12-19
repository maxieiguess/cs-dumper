#include "Ui.hpp"
#include "RageAim.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <string>
#include <array>
#include <optional>
#include <unordered_map>
#include <vector>

namespace li {
namespace {

// ---------- palette (grey, sharp corners; the accent comes from Settings::Theme) ----------
ImVec4 g_accent(0.18f, 0.55f, 0.38f, 1.0f);
float g_scale = 1.0f;

const ImVec4 kText(0.88f, 0.88f, 0.88f, 1.0f);
const ImVec4 kDim(0.56f, 0.56f, 0.56f, 1.0f);
const ImVec4 kBg(0.085f, 0.085f, 0.09f, 1.0f);
const ImVec4 kHeader(0.125f, 0.125f, 0.13f, 1.0f);
const ImVec4 kRow(0.115f, 0.115f, 0.12f, 1.0f);
const ImVec4 kRowHover(0.16f, 0.16f, 0.17f, 1.0f);
const ImVec4 kFrame(0.15f, 0.15f, 0.155f, 1.0f);
const ImVec4 kBorder(0.23f, 0.23f, 0.24f, 1.0f);

float S(float v) { return v * g_scale; }

ImVec4 Lerp(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
ImVec4 WithAlpha(ImVec4 c, float a) {
    c.w *= a;
    return c;
}
ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }
ImVec4 V4(const Color4& c) { return ImVec4(c[0], c[1], c[2], c[3]); }

float Approach(float value, float target, float speed) {
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    return value + (target - value) * (1.0f - std::exp(-speed * dt));
}

float Anim(ImGuiID id, float target, float speed, float initial) {
    ImGuiStorage* st = ImGui::GetStateStorage();
    const float v = Approach(st->GetFloat(id, initial), target, speed);
    st->SetFloat(id, v);
    return v;
}

void TextAt(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text, float scale = 1.0f, bool centered = false) {
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * scale;
    const ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    if (centered) pos.x -= sz.x * 0.5f;
    dl->AddText(font, size, ImVec2(pos.x + 1, pos.y + 1), IM_COL32(0, 0, 0, 210), text);
    dl->AddText(font, size, pos, col, text);
}


float FovRadiusPixels(const Matrix4& m, float fovDeg, float screenWidth) {
    // Row 0 of a view-projection matrix has norm 1 / tan(horizontalHalfFov) for a unit-rotation view.
    const float rowNorm = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    return std::tan(fovDeg / kRadToDeg) * rowNorm * screenWidth * 0.5f;
}

ImVec4 HealthColor(int health) {
    const float t = std::clamp(static_cast<float>(health) / 100.0f, 0.0f, 1.0f);
    return Lerp(ImVec4(1.0f, 0.25f, 0.25f, 1), ImVec4(0.35f, 1.0f, 0.45f, 1), t);
}

const void* g_dragWidget = nullptr;

// Lets a HUD widget be dragged while the menu is open. Positions are fractions of the screen.
bool DragWidget(const void* id, ImVec2 screen, float& nx, float& ny, ImVec2 size, bool menuOpen) {
    if (!menuOpen) {
        if (g_dragWidget == id) g_dragWidget = nullptr;
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 a(nx * screen.x, ny * screen.y);
    const bool hovered = io.MousePos.x >= a.x && io.MousePos.x <= a.x + size.x && io.MousePos.y >= a.y && io.MousePos.y <= a.y + size.y;
    if (!io.WantCaptureMouse && hovered && io.MouseClicked[0] && !g_dragWidget) g_dragWidget = id;
    bool moved = false;
    if (g_dragWidget == id) {
        if (io.MouseDown[0]) {
            nx = std::clamp(nx + io.MouseDelta.x / screen.x, 0.0f, std::max(0.0f, 1.0f - size.x / screen.x));
            ny = std::clamp(ny + io.MouseDelta.y / screen.y, 0.0f, std::max(0.0f, 1.0f - size.y / screen.y));
            moved = (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f);
        } else {
            g_dragWidget = nullptr;
        }
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 pa(nx * screen.x, ny * screen.y);
    dl->AddRect(pa, ImVec2(pa.x + size.x, pa.y + size.y), U32(WithAlpha(g_accent, hovered || g_dragWidget == id ? 1.0f : 0.5f)), 0.0f, 0, 1.0f);
    return moved;
}

void DrawCornerBox(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float th) {
    const float lw = (b.x - a.x) * 0.28f;
    const float lh = (b.y - a.y) * 0.20f;
    const auto corner = [&](ImVec2 c, float dx, float dy) {
        dl->AddLine(c, ImVec2(c.x + dx * lw, c.y), col, th);
        dl->AddLine(c, ImVec2(c.x, c.y + dy * lh), col, th);
    };
    corner(a, 1, 1);
    corner(ImVec2(b.x, a.y), -1, 1);
    corner(ImVec2(a.x, b.y), 1, -1);
    corner(b, -1, -1);
}

}  // namespace

void Ui::UpdateCover(const SpotifyTrack& spotify) {
    if (spotify.coverId == coverId_) return;
    coverId_ = spotify.coverId;
    coverSrv_.Reset();
    coverFade_ = 0.0f;
    if (!device_ || !spotify.cover || spotify.cover->width <= 0) return;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(spotify.cover->width);
    desc.Height = static_cast<UINT>(spotify.cover->height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = spotify.cover->rgba.data();
    init.SysMemPitch = desc.Width * 4;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device_->CreateTexture2D(&desc, &init, &tex))) return;
    device_->CreateShaderResourceView(tex.Get(), nullptr, &coverSrv_);
}

bool Ui::DrawOverlay(const Snapshot& snap, Settings& cfg, const BindEngine& binds, const SpotifyTrack& spotify,
                     ImVec2 screen, bool menuOpen) {
    g_accent = V4(cfg.theme.accent);
    g_accent.w = 1.0f;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const double time = ImGui::GetTime();
    const bool live = snap.gate.empty();
    bool moved = false;

    if (cfg.watermark.enabled) {
        const Settings::Watermark& w = cfg.watermark;
        static const char* const kSeparators[] = {"|", "-", "/", "::", "."};
        std::vector<std::string> parts;
        char buf[64];
        if (w.showText && !w.text.empty()) parts.push_back(w.text);
        if (w.showFps) {
            std::snprintf(buf, sizeof(buf), "%.0f fps", ImGui::GetIO().Framerate);
            parts.emplace_back(buf);
        }
        if (w.showFrameTime) {
            const float fr = ImGui::GetIO().Framerate;
            std::snprintf(buf, sizeof(buf), "%.1f ms", fr > 0.0f ? 1000.0f / fr : 0.0f);
            parts.emplace_back(buf);
        }
        if (w.showClock || w.showDate) {
            const std::time_t now = std::time(nullptr);
            std::tm tmv{};
            localtime_s(&tmv, &now);
            if (w.showClock) {
                const char* fmt = w.clock24h ? (w.showSeconds ? "%H:%M:%S" : "%H:%M") : (w.showSeconds ? "%I:%M:%S %p" : "%I:%M %p");
                std::strftime(buf, sizeof(buf), fmt, &tmv);
                parts.emplace_back(buf);
            }
            if (w.showDate) {
                std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tmv);
                parts.emplace_back(buf);
            }
        }
        if (w.showStatus) parts.emplace_back(live ? "cs2: live" : "cs2: idle");

        if (!parts.empty()) {
            const std::string sep = std::string(" ") + kSeparators[std::clamp(w.separator, 0, 4)] + " ";
            std::string line;
            for (size_t i = 0; i < parts.size(); ++i) line += (i ? sep : std::string()) + parts[i];

            ImFont* font = ImGui::GetFont();
            const float fontSize = ImGui::GetFontSize() * std::clamp(w.scale, 0.5f, 3.0f);
            const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, line.c_str());
            const float padX = w.padding, padY = w.padding * 0.75f;
            const ImVec2 box(textSize.x + padX * 2.0f, textSize.y + padY * 2.0f);

            ImVec2 p(w.x * screen.x, w.y * screen.y);
            const float m = w.margin;
            switch (w.anchor) {
                case 1: p = ImVec2(m, m); break;
                case 2: p = ImVec2(screen.x - box.x - m, m); break;
                case 3: p = ImVec2(m, screen.y - box.y - m); break;
                case 4: p = ImVec2(screen.x - box.x - m, screen.y - box.y - m); break;
                case 5: p = ImVec2((screen.x - box.x) * 0.5f, m); break;
                default: break;
            }
            if (w.anchor == 0) {
                moved |= DragWidget(&cfg.watermark, screen, cfg.watermark.x, cfg.watermark.y, box, menuOpen);
                p = ImVec2(w.x * screen.x, w.y * screen.y);
            }
            const ImVec2 q(p.x + box.x, p.y + box.y);
            const ImVec4 accent = w.useThemeAccent ? g_accent : V4(w.accentColor);
            const float round = std::min(w.rounding, std::min(box.x, box.y) * 0.5f);

            const ImVec4 bg = V4(w.bgColor);
            if (w.bgOpacity > 0.0f) dl->AddRectFilled(p, q, U32(WithAlpha(bg, w.bgOpacity)), round);
            if (w.border) dl->AddRect(p, q, U32(kBorder), round);
            if (w.accentBar != 0) {
                const float t = std::clamp(w.accentThickness, 1.0f, 8.0f);
                switch (w.accentBar) {
                    case 1: dl->AddRectFilled(p, ImVec2(q.x, p.y + t), U32(accent), round, ImDrawFlags_RoundCornersTop); break;
                    case 2: dl->AddRectFilled(ImVec2(p.x, q.y - t), q, U32(accent), round, ImDrawFlags_RoundCornersBottom); break;
                    default: dl->AddRectFilled(p, ImVec2(p.x + t, q.y), U32(accent), round, ImDrawFlags_RoundCornersLeft); break;
                }
            }
            const ImVec2 tp(p.x + padX, p.y + padY);
            if (w.textShadow) dl->AddText(font, fontSize, ImVec2(tp.x + 1.0f, tp.y + 1.0f), IM_COL32(0, 0, 0, 200), line.c_str());
            dl->AddText(font, fontSize, tp, U32(V4(w.textColor)), line.c_str());
        }
    }

    ++frame_;
    const bool espOn = live && cfg.esp.enabled && binds.Active(BindId::Esp);
    if (espOn) {
        // Per-player filter in world space: steadies the boxes between captures without lagging the camera, because
        // the view matrix is always applied fresh on top of the filtered positions.
        const float frameDt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
        const float tau = cfg.esp.smoothing * 0.05f;
        const float k = tau <= 0.0001f ? 1.0f : 1.0f - std::exp(-frameDt / tau);
        const float kHealth = 1.0f - std::exp(-12.0f * frameDt);
        for (const auto& p : snap.players) {
            PlayerAnim& a = players_[p.pawn];
            const Vec3 headNow = p.head ? *p.head : p.eye;
            if (!a.init || Distance(a.origin, p.origin) > 150.0f) {
                a.origin = p.origin;
                a.eye = p.eye;
                a.head = headNow;
                a.health = static_cast<float>(p.health);
                a.init = true;
            } else {
                a.origin = a.origin + (p.origin - a.origin) * k;
                a.eye = a.eye + (p.eye - a.eye) * k;
                a.head = a.head + (headNow - a.head) * k;
                a.health += (static_cast<float>(p.health) - a.health) * kHealth;
            }
            a.seen = frame_;
        }
    }
    for (auto it = players_.begin(); it != players_.end();) it = it->second.seen != frame_ ? players_.erase(it) : std::next(it);

    if (espOn) {
        const Settings::Esp& e = cfg.esp;
        for (const auto& p : snap.players) {
            const bool isTeam = p.team == snap.localTeam;
            const bool carrier = e.bombCarrier && p.hasBomb;
            if (isTeam && !e.teammates && !carrier) continue;
            const PlayerAnim& anim = players_[p.pawn];
            const float distM = Distance(snap.localEye, p.origin) * 0.0254f;  // 1 unit ~ 1 inch
            if (e.maxDistance > 0.0f && distM > e.maxDistance) continue;
            const ImVec4 colV = isTeam ? V4(e.teamColor) : (e.visibleColorOn && p.visible ? V4(e.visibleColor) : V4(e.enemyColor));
            const ImU32 col = U32(colV);
            constexpr float kHeadPad = 8.0f;  // cosmetic padding above the eye, not game data
            auto foot = WorldToScreen(snap.viewMatrix, anim.origin, screen.x, screen.y);
            auto top = WorldToScreen(snap.viewMatrix, anim.eye + Vec3{0, 0, kHeadPad}, screen.x, screen.y);
            if (!foot || !top) continue;
            const float h = foot->y - top->y;
            if (h < 4.0f || h > screen.y * 2.0f) continue;
            const float w = h * 0.46f;
            // whole pixels keep thin lines from shimmering as the box moves
            const ImVec2 a(std::round(foot->x - w * 0.5f), std::round(top->y));
            const ImVec2 b(std::round(foot->x + w * 0.5f), std::round(foot->y));

            if (e.snaplines) {
                const float oy = e.snapOrigin == 0 ? screen.y : (e.snapOrigin == 1 ? screen.y * 0.5f : 0.0f);
                dl->AddLine(ImVec2(screen.x * 0.5f, oy), ImVec2(foot->x, foot->y), col, e.snapThickness);
            }
            if (e.boxFill) {
                // vertical gradient of the picked colour: clear at the top edge, most opaque at the bottom edge
                const ImU32 clear = U32(WithAlpha(colV, 0.0f));
                const ImU32 solid = U32(WithAlpha(colV, e.fillAlpha));
                dl->AddRectFilledMultiColor(a, b, clear, clear, solid, solid);
            }
            if (e.boxes) {
                if (e.boxStyle == 0) {
                    if (e.boxOutline) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(0, 0, 0, 200), 0.0f, 0, e.boxThickness + 1.0f);
                    dl->AddRect(a, b, col, 0.0f, 0, e.boxThickness);
                } else {
                    if (e.boxOutline) DrawCornerBox(dl, ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(0, 0, 0, 200), e.boxThickness + 2.0f);
                    DrawCornerBox(dl, a, b, col, e.boxThickness);
                }
            }
            if (e.health) {
                const float frac = std::clamp(anim.health / 100.0f, 0.0f, 1.0f);
                dl->AddRectFilled(ImVec2(a.x - 7, a.y - 1), ImVec2(a.x - 3, b.y + 1), IM_COL32(0, 0, 0, 180));
                dl->AddRectFilled(ImVec2(a.x - 6, std::round(b.y - (b.y - a.y) * frac)), ImVec2(a.x - 4, b.y), U32(HealthColor(static_cast<int>(anim.health + 0.5f))));
                if (e.healthText) {
                    char hb[16];
                    std::snprintf(hb, sizeof(hb), "%d", p.health);
                    TextAt(dl, ImVec2(a.x - 9, b.y - (b.y - a.y) * frac - 6.0f), U32(kText), hb, e.textScale * 0.85f, false);
                }
            }
            if (e.names && !p.name.empty()) TextAt(dl, ImVec2(foot->x, a.y - 15.0f * e.textScale), IM_COL32(240, 240, 240, 255), p.name.c_str(), e.textScale, true);
            float belowY = b.y + 2.0f;
            if (e.distance) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.0fm", distM);
                TextAt(dl, ImVec2(foot->x, belowY), U32(WithAlpha(kText, 0.9f)), buf, e.textScale, true);
                belowY += 13.0f * e.textScale;
            }
            if (carrier) TextAt(dl, ImVec2(foot->x, belowY), U32(V4(cfg.bomb.color)), "BOMB", e.textScale, true);
            if (e.skeleton && p.skeleton) {
                // joint pairs for the standard player model: spine, both arms, both legs
                static constexpr int kBones[][2] = {{6, 5}, {5, 4}, {4, 2}, {2, 0}, {5, 8}, {8, 9}, {9, 10}, {5, 13}, {13, 14}, {14, 15},
                                                    {0, 22}, {22, 23}, {23, 24}, {0, 25}, {25, 26}, {26, 27}};
                const Vec3 shift = anim.origin - p.origin;  // keep joints on the smoothed position
                std::array<std::optional<ImVec2>, 28> pts{};
                for (const auto& pair : kBones)
                    for (int idx : pair)
                        if (!pts[idx]) {
                            if (auto sp = WorldToScreen(snap.viewMatrix, (*p.skeleton)[idx] + shift, screen.x, screen.y)) pts[idx] = ImVec2(std::round(sp->x), std::round(sp->y));
                        }
                for (const auto& pair : kBones) {
                    if (!pts[pair[0]] || !pts[pair[1]]) continue;
                    if (e.boxOutline) dl->AddLine(*pts[pair[0]], *pts[pair[1]], IM_COL32(0, 0, 0, 180), e.skeletonThickness + 1.5f);
                    dl->AddLine(*pts[pair[0]], *pts[pair[1]], col, e.skeletonThickness);
                }
            }
            if (e.headDot) {
                if (auto hs = WorldToScreen(snap.viewMatrix, anim.head, screen.x, screen.y)) {
                    dl->AddCircleFilled(ImVec2(hs->x, hs->y), e.headDotSize, col);
                }
            }
        }
    }

    if (live && cfg.aim.enabled && cfg.aim.drawTarget && binds.Active(BindId::Aim)) {
        // Ring on the exact point the aimbot works from, so a miss can be told apart from a wrong aim point.
        for (const auto& p : snap.players) {
            if (!cfg.aim.targetTeam && p.team == snap.localTeam) continue;
            const Vec3 point = cfg.aim.aimPoint == 1 ? p.origin + (p.eye - p.origin) * cfg.aim.customHeight : (p.head ? *p.head : p.eye);
            if (auto s = WorldToScreen(snap.viewMatrix, point, screen.x, screen.y)) {
                dl->AddCircle(ImVec2(std::round(s->x), std::round(s->y)), 5.0f, IM_COL32(0, 0, 0, 220), 20, 3.0f);
                dl->AddCircle(ImVec2(std::round(s->x), std::round(s->y)), 5.0f, U32(g_accent), 20, 1.5f);
            }
        }
    }

    if (live && cfg.rage.enabled && cfg.rage.drawTarget && binds.Active(BindId::Rage)) {
        // Ring on the exact point rage aims at for each player.
        for (const auto& p : snap.players) {
            if ((!cfg.rage.targetTeam && p.team == snap.localTeam) || p.health <= 0) continue;
            const auto point = RageAimPoint(p, cfg.rage.hitbox, cfg.rage.baimBelowHp, cfg.rage.bodyHeight);
            if (!point) continue;
            if (auto s = WorldToScreen(snap.viewMatrix, *point, screen.x, screen.y)) {
                dl->AddCircle(ImVec2(std::round(s->x), std::round(s->y)), 5.0f, IM_COL32(0, 0, 0, 220), 20, 3.0f);
                dl->AddCircle(ImVec2(std::round(s->x), std::round(s->y)), 5.0f, IM_COL32(255, 80, 80, 255), 20, 1.5f);
            }
        }
    }

    if (live && cfg.aim.enabled && cfg.aim.drawFov && binds.Active(BindId::Aim)) {
        const float r = FovRadiusPixels(snap.viewMatrix, cfg.aim.fov, screen.x);
        if (std::isfinite(r) && r > 2.0f && r < screen.x) {
            dl->AddCircle(ImVec2(screen.x * 0.5f, screen.y * 0.5f), r, U32(V4(cfg.aim.fovColor)), 96, 1.5f);
        }
    }

    // Bomb
    const bool bombVisible = live && cfg.bomb.enabled && binds.Active(BindId::Bomb) && snap.bomb.has_value();
    bombAnim_ = Approach(bombAnim_, bombVisible ? 1.0f : 0.0f, 12.0f);
    if (bombVisible) {
        const BombInfo& bomb = *snap.bomb;
        const ImVec4 bc = V4(cfg.bomb.color);
        char timer[48];
        if (std::isfinite(bomb.timeLeft)) std::snprintf(timer, sizeof(timer), "%.1fs", bomb.timeLeft);
        else std::snprintf(timer, sizeof(timer), "timer pending");
        if (cfg.bomb.worldMarker) {
            if (auto s = WorldToScreen(snap.viewMatrix, bomb.position, screen.x, screen.y)) {
                dl->AddRect(ImVec2(s->x - 8, s->y - 8), ImVec2(s->x + 8, s->y + 8), U32(bc), 0.0f, 0, 2.0f);
                TextAt(dl, ImVec2(s->x, s->y - 30.0f), U32(bc), "C4", 1.0f, true);
                TextAt(dl, ImVec2(s->x, s->y + 12.0f), IM_COL32(255, 235, 235, 255), timer, 1.0f, true);
            }
        }
    }
    if (cfg.bomb.banner && bombAnim_ > 0.01f && snap.bomb) {
        const BombInfo& bomb = *snap.bomb;
        const ImVec4 bc = V4(cfg.bomb.color);
        const float w = 280.0f, h = bomb.defusing ? 72.0f : 56.0f;
        const float x = screen.x * 0.5f - w * 0.5f;
        const float y = cfg.bomb.bannerY - (1.0f - bombAnim_) * 40.0f;
        const float a = bombAnim_;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), U32(WithAlpha(kBg, 0.92f * a)));
        dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), U32(WithAlpha(kBorder, a)));
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + 2), U32(WithAlpha(bc, a)));
        char head[64];
        if (bomb.site >= 0) std::snprintf(head, sizeof(head), "BOMB PLANTED  -  SITE %c", static_cast<char>('A' + bomb.site));  // site index 0 / 1 maps to A / B
        else std::snprintf(head, sizeof(head), "BOMB PLANTED");
        dl->AddText(ImVec2(x + 12, y + 8), U32(WithAlpha(bc, a)), head);
        const float frac = std::isfinite(bomb.timeLeft) ? std::clamp(bomb.timeLeft / 40.0f, 0.0f, 1.0f) : 0.0f;  // 40 s bar scale is cosmetic
        dl->AddRectFilled(ImVec2(x + 12, y + 32), ImVec2(x + w - 12, y + 40), U32(WithAlpha(kFrame, a)));
        dl->AddRectFilled(ImVec2(x + 12, y + 32), ImVec2(x + 12 + (w - 24) * frac, y + 40), U32(WithAlpha(bc, a)));
        char t[48];
        if (std::isfinite(bomb.timeLeft)) std::snprintf(t, sizeof(t), "%.1fs", bomb.timeLeft);
        else std::snprintf(t, sizeof(t), "...");
        dl->AddText(ImVec2(x + w - 12 - ImGui::CalcTextSize(t).x, y + 8), U32(WithAlpha(kText, a)), t);
        if (bomb.defusing) {
            char d[48];
            if (std::isfinite(bomb.defuseLeft)) std::snprintf(d, sizeof(d), "defusing %.1fs", bomb.defuseLeft);
            else std::snprintf(d, sizeof(d), "defusing");
            dl->AddText(ImVec2(x + 12, y + 50), U32(WithAlpha(ImVec4(0.5f, 0.85f, 1.0f, 1), a)), d);
        }
    }

    // World features: dropped weapons, out-of-view arrows, grenade trajectories
    std::vector<std::string> notices;
    const bool weaponsOn = live && cfg.weapons.enabled && binds.Active(BindId::Weapons);
    const bool arrowsOn = live && cfg.arrows.enabled && binds.Active(BindId::Arrows) && snap.localAlive;
    const bool trajOn = live && cfg.trajectory.enabled && binds.Active(BindId::Trajectory);
    if (weaponsOn) DrawWeapons(snap, cfg, screen);
    if (arrowsOn) DrawArrows(snap, cfg, screen);
    if (trajOn) {
        UpdateFlights(snap, cfg);
        DrawTrajectory(snap, cfg, screen, notices);
    } else {
        flights_.clear();
    }
    if ((weaponsOn || trajOn) && !snap.worldStatus.empty()) notices.push_back("world data unavailable: " + snap.worldStatus);
    for (size_t i = 0; i < notices.size(); ++i)
        TextAt(dl, ImVec2(screen.x * 0.5f, 100.0f + 16.0f * static_cast<float>(i)), U32(WithAlpha(kText, 0.75f)), notices[i].c_str(), 1.0f, true);

    // Spectators
    const bool specOn = cfg.spectators.enabled && binds.Active(BindId::Spectators);
    const bool specHas = live && !snap.spectators.empty();
    spectatorAnim_ = Approach(spectatorAnim_, (specOn && (specHas || menuOpen)) ? 1.0f : 0.0f, 12.0f);
    if (specOn && spectatorAnim_ > 0.01f) {
        const float a = spectatorAnim_;
        const bool preview = !specHas;
        const float rows = preview ? 1.0f : static_cast<float>(snap.spectators.size());
        const ImVec2 box(200.0f, 30.0f + rows * 18.0f);
        moved |= DragWidget(&cfg.spectators, screen, cfg.spectators.x, cfg.spectators.y, box, menuOpen);
        const ImVec2 p(cfg.spectators.x * screen.x, cfg.spectators.y * screen.y);
        dl->AddRectFilled(p, ImVec2(p.x + box.x, p.y + box.y), U32(WithAlpha(kBg, 0.9f * a)));
        dl->AddRect(p, ImVec2(p.x + box.x, p.y + box.y), U32(WithAlpha(kBorder, a)));
        dl->AddRectFilled(p, ImVec2(p.x + box.x, p.y + 2.0f), U32(WithAlpha(g_accent, a)));
        char head[48];
        std::snprintf(head, sizeof(head), "spectators (%d)", preview ? 0 : static_cast<int>(snap.spectators.size()));
        dl->AddText(ImVec2(p.x + 8, p.y + 7), U32(WithAlpha(kText, a)), head);
        float ry = p.y + 26.0f;
        if (preview) {
            dl->AddText(ImVec2(p.x + 8, ry), U32(WithAlpha(kDim, a)), "(preview)");
        } else {
            for (const auto& sp : snap.spectators) {
                dl->PushClipRect(ImVec2(p.x + 8, ry), ImVec2(p.x + box.x - 8, ry + 18), true);
                dl->AddText(ImVec2(p.x + 8, ry), U32(WithAlpha(kDim, a)), sp.name.c_str());
                dl->PopClipRect();
                ry += 18.0f;
            }
        }
    }

    // Spotify: cover art, title, artist, and a row of bouncing bars that doubles as the song's progress bar.
    const bool spotifyShown = cfg.spotify.enabled && (spotify.running || menuOpen);
    spotifyAnim_ = Approach(spotifyAnim_, spotifyShown ? 1.0f : 0.0f, 10.0f);
    if (cfg.spotify.enabled && spotifyAnim_ > 0.01f) {
        UpdateCover(spotify);
        const float a = spotifyAnim_;
        const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
        const ImVec2 box(340.0f, 82.0f);
        moved |= DragWidget(&cfg.spotify, screen, cfg.spotify.x, cfg.spotify.y, box, menuOpen);
        const ImVec2 p(cfg.spotify.x * screen.x, cfg.spotify.y * screen.y);
        dl->AddRectFilled(p, ImVec2(p.x + box.x, p.y + box.y), U32(WithAlpha(kBg, 0.94f * a)), 10.0f);
        dl->AddRect(p, ImVec2(p.x + box.x, p.y + box.y), U32(WithAlpha(kBorder, a)), 10.0f);

        const float cs = 58.0f;
        const ImVec2 c0(p.x + 12.0f, p.y + 12.0f);
        const ImVec2 c1(c0.x + cs, c0.y + cs);
        if (coverSrv_) {
            coverFade_ = Approach(coverFade_, 1.0f, 8.0f);
            dl->AddImageRounded(reinterpret_cast<ImTextureID>(coverSrv_.Get()), c0, c1, ImVec2(0, 0), ImVec2(1, 1),
                                U32(ImVec4(1, 1, 1, a * coverFade_)), 7.0f);
        } else {
            dl->AddRectFilled(c0, c1, U32(WithAlpha(kFrame, a)), 7.0f);
            dl->AddText(ImVec2(c0.x + cs * 0.5f - 4.0f, c0.y + cs * 0.5f - 7.0f), U32(WithAlpha(kDim, a)), "?");
        }

        const float tx = c1.x + 12.0f;
        const float tr = p.x + box.x - 12.0f;
        dl->PushClipRect(ImVec2(tx, p.y + 6), ImVec2(tr, p.y + 46), true);
        if (spotify.playing || !spotify.title.empty()) {
            dl->AddText(ImVec2(tx, p.y + 11), U32(WithAlpha(kText, a)), spotify.title.c_str());
            dl->AddText(ImVec2(tx, p.y + 29), U32(WithAlpha(kDim, a)), spotify.artist.c_str());
        } else {
            dl->AddText(ImVec2(tx, p.y + 11), U32(WithAlpha(kText, a)), spotify.running ? "spotify" : "spotify (preview)");
            dl->AddText(ImVec2(tx, p.y + 29), U32(WithAlpha(kDim, a)), spotify.running ? "nothing playing" : "not running");
        }
        dl->PopClipRect();

        // Bars: lit up to the played fraction, bouncing while playing. The playback position is advanced locally every
        // frame from the last polled sample and eased towards each new one, so the bars sweep smoothly instead of
        // stepping whenever the media session is polled.
        constexpr int kBars = 36;
        const float bx0 = tx;
        const float bx1 = tr;
        const float step = (bx1 - bx0) / kBars;
        const float baseY = p.y + box.y - 12.0f;
        const bool haveProgress = spotify.durationSec > 1.0f && spotify.positionSec >= 0.0f;
        float frac = 1.0f;
        if (haveProgress) {
            const float age = std::chrono::duration<float>(std::chrono::steady_clock::now() - spotify.sampledAt).count();
            const float target = std::clamp(spotify.positionSec + (spotify.playing ? std::clamp(age, 0.0f, 10.0f) : 0.0f), 0.0f, spotify.durationSec);
            const float frameDt = std::min(ImGui::GetIO().DeltaTime, 0.25f);
            if (spotify.coverId != progressTrack_ || std::fabs(target - progressSec_) > 1.5f) {
                progressTrack_ = spotify.coverId;
                progressSec_ = target;
            } else {
                if (spotify.playing) progressSec_ += frameDt;
                progressSec_ += (target - progressSec_) * (1.0f - std::exp(-8.0f * frameDt));
            }
            progressSec_ = std::clamp(progressSec_, 0.0f, spotify.durationSec);
            frac = progressSec_ / spotify.durationSec;
        }
        for (int i = 0; i < kBars; ++i) {
            const float t = static_cast<float>(time) * (2.2f + 0.37f * static_cast<float>(i % 5)) + static_cast<float>(i) * 0.9f;
            const float wobble = 0.5f + 0.5f * std::sin(t) * std::sin(t * 0.37f + static_cast<float>(i));
            const float target = spotify.playing ? 0.22f + 0.78f * wobble : 0.10f;
            bars_[i] += (target - bars_[i]) * (1.0f - std::exp(-20.0f * dt));
            const float h = 3.0f + 15.0f * bars_[i];
            const float x = bx0 + step * static_cast<float>(i);
            // fraction of this bar that has been played (soft edge on the bar the playhead is inside)
            const float played = std::clamp(frac * kBars - static_cast<float>(i), 0.0f, 1.0f);
            const ImVec4 col = Lerp(kFrame, g_accent, played);
            dl->AddRectFilled(ImVec2(x, baseY - h), ImVec2(x + step - 2.5f, baseY), U32(WithAlpha(col, a)), 1.5f);
        }
        if (haveProgress) {
            char tb[32];
            const int ps = static_cast<int>(progressSec_), ds = static_cast<int>(spotify.durationSec);
            std::snprintf(tb, sizeof(tb), "%d:%02d / %d:%02d", ps / 60, ps % 60, ds / 60, ds % 60);
            const ImVec2 ts = ImGui::CalcTextSize(tb);
            dl->AddText(ImVec2(tr - ts.x, p.y + 29), U32(WithAlpha(kDim, 0.85f * a)), tb);
        }
    }
    return moved;
}

// ---------- world features ----------

void Ui::DrawWeapons(const Snapshot& snap, const Settings& cfg, ImVec2 screen) {
    const Settings::Weapons& w = cfg.weapons;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 col = U32(V4(w.color));
    for (const auto& item : snap.weapons) {
        const float distM = Distance(snap.localEye, item.origin) * 0.0254f;
        if (w.maxDistance > 0.0f && distM > w.maxDistance) continue;
        const auto s = WorldToScreen(snap.viewMatrix, item.origin, screen.x, screen.y);
        if (!OnScreen(s, screen.x, screen.y, 0.0f)) continue;
        const ImVec2 c(std::round(s->x), std::round(s->y));
        if (w.marker) {
            constexpr float r = 4.0f;
            const ImVec2 top(c.x, c.y - r), right(c.x + r, c.y), bottom(c.x, c.y + r), left(c.x - r, c.y);
            dl->AddQuad(ImVec2(top.x, top.y - 1), ImVec2(right.x + 1, right.y), ImVec2(bottom.x, bottom.y + 1), ImVec2(left.x - 1, left.y),
                        IM_COL32(0, 0, 0, 200), 2.0f);
            dl->AddQuadFilled(top, right, bottom, left, col);
        }
        if (w.names && !item.name.empty()) TextAt(dl, ImVec2(c.x, c.y - 8.0f - 13.0f * w.textScale), col, item.name.c_str(), w.textScale, true);
        if (w.distance) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.0fm", distM);
            TextAt(dl, ImVec2(c.x, c.y + 7.0f), U32(WithAlpha(kText, 0.9f)), buf, w.textScale, true);
        }
    }
}

void Ui::DrawArrows(const Snapshot& snap, const Settings& cfg, ImVec2 screen) {
    const Settings::Arrows& a = cfg.arrows;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float size = std::clamp(a.size, 6.0f, 48.0f);
    for (const auto& p : snap.players) {
        const bool isTeam = p.team == snap.localTeam;
        if (isTeam && !a.teammates) continue;
        const float distM = Distance(snap.localEye, p.origin) * 0.0254f;
        if (a.maxDistance > 0.0f && distM > a.maxDistance) continue;
        const auto place = PlaceArrow(snap.localEye, snap.viewAngles, p.origin, snap.viewMatrix, screen.x, screen.y, a.radius);
        if (!place) continue;
        const Vec2 d = place->dir;
        const Vec2 n{-d.y, d.x};
        const Vec2 c = place->pos;
        const ImVec2 tip(c.x + d.x * size * 0.6f, c.y + d.y * size * 0.6f);
        const ImVec2 baseCentre(c.x - d.x * size * 0.4f, c.y - d.y * size * 0.4f);
        const float half = size * 0.36f;  // narrow enough that the tip reads as the tip at small sizes
        const ImVec2 left(baseCentre.x + n.x * half, baseCentre.y + n.y * half);
        const ImVec2 right(baseCentre.x - n.x * half, baseCentre.y - n.y * half);
        const ImVec4 colV = WithAlpha(isTeam ? V4(cfg.esp.teamColor) : V4(cfg.esp.enemyColor), a.opacity);
        if (a.outline) dl->AddTriangle(tip, left, right, U32(WithAlpha(ImVec4(0, 0, 0, 1), a.opacity * 0.8f)), 3.0f);
        dl->AddTriangleFilled(tip, left, right, U32(colV));
        if (a.showDistance) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.0fm", distM);
            TextAt(dl, ImVec2(c.x - d.x * (size * 0.5f + 14.0f), c.y - d.y * (size * 0.5f + 14.0f) - 6.0f), U32(WithAlpha(kText, a.opacity)), buf, 0.85f, true);
        }
    }
}

std::optional<float> Ui::EffectiveGravity(const Snapshot& snap) const {
    if (snap.grenade.gravity) return snap.grenade.gravity;  // the user's value beats the calibration
    if (calibratedGravity_) return static_cast<float>(*calibratedGravity_);
    return std::nullopt;
}

// Appends one timestamped position per new game position of every thrown grenade, and turns clean mid-air windows into
// gravity estimates until enough of them agree.
void Ui::UpdateFlights(const Snapshot& snap, const Settings& cfg) {
    const bool fresh = snap.captureSec > lastCaptureSec_;  // the overlay runs faster than the capture thread
    lastCaptureSec_ = snap.captureSec;
    const double horizon = std::max(cfg.trajectory.trailSeconds, 0.6f) + 0.5;

    for (const auto& pr : snap.projectiles) {
        FlightTrack& ft = flights_[pr.entity];
        ft.name = pr.name;
        ft.seen = frame_;
        if (!fresh) continue;
        if (!ft.samples.empty()) {
            const float moved = Distance(ft.samples.back().p, pr.origin);
            if (moved > 600.0f) ft.samples.clear();  // the slot now holds a different entity
            else if (moved < 0.01f) continue;        // no new game position yet
        }
        ft.samples.push_back({snap.captureSec, pr.origin});
        const double cutoff = snap.captureSec - horizon;
        const auto keep = std::find_if(ft.samples.begin(), ft.samples.end(), [&](const TrackSample& s) { return s.t >= cutoff; });
        ft.samples.erase(ft.samples.begin(), keep);
        if (ft.samples.size() > 512) ft.samples.erase(ft.samples.begin(), ft.samples.end() - 512);

        if (!snap.grenade.gravity && snap.captureSec - ft.lastVote >= 0.5) {
            std::vector<TrackSample> window;
            for (const auto& s : ft.samples)
                if (s.t >= snap.captureSec - 0.4) window.push_back(s);
            const auto fit = FitFlight(window, 0.25, 8, 1.5);
            if (fit && fit->gravity >= 200.0 && fit->gravity <= 2500.0) {
                ft.lastVote = snap.captureSec;
                gravityVotes_.push_back(fit->gravity);
                if (gravityVotes_.size() > 9) gravityVotes_.erase(gravityVotes_.begin());
                if (const auto g = ConsensusGravity(gravityVotes_)) calibratedGravity_ = g;
            }
        }
    }
    for (auto it = flights_.begin(); it != flights_.end();) it = it->second.seen != frame_ ? flights_.erase(it) : std::next(it);
}

void Ui::DrawTrajectory(const Snapshot& snap, const Settings& cfg, ImVec2 screen, std::vector<std::string>& notices) {
    const Settings::Trajectory& t = cfg.trajectory;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const auto gravity = EffectiveGravity(snap);

    // Polyline in world space; alpha ramps from `a0` at the first point to `a1` at the last.
    const auto drawPath = [&](const std::vector<Vec3>& pts, const ImVec4& colour, float a0, float a1) {
        if (pts.size() < 2) return;
        std::optional<ImVec2> prev;
        for (size_t i = 0; i < pts.size(); ++i) {
            const auto s = WorldToScreen(snap.viewMatrix, pts[i], screen.x, screen.y);
            std::optional<ImVec2> cur;
            if (s) cur = ImVec2(s->x, s->y);
            if (prev && cur) {
                const float f = static_cast<float>(i) / static_cast<float>(pts.size() - 1);
                const float alpha = a0 + (a1 - a0) * f;
                dl->AddLine(*prev, *cur, IM_COL32(0, 0, 0, static_cast<int>(150.0f * alpha)), t.thickness + 1.5f);
                dl->AddLine(*prev, *cur, U32(WithAlpha(colour, alpha)), t.thickness);
            }
            prev = cur;
        }
    };
    const auto landing = [&](Vec3 p, const ImVec4& colour) {
        if (!t.landingMarker) return;
        if (const auto s = WorldToScreen(snap.viewMatrix, p, screen.x, screen.y)) {
            dl->AddCircle(ImVec2(s->x, s->y), 5.0f, IM_COL32(0, 0, 0, 200), 16, 3.0f);
            dl->AddCircle(ImVec2(s->x, s->y), 5.0f, U32(colour), 16, 1.5f);
        }
    };

    bool needGravity = false;
    for (const auto& [entity, ft] : flights_) {
        if (ft.samples.size() < 2) continue;
        const double newest = ft.samples.back().t;
        if (t.trail) {
            std::vector<Vec3> pts;
            for (const auto& s : ft.samples)
                if (s.t >= newest - t.trailSeconds) pts.push_back(s.p);
            if (pts.size() > 160) {  // keep the segment count bounded; always keep the newest point
                std::vector<Vec3> thin;
                const size_t stride = (pts.size() + 159) / 160;
                for (size_t i = 0; i < pts.size(); i += stride) thin.push_back(pts[i]);
                thin.push_back(pts.back());
                pts.swap(thin);
            }
            drawPath(pts, V4(t.trailColor), 0.1f, 1.0f);
        }
        if (t.prediction) {
            std::vector<TrackSample> window;
            for (const auto& s : ft.samples)
                if (s.t >= newest - 0.4) window.push_back(s);
            const auto fit = FitFlight(window, 0.12, 6, 1.5);
            if (!fit || Length(fit->velocity) < 40.0f) continue;  // at rest, bouncing, or not enough clean samples
            if (!gravity) {
                needGravity = true;
                continue;
            }
            const auto path = SimulateFlight(fit->position, fit->velocity, *gravity, 1.0f / 60.0f, t.predictSeconds);
            drawPath(path, V4(t.predictColor), 1.0f, 0.35f);
            landing(path.back(), V4(t.predictColor));
        }
    }
    if (needGravity) notices.emplace_back("grenade prediction: calibrating gravity from observed flights (or set grenade_gravity)");

    if (t.heldPreview && snap.heldGrenade && snap.localAlive) {
        if (!snap.grenade.throwSpeed) {
            notices.emplace_back("grenade preview off: grenade_throw_speed is not set in overrides.json");
        } else if (!gravity) {
            notices.emplace_back("grenade preview off: gravity not calibrated yet, throw a grenade or set grenade_gravity");
        } else {
            const float strength = snap.heldGrenade->throwStrength.value_or(1.0f);
            const float speed = ThrowSpeed(*snap.grenade.throwSpeed, snap.grenade.throwMinFraction, strength);
            const Vec3 velocity = LaunchVelocity(snap.viewAngles, speed, snap.grenade.pitchBiasDeg.value_or(0.0f), {});
            std::optional<float> floorZ;
            if (t.floorAtFeet) floorZ = snap.localOrigin.z;
            const auto path = SimulateFlight(snap.localEye, velocity, *gravity, 1.0f / 60.0f, t.predictSeconds, floorZ);
            drawPath(path, V4(t.previewColor), 1.0f, 0.5f);
            landing(path.back(), V4(t.previewColor));
        }
    }
}

}  // namespace li
