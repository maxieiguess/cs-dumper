// lithium control panel: a replica of the reference GUI. Flat near-black window, 25px title and tab bands with
// faded accent lines, titled panels, 11px verdana, square checkboxes, thin accent sliders, text-only key binds.
// Everything is drawn into ImGui::GetWindowDrawList() and eased with ImLerp.
#include "Gfx.hpp"
#include "Menu.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <vector>
#include <string>

#include <Windows.h>

#include "resource_ids.h"
#include "Sounds.hpp"

namespace li {
namespace {

using gfx::Ease;
using gfx::Lerp;
using gfx::Stop;

// ---------- metrics (from the reference style: padding 8, item spacing 8, frame padding 0, verdana 11) ----------
constexpr float kWinW = 588.0f;
constexpr float kWinH = 559.0f;
constexpr float kBand = 25.0f;     // title band and tab band
constexpr float kPad = 8.0f;       // window / panel padding and item spacing
constexpr float kHead = 20.0f;     // panel title band
constexpr float kRound = 5.0f;     // window rounding
constexpr float kPanelRound = 3.0f;
constexpr float kFont = 11.0f;
constexpr float kLeftW = 286.0f, kRightW = 278.0f;  // the reference splits the content width this way

constexpr ImU32 kWindowBg = IM_COL32(10, 10, 10, 255);
constexpr ImU32 kPanelBg = IM_COL32(15, 15, 15, 255);
constexpr ImU32 kFrameBg = IM_COL32(25, 25, 25, 255);   // frames, bands, combo popups
constexpr ImU32 kPopupBg = IM_COL32(20, 20, 20, 255);
constexpr ImU32 kEdge = IM_COL32(50, 50, 50, 100);      // 1px borders
constexpr ImU32 kEdgeSolid = IM_COL32(50, 50, 50, 255);
constexpr ImU32 kWhite = IM_COL32(255, 255, 255, 255);

struct Fonts {
    ImFont* body = nullptr;
    ImFont* bold = nullptr;
} g_fonts;

ImU32 g_accent = IM_COL32(46, 140, 97, 255);
bool g_changed = false;
float g_x = 0.0f;  // content left / width of the current panel (window coordinates)
float g_w = 0.0f;
ImVec2 g_base{};
float g_colY[2]{};
float g_lastRowY = 0.0f;  // screen y of the previous row, so a bind can sit on it

ImGuiID g_capturing = 0;
bool g_prevDown[256]{};

ImU32 Alpha(ImU32 c, float a) { return gfx::WithAlpha(c, a); }
ImVec2 TextSize(ImFont* f, const char* s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, s); }
void Text(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 col, const char* s) { dl->AddText(f, f->FontSize, ImVec2(std::floor(p.x), std::floor(p.y)), col, s); }
void TextCenter(ImDrawList* dl, ImFont* f, ImVec2 a, ImVec2 b, ImU32 col, const char* s) {
    const ImVec2 sz = TextSize(f, s);
    Text(dl, f, ImVec2((a.x + b.x - sz.x) * 0.5f, (a.y + b.y - sz.y) * 0.5f), col, s);
}
// Thin horizontal accent bar that fades out at both ends and glows: a bright 1px core with a soft halo of
// fading strips above and below it. Drawn at (x0..x1, y).
void GlowLine(ImDrawList* dl, float x0, float x1, float y) {
    const Stop core[] = {{0.0f, Alpha(g_accent, 0.0f)}, {0.5f, g_accent}, {1.0f, Alpha(g_accent, 0.0f)}};
    constexpr int kHalo = 5;
    for (int i = kHalo; i >= 1; --i) {
        const float a = 0.16f * (1.0f - static_cast<float>(i - 1) / kHalo);
        const Stop halo[] = {{0.0f, Alpha(g_accent, 0.0f)}, {0.5f, Alpha(g_accent, a)}, {1.0f, Alpha(g_accent, 0.0f)}};
        const float inset = static_cast<float>(i) * 6.0f;  // the halo narrows as it spreads
        const float hx0 = x0 + inset, hx1 = x1 - inset;
        if (hx1 - hx0 < 8.0f) continue;
        gfx::RoundedGradient(dl, ImVec2(hx0, y - static_cast<float>(i)), ImVec2(hx1, y), 0.0f, 0, halo, 3, false);
        gfx::RoundedGradient(dl, ImVec2(hx0, y + 1.0f), ImVec2(hx1, y + 1.0f + static_cast<float>(i)), 0.0f, 0, halo, 3, false);
    }
    gfx::RoundedGradient(dl, ImVec2(x0, y), ImVec2(x1, y + 1.0f), 0.0f, 0, core, 3, false);
}

// label colour: white at half strength, full when hovered / on
ImU32 Dimmed(float t) { return Alpha(kWhite, ImLerp(0.5f, 1.0f, t)); }

// ---------- key names ----------
std::string VkName(int vk) {
    switch (vk) {
        case 0: return "None";
        case VK_LBUTTON: return "Mouse 1";
        case VK_RBUTTON: return "Mouse 2";
        case VK_MBUTTON: return "Mouse 3";
        case VK_XBUTTON1: return "Mouse 4";
        case VK_XBUTTON2: return "Mouse 5";
        case VK_SHIFT: return "Shift";
        case VK_CONTROL: return "Ctrl";
        case VK_MENU: return "Alt";
        default: break;
    }
    UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    switch (vk) {  // keys whose scan code needs the extended bit to get the right name
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK: case VK_RCONTROL: case VK_RMENU:
            sc |= 0x100;
            break;
        default: break;
    }
    wchar_t w[64]{};
    if (sc == 0 || GetKeyNameTextW(static_cast<LONG>(sc << 16), w, 64) <= 0) return "Key " + std::to_string(vk);
    char out[128]{};
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

// While capturing, returns true once a key was pressed (0 means cleared with Escape).
bool CaptureKey(int& key) {
    bool pressed = false;
    int found = -1;
    for (int vk = 1; vk < 255; ++vk) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (down && !g_prevDown[vk] && found < 0) found = vk;
        g_prevDown[vk] = down;
    }
    if (found >= 0) {
        key = found == VK_ESCAPE ? 0 : found;
        pressed = true;
    }
    return pressed;
}

void ComboItems(const char* label, int& v, const std::vector<const char*>& items);
void Combo(const char* label, int& v, std::initializer_list<const char*> items) { ComboItems(label, v, std::vector<const char*>(items)); }

// Combo over a sound name stored as text; index 0 is "System beep" (empty name).
void SoundCombo(const char* label, std::string& name, const std::vector<std::string>& names) {
    std::vector<const char*> items{"System beep"};
    int cur = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        items.push_back(names[i].c_str());
        if (names[i] == name) cur = static_cast<int>(i) + 1;
    }
    const int before = cur;
    ComboItems(label, cur, items);
    if (cur != before) name = cur == 0 ? std::string() : names[static_cast<size_t>(cur) - 1];
}

void BeginCapture(ImGuiID id) {
    g_capturing = id;
    for (int vk = 1; vk < 255; ++vk) g_prevDown[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;  // the click itself must not bind
}

// ---------- widgets ----------
// Every widget is one InvisibleButton for input; the pixels come from the draw list. Rows are spaced by the
// window's ItemSpacing (8), so a widget only ever reports its own height.
struct Hit {
    ImVec2 a;
    bool hovered, held, pressed;
    ImGuiID id;
};

Hit Item(const char* label, float h, float width = -1.0f) {
    ImGui::SetCursorPosX(g_x);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width < 0 ? g_w : width, h));
    g_lastRowY = a.y;
    return {a, ImGui::IsItemHovered(), ImGui::IsItemActive(), pressed, ImGui::GetItemID()};
}

void Toggle(const char* label, bool& v) {
    const Hit r = Item(label, kFont);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (r.pressed) {
        v = !v;
        g_changed = true;
    }
    const float on = Ease(r.id + 1, v ? 1.0f : 0.0f, 16.0f);
    const float lit = Ease(r.id + 2, (r.hovered || v) ? 1.0f : 0.0f, 14.0f);
    const ImVec2 b0 = r.a, b1(r.a.x + kFont, r.a.y + kFont);
    dl->AddRectFilled(b0, b1, kFrameBg, 2.0f);
    if (on > 0.003f) dl->AddRectFilled(b0, b1, Alpha(g_accent, on), 2.0f);
    dl->AddRect(b0, b1, kEdge, 2.0f);
    Text(dl, g_fonts.body, ImVec2(b1.x + 6.0f, r.a.y - 1.0f), Dimmed(lit), label);
}

void Slider(const char* label, float& v, float lo, float hi, const char* fmt, bool integer) {
    const float h = kFont - 2.0f;  // bar height
    const Hit r = Item(label, kFont + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (r.held) {
        const float t = ImSaturate((ImGui::GetIO().MousePos.x - r.a.x) / g_w);
        float nv = lo + t * (hi - lo);
        if (integer) nv = std::round(nv);
        if (nv != v) {
            v = nv;
            g_changed = true;
        }
    }
    const float t = ImSaturate((v - lo) / (hi - lo));
    const float fill = Ease(r.id + 1, std::floor(t * g_w), 22.0f);
    const float lit = Ease(r.id + 2, (r.hovered || r.held) ? 1.0f : 0.0f, 14.0f);

    char buf[48];
    std::snprintf(buf, sizeof(buf), fmt, integer ? static_cast<double>(std::lround(v)) : static_cast<double>(v));
    Text(dl, g_fonts.body, ImVec2(r.a.x, r.a.y - 4.0f), Dimmed(lit), label);
    Text(dl, g_fonts.body, ImVec2(r.a.x + g_w - TextSize(g_fonts.body, buf).x, r.a.y - 3.0f), Dimmed(lit), buf);

    const ImVec2 b0(r.a.x, r.a.y + kFont), b1(r.a.x + g_w, r.a.y + kFont + h);
    dl->AddRectFilled(b0, b1, kFrameBg, 2.0f);
    if (fill > 0.5f) dl->AddRectFilled(b0, ImVec2(b0.x + fill, b1.y), g_accent, fill > 1.0f ? 2.0f : 0.0f);
    dl->AddRect(b0, b1, kEdge, 2.0f);
}

void SliderF(const char* label, float& v, float lo, float hi, const char* fmt = "%.2f") { Slider(label, v, lo, hi, fmt, false); }

void SliderI(const char* label, int& v, int lo, int hi, const char* fmt = "%.0f") {
    float f = static_cast<float>(v);
    const float before = f;
    Slider(label, f, static_cast<float>(lo), static_cast<float>(hi), fmt, true);
    if (f != before) v = static_cast<int>(std::lround(f));
}

// A text-only list entry: white at half strength, full on hover, accent when selected.
bool Entry(const char* text, bool selected, ImVec2 pos, float w) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(text, ImVec2(w, kFont + 8.0f));
    const ImGuiID id = ImGui::GetItemID();
    const float hov = Ease(id + 1, ImGui::IsItemHovered() ? 1.0f : 0.0f, 16.0f);
    const float sel = Ease(id + 2, selected ? 1.0f : 0.0f, 16.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Text(dl, g_fonts.body, ImVec2(pos.x + 4.0f, pos.y + 4.0f), Lerp(Dimmed(hov), g_accent, sel), text);
    return clicked;
}

void PopupStyleBegin(ImU32 bg, ImVec2 padding) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, kPanelRound);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kPad, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(bg));
}
void PopupStyleEnd() {
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
}
void PopupOutline() {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();
    dl->AddRect(ImGui::GetWindowPos(), ImGui::GetWindowPos() + ImGui::GetWindowSize(), kEdge, kPanelRound);
    dl->PopClipRect();
}

void ComboItems(const char* label, int& v, const std::vector<const char*>& items) {
    const float bh = kFont + 6.0f;
    const Hit r = Item(label, kFont + bh);
    // Scope the popup and its entries to this row: two combos in one card (hit sound + kill sound) otherwise share the
    // popup id "##pop", so one click opened both lists on top of each other and raised the duplicate-ID warning.
    ImGui::PushID(static_cast<int>(r.id));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int n = static_cast<int>(items.size());
    v = std::clamp(v, 0, n - 1);
    const bool open = ImGui::IsPopupOpen("##pop");
    const float lit = Ease(r.id + 1, (r.hovered || open) ? 1.0f : 0.0f, 14.0f);
    const float arrow = Ease(r.id + 2, open ? 1.0f : 0.0f, 16.0f);

    Text(dl, g_fonts.body, ImVec2(r.a.x, r.a.y - 4.0f), Dimmed(lit), label);
    const ImVec2 b0(r.a.x, r.a.y + kFont), b1(r.a.x + g_w, r.a.y + kFont + bh);
    dl->AddRectFilled(b0, b1, kFrameBg, 3.0f);
    dl->AddRect(b0, b1, kEdge, 2.0f);
    dl->PushClipRect(b0, ImVec2(b1.x - 18.0f, b1.y), true);
    Text(dl, g_fonts.body, ImVec2(b0.x + 4.0f, b0.y + (bh - kFont) * 0.5f), Dimmed(lit), items[static_cast<size_t>(v)]);
    dl->PopClipRect();
    {   // chevron: down when closed, up when open
        const ImVec2 c(b1.x - 10.0f, (b0.y + b1.y) * 0.5f);
        const float d = ImLerp(2.0f, -2.0f, arrow);
        dl->AddLine(ImVec2(c.x - 3.5f, c.y - d * 0.5f - 1.0f), ImVec2(c.x, c.y + d * 0.5f + 1.0f), g_accent);
        dl->AddLine(ImVec2(c.x, c.y + d * 0.5f + 1.0f), ImVec2(c.x + 3.5f, c.y - d * 0.5f - 1.0f), g_accent);
    }

    if (r.pressed) ImGui::OpenPopup("##pop");
    ImGui::SetNextWindowPos(ImVec2(b0.x, b1.y + 1.0f));
    ImGui::SetNextWindowSize(ImVec2(g_w, static_cast<float>(n) * (kFont + 8.0f) + 4.0f));
    PopupStyleBegin(kFrameBg, ImVec2(0.0f, 2.0f));
    if (ImGui::BeginPopup("##pop", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                       ImGuiWindowFlags_NoTitleBar)) {
        const ImVec2 p = ImGui::GetWindowPos() + ImVec2(0.0f, 2.0f);
        int idx = 0;
        for (const char* item : items) {
            if (Entry(item, idx == v, ImVec2(p.x, p.y + static_cast<float>(idx) * (kFont + 8.0f)), g_w)) {
                v = idx;
                g_changed = true;
                ImGui::CloseCurrentPopup();
            }
            ++idx;
        }
        PopupOutline();
        ImGui::EndPopup();
    }
    PopupStyleEnd();
    ImGui::PopID();
}

// "[none]" / "[...]" / key name, right-aligned at the row's right edge. Click to capture, right-click for the mode.
void KeyText(const char* id, int& key, BindMode* mode, float rowY) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    char shown[64];
    const ImGuiID wid = ImGui::GetID(id);
    const bool capturing = g_capturing == wid;
    if (capturing) std::snprintf(shown, sizeof(shown), "[...]");
    else if (key == 0) std::snprintf(shown, sizeof(shown), "[none]");
    else {
        std::string n = VkName(key);
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::snprintf(shown, sizeof(shown), "%s", n.c_str());
    }
    const ImVec2 sz = TextSize(g_fonts.body, shown);
    const ImVec2 pos(ImGui::GetWindowPos().x + g_x + g_w - sz.x - ImGui::GetScrollX() + 0.0f, rowY - 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(pos.x - 2.0f, rowY - 2.0f));
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(sz.x + 4.0f, kFont + 3.0f));
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID bid = ImGui::GetItemID();
    if (clicked) BeginCapture(bid);
    if (g_capturing == bid && CaptureKey(key)) {
        g_capturing = 0;
        g_changed = true;
    }
    if (g_capturing == bid && ImGui::IsMouseClicked(0) && !hovered) g_capturing = 0;
    if (mode && hovered && ImGui::IsMouseClicked(1)) ImGui::OpenPopup("##mode");
    const float lit = Ease(bid + 1, g_capturing == bid ? 1.0f : 0.0f, 14.0f);
    Text(dl, g_fonts.body, pos, Lerp(Alpha(kWhite, 0.5f), g_accent, lit), shown);

    if (mode) {
        ImGui::SetNextWindowPos(ImVec2(pos.x + sz.x + 5.0f, rowY + kFont));
        ImGui::SetNextWindowSize(ImVec2(61.0f, 3.0f * (kFont + 8.0f) + 4.0f));
        PopupStyleBegin(kPopupBg, ImVec2(0.0f, 2.0f));
        if (ImGui::BeginPopup("##mode", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar)) {
            static const char* const kModes[] = {"always on", "hold", "toggle"};
            const ImVec2 p = ImGui::GetWindowPos() + ImVec2(0.0f, 2.0f);
            for (int i = 0; i < 3; ++i)
                if (Entry(kModes[i], static_cast<int>(*mode) == i, ImVec2(p.x, p.y + static_cast<float>(i) * (kFont + 8.0f)), 61.0f)) {
                    *mode = static_cast<BindMode>(i);
                    g_changed = true;
                }
            PopupOutline();
            ImGui::EndPopup();
        }
        PopupStyleEnd();
    }
}

// The bind sits on the previous row, like the reference's SameLine keybind.
void Bind(const char* what, KeyBind& kb) {
    ImGui::PushID(what);
    const ImVec2 keep = ImGui::GetCursorScreenPos();
    KeyText("bind", kb.key, &kb.mode, g_lastRowY);
    ImGui::SetCursorScreenPos(keep);
    ImGui::PopID();
}

void KeyRow(const char* label, int& key) {
    ImGui::PushID(label);
    const Hit r = Item(label, kFont);
    const ImVec2 keep = ImGui::GetCursorScreenPos();
    Text(ImGui::GetWindowDrawList(), g_fonts.body, ImVec2(r.a.x, r.a.y - 1.0f), Dimmed(r.hovered ? 1.0f : 0.0f), label);
    KeyText("key", key, nullptr, r.a.y);
    ImGui::SetCursorScreenPos(keep);
    ImGui::PopID();
}

void ColorEdit(const char* label, Color4& c, bool alpha = false) {
    const Hit r = Item(label, kFont);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool open = ImGui::IsPopupOpen("##cp");
    const float lit = Ease(r.id + 1, (r.hovered || open) ? 1.0f : 0.0f, 14.0f);
    Text(dl, g_fonts.body, ImVec2(r.a.x, r.a.y - 1.0f), Dimmed(lit), label);

    const ImVec2 s0(r.a.x + g_w - 15.0f, r.a.y + 0.5f), s1(r.a.x + g_w, r.a.y + 10.5f);
    if (alpha) {
        dl->AddRectFilled(s0, s1, IM_COL32(60, 60, 60, 255), 2.0f);
        dl->PushClipRect(s0, s1, true);
        dl->AddRectFilled(ImVec2(s0.x + 5, s0.y), ImVec2(s0.x + 10, s0.y + 5), IM_COL32(100, 100, 100, 255));
        dl->AddRectFilled(ImVec2(s0.x, s0.y + 5), ImVec2(s0.x + 5, s1.y), IM_COL32(100, 100, 100, 255));
        dl->AddRectFilled(ImVec2(s0.x + 10, s0.y + 5), ImVec2(s1.x, s1.y), IM_COL32(100, 100, 100, 255));
        dl->PopClipRect();
    }
    dl->AddRectFilled(s0, s1, ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], alpha ? c[3] : 1.0f)), 2.0f);
    dl->AddRect(s0, s1, kEdge, 2.0f);

    if (r.pressed) ImGui::OpenPopup("##cp");
    ImGui::SetNextWindowPos(ImVec2(s1.x, s1.y + kPad), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    PopupStyleBegin(kPopupBg, ImVec2(kPad, kPad));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kPad, kPad));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(kFrameBg));
    if (ImGui::BeginPopup("##cp", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushItemWidth(150.0f);
        const ImGuiColorEditFlags flags = ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_PickerHueBar |
                                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
                                          (alpha ? ImGuiColorEditFlags_AlphaBar : ImGuiColorEditFlags_NoAlpha);
        if (ImGui::ColorPicker4("##picker", c.data(), flags)) g_changed = true;
        ImGui::PopItemWidth();
        PopupOutline();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    PopupStyleEnd();
}

bool Button(const char* label, bool primary = false) {
    (void)primary;
    const float h = kFont + 14.0f;  // 21px item plus the 2px the reference frame adds on every side
    ImGui::SetCursorPosX(g_x);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(g_w, h));
    const ImGuiID id = ImGui::GetItemID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float down = Ease(id + 1, (pressed || ImGui::IsItemActive()) ? 1.0f : 0.0f, 20.0f);
    const float lit = Ease(id + 2, (ImGui::IsItemHovered() || ImGui::IsItemActive()) ? 1.0f : 0.0f, 14.0f);
    const ImVec2 b1(a.x + g_w, a.y + h);
    dl->AddRectFilled(a, b1, kFrameBg, 2.0f);
    if (down > 0.003f) dl->AddRectFilled(a, b1, Alpha(g_accent, down), 2.0f);
    dl->AddRect(a, b1, kEdge, 2.0f);
    TextCenter(dl, g_fonts.body, a, b1, Dimmed(lit), label);
    return pressed;
}

void TextField(const char* label, std::string& s, size_t maxLen) {
    ImGui::SetCursorPosX(g_x);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    Text(ImGui::GetWindowDrawList(), g_fonts.body, ImVec2(a.x, a.y - 4.0f), Alpha(kWhite, 0.5f), label);
    ImGui::Dummy(ImVec2(g_w, kFont));
    ImGui::SetCursorPos(ImVec2(g_x, ImGui::GetCursorPosY() - kPad));  // field sits directly under its label
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "%s", s.c_str());
    const float bh = kFont + 6.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(kFrameBg));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kWhite));
    ImGui::SetNextItemWidth(g_w);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InputText("##field", buf, static_cast<int>(std::min(maxLen + 1, sizeof(buf))))) {
        s = buf;
        g_changed = true;
    }
    ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + g_w, p.y + bh), kEdge, 2.0f);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void Hint(const char* text) {
    ImGui::SetCursorPosX(g_x);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(Alpha(kWhite, 0.5f)));
    ImGui::PushTextWrapPos(g_x + g_w);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

// ---------- panels ----------
// A title band (20px, centred bold name, faded accent line under it) over a flat body. Auto-height; stacked
// panels in a column are 8px apart.
template <class F>
void Card(int col, const char* title, const char* icon, F&& body, int span = 1) {
    (void)icon;
    (void)span;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = col == 0 ? kLeftW : kRightW;
    const float x = col == 0 ? g_base.x : g_base.x + kLeftW + kPad;
    ImGui::SetCursorPos(ImVec2(x, g_colY[col]));
    const ImVec2 p0 = ImGui::GetCursorScreenPos();

    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::BeginGroup();
    ImGui::PushID(title);
    g_x = x + kPad;
    g_w = w - 2.0f * kPad;
    ImGui::Dummy(ImVec2(w, kHead));  // + 8 item spacing = first row at head + padding
    body();
    ImGui::Dummy(ImVec2(1, 0));
    ImGui::PopID();
    ImGui::EndGroup();
    const ImVec2 p1(p0.x + w, ImGui::GetItemRectMax().y);

    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(p0, p1, kPanelBg, kPanelRound);
    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + kHead), kFrameBg, kPanelRound, ImDrawFlags_RoundCornersTop);
    TextCenter(dl, g_fonts.bold, p0, ImVec2(p1.x, p0.y + kHead), Alpha(kWhite, 1.0f), title);
    dl->PushClipRect(p0, p1, true);  // keep the halo inside the panel
    GlowLine(dl, p0.x, p1.x, p0.y + kHead);
    dl->PopClipRect();
    dl->AddRect(p0, p1, kEdge, kPanelRound);
    dl->ChannelsMerge();

    g_colY[col] += (p1.y - p0.y) + kPad;
}

// ---------- pages ----------
void PageVisuals(Settings& cfg) {
    Card(0, "Players", "\uf06e", [&] {
        Settings::Esp& e = cfg.esp;
        Toggle("Enable ESP", e.enabled);
        Bind("esp", e.bind);
        Toggle("Boxes", e.boxes);
        Combo("Box style", e.boxStyle, {"Full", "Corners"});
        SliderF("Thickness", e.boxThickness, 1.0f, 4.0f, "%.1f px");
        Toggle("Outline", e.boxOutline);
        Toggle("Gradient fill", e.boxFill);
        if (e.boxFill) SliderF("Fill opacity (bottom)", e.fillAlpha, 0.0f, 1.0f);
        Toggle("Health bar", e.health);
        if (e.health) Toggle("Health number", e.healthText);
        Toggle("Names", e.names);
        Toggle("Distance", e.distance);
        Toggle("Skeleton", e.skeleton);
        if (e.skeleton) SliderF("Skeleton width", e.skeletonThickness, 0.5f, 3.0f, "%.1f px");
    });
    Card(0, "Colors", "\uf53f", [&] {
        ColorEdit("Enemy", cfg.esp.enemyColor);
        ColorEdit("Team", cfg.esp.teamColor);
        Toggle("Tint visible enemies", cfg.esp.visibleColorOn);
        if (cfg.esp.visibleColorOn) ColorEdit("Visible", cfg.esp.visibleColor);
    });
    Card(1, "Extras", "\uf067", [&] {
        Settings::Esp& e = cfg.esp;
        Toggle("Head dot", e.headDot);
        if (e.headDot) SliderF("Dot size", e.headDotSize, 1.0f, 8.0f, "%.1f px");
        Toggle("Snaplines", e.snaplines);
        if (e.snaplines) {
            Combo("Origin", e.snapOrigin, {"Bottom", "Center", "Top"});
            SliderF("Line width", e.snapThickness, 0.5f, 4.0f, "%.1f px");
        }
        Toggle("Teammates", e.teammates);
        Toggle("Bomb carrier tag", e.bombCarrier);
        SliderF("Max distance", e.maxDistance, 0.0f, 300.0f, "%.0f m");
        SliderF("Text scale", e.textScale, 0.6f, 1.6f, "%.2fx");
        SliderF("Smoothing", e.smoothing, 0.0f, 1.0f);
    });
    Card(1, "Bomb", "\uf1e2", [&] {
        Settings::Bomb& b = cfg.bomb;
        Toggle("Bomb ESP", b.enabled);
        Bind("bomb", b.bind);
        Toggle("World marker", b.worldMarker);
        Toggle("Banner", b.banner);
        if (b.banner) SliderF("Banner Y", b.bannerY, 0.0f, 400.0f, "%.0f px");
        ColorEdit("Color", b.color);
    });
    Card(0, "Dropped weapons", "", [&] {
        Settings::Weapons& w = cfg.weapons;
        Toggle("Dropped weapon ESP", w.enabled);
        Bind("weapons", w.bind);
        Toggle("Marker", w.marker);
        Toggle("Names", w.names);
        Toggle("Distance", w.distance);
        SliderF("Max distance", w.maxDistance, 0.0f, 300.0f, "%.0f m");
        SliderF("Text scale", w.textScale, 0.6f, 1.6f, "%.2fx");
        ColorEdit("Color", w.color);
    });
    Card(1, "Out-of-view arrows", "", [&] {
        Settings::Arrows& a = cfg.arrows;
        Toggle("Out-of-view arrows", a.enabled);
        Bind("arrows", a.bind);
        SliderF("Radius", a.radius, 60.0f, 600.0f, "%.0f px");
        SliderF("Size", a.size, 6.0f, 48.0f, "%.0f px");
        SliderF("Opacity", a.opacity, 0.1f, 1.0f);
        Toggle("Outline", a.outline);
        Toggle("Distance", a.showDistance);
        Toggle("Teammates", a.teammates);
        SliderF("Max distance", a.maxDistance, 0.0f, 300.0f, "%.0f m");
        Hint("Uses the player ESP enemy and team colors.");
    });
    Card(0, "Grenades", "", [&] {
        Settings::Trajectory& t = cfg.trajectory;
        Toggle("Grenade trajectory", t.enabled);
        Bind("trajectory", t.bind);
        Toggle("Trail", t.trail);
        if (t.trail) SliderF("Trail length", t.trailSeconds, 0.3f, 4.0f, "%.1f s");
        Toggle("Predicted flight", t.prediction);
        if (t.prediction) SliderF("Prediction time", t.predictSeconds, 0.5f, 5.0f, "%.1f s");
        Toggle("Held grenade preview", t.heldPreview);
        if (t.heldPreview) Toggle("Stop at feet height", t.floorAtFeet);
        Toggle("Landing marker", t.landingMarker);
        SliderF("Line width", t.thickness, 0.5f, 4.0f, "%.1f px");
        ColorEdit("Trail", t.trailColor);
        ColorEdit("Predicted", t.predictColor);
        ColorEdit("Preview", t.previewColor);
        Hint("Free flight only: no walls, ground or bounces are read.");
    });
}

int g_trigSel = 0;  // 0 = global tuning, n = trigger.weapons[n - 1]
int g_profSel = 0;
std::string g_profileName;
std::string g_confirmDelete;

std::string WeaponLabel(const std::string& designer) {
    return designer.rfind("weapon_", 0) == 0 ? designer.substr(7) : designer;
}

void TuningControls(TriggerTuning& t) {
    SliderI("Delay", t.delayMs, 0, 300, "%.0f ms");
    SliderI("Jitter", t.jitterMs, 0, 150, "%.0f ms");
    SliderI("Hold", t.holdMs, 10, 200, "%.0f ms");
    Toggle("Team check", t.teamCheck);
    Toggle("Head only", t.onlyHead);
    if (t.onlyHead) {
        SliderF("Head radius", t.headRadius, 2.0f, 12.0f, "%.1f u");
        Hint("Needs calibrated bones (Settings > Status).");
    }
    Toggle("Visible only", t.onlyVisible);
    Toggle("Auto stop", t.autoStop);
    if (t.autoStop) SliderF("Stop below", t.stopSpeed, 5.0f, 120.0f, "%.0f u/s");
}

void PageAim(Settings& cfg, MenuInfo& info) {
    Card(0, "Aimbot", "\uf05b", [&] {
        Settings::Aim& a = cfg.aim;
        Toggle("Enable aimbot", a.enabled);
        Bind("aim", a.bind);
        SliderF("FOV", a.fov, 0.5f, 30.0f, "%.1f deg");
        SliderF("Smoothing", a.smoothMs, 1.0f, 400.0f, "%.0f ms");
        Combo("Aim point", a.aimPoint, {"Head", "Custom"});
        if (a.aimPoint == 1) SliderF("Height", a.customHeight, 0.1f, 1.0f);
        Toggle("Lead moving targets", a.predict);
        Toggle("Target teammates", a.targetTeam);
        Toggle("Recoil compensation", a.compensateRecoil);
        Toggle("Only while firing", a.onlyWhileFiring);
        SliderF("Stickiness", a.stickiness, 0.2f, 1.0f);
        Toggle("Show aim point", a.drawTarget);
        Toggle("Draw FOV", a.drawFov);
        if (a.drawFov) ColorEdit("FOV color", a.fovColor, true);
    });
    Card(1, "Recoil control", "\uf0e7", [&] {
        Settings::Rcs& r = cfg.rcs;
        Toggle("Enable RCS", r.enabled);
        Bind("rcs", r.bind);
        SliderF("Pitch scale", r.pitchScale, 0.0f, 3.0f);
        SliderF("Yaw scale", r.yawScale, 0.0f, 3.0f);
    });
    Card(1, "Triggerbot", "\uf245", [&] {
        Settings::Trigger& t = cfg.trigger;
        Toggle("Enable triggerbot", t.enabled);
        Bind("trigger", t.bind);

        g_trigSel = std::clamp(g_trigSel, 0, static_cast<int>(t.weapons.size()));
        std::vector<std::string> labels{"Global (all weapons)"};
        for (const WeaponTrigger& w : t.weapons) labels.push_back(WeaponLabel(w.weapon) + (w.enabled ? "" : " (off)"));
        std::vector<const char*> ptrs;
        for (const std::string& s : labels) ptrs.push_back(s.c_str());
        ComboItems("Profile", g_trigSel, ptrs);

        if (g_trigSel == 0) {
            TuningControls(t);
            Hint("Global values apply to every weapon without its own profile.");
        } else {
            WeaponTrigger& w = t.weapons[static_cast<size_t>(g_trigSel - 1)];
            Toggle("Use this profile", w.enabled);
            Toggle("Fire with this weapon", w.allow);
            TuningControls(w.tuning);
            if (Button("Remove profile")) {
                t.weapons.erase(t.weapons.begin() + (g_trigSel - 1));
                g_trigSel = 0;
                g_changed = true;
            }
        }

        const bool have = std::any_of(t.weapons.begin(), t.weapons.end(), [&](const WeaponTrigger& w) { return w.weapon == info.activeWeapon; });
        if (info.activeWeapon.empty()) {
            Hint("Hold a weapon in game to add its profile.");
        } else if (!have && Button(("Add profile: " + WeaponLabel(info.activeWeapon)).c_str())) {
            WeaponTrigger w;
            w.weapon = info.activeWeapon;
            w.tuning = static_cast<const TriggerTuning&>(t);
            t.weapons.push_back(w);
            g_trigSel = static_cast<int>(t.weapons.size());
            g_changed = true;
        }

        if (t.autoStop || std::any_of(t.weapons.begin(), t.weapons.end(), [](const WeaponTrigger& w) { return w.tuning.autoStop; })) {
            KeyRow("Forward key", t.forwardKey);
            KeyRow("Back key", t.backKey);
            KeyRow("Left key", t.leftKey);
            KeyRow("Right key", t.rightKey);
            Hint("Auto stop taps the opposite move key for up to 0.4 s.");
        }
    });
}

void PageRage(Settings& cfg) {
    Card(0, "Rage aim", "\uf0e7", [&] {
        Settings::Rage& r = cfg.rage;
        Toggle("Enable rage aim", r.enabled);
        Bind("rage", r.bind);
        SliderF("FOV (0 = all)", r.fov, 0.0f, 360.0f, "%.0f deg");
        Toggle("Priority targeting", r.priority);
        if (r.priority) Hint("Visible first, then lowest health, then closest.");
        else Combo("Target", r.targetMode, {"Crosshair", "Distance", "Health"});
        Toggle("Visible only", r.onlyVisible);
        Toggle("Keep target", r.stickyTarget);
        Combo("Hitbox", r.hitbox, {"Head", "Chest", "Pelvis"});
        if (r.hitbox == 0) SliderI("Body aim below", r.baimBelowHp, 0, 100, "%.0f hp");
        Hint("No readable bone for the chosen hitbox means that target is skipped.");
        SliderF("Smoothing", r.smoothMs, 0.0f, 100.0f, "%.0f ms");
        Toggle("Target teammates", r.targetTeam);
        SliderF("Max distance", r.maxDistance, 0.0f, 100.0f, "%.0f m");
        Toggle("Draw target", r.drawTarget);
    });
    Card(1, "Auto fire", "\uf192", [&] {
        Settings::Rage& r = cfg.rage;
        Toggle("Auto fire", r.autoFire);
        Toggle("Auto stop", r.autoStop);
        if (r.autoStop) {
            SliderF("Stop below", r.stopSpeed, 5.0f, 120.0f, "%.0f u/s");
            Hint("Uses the forward / back / left / right keys set on the trigger page.");
        }
        if (r.autoFire) {
            Toggle("Fire only visible", r.fireOnlyVisible);
            SliderI("Lock delay", r.fireDelayMs, 0, 300, "%.0f ms");
            SliderI("Interval", r.fireIntervalMs, 20, 500, "%.0f ms");
            SliderF("Tolerance", r.fireToleranceDeg, 0.1f, 5.0f, "%.1f deg");
            SliderI("Hold", r.fireHoldMs, 10, 150, "%.0f ms");
        }
    });
}

void PageMovement(Settings& cfg) {
    Card(0, "Bunny hop", "\uf70c", [&] {
        Toggle("Enable bhop", cfg.bhop.enabled);
        Bind("bhop", cfg.bhop.bind);
        Toggle("Auto jump hold", cfg.bhop.autoHold);
        if (!cfg.bhop.autoHold) SliderI("Jump hold", cfg.bhop.holdMs, 5, 60, "%.0f ms");
    });
}

void PageMisc(Settings& cfg) {
    Card(0, "Hit sounds", "\uf028", [&] {
        Toggle("Enable hit sounds", cfg.hit.enabled);
        Bind("hit", cfg.hit.bind);
        const std::vector<std::string> names = sounds::Names();
        SoundCombo("Hit sound", cfg.hit.hitSoundName, names);
        Toggle("Kill sound", cfg.hit.killSound);
        if (cfg.hit.killSound) SoundCombo("Kill sound type", cfg.hit.killSoundName, names);
        SliderF("Volume", cfg.hit.volume, 0.1f, 1.0f, "%.1f");
        if (names.empty()) Hint("No .mp4 sounds found. Put .mp4 files in the sounds folder before building, or next to the exe.");
    });
    Card(0, "No flash", "\uf0eb", [&] {
        Toggle("Enable no flash", cfg.noFlash.enabled);
        Bind("noflash", cfg.noFlash.bind);
        SliderF("Max alpha", cfg.noFlash.maxAlpha, 0.0f, 255.0f, "%.0f");
    });
    Card(1, "Field of view", "\uf06e", [&] {
        Toggle("Enable FOV changer", cfg.fov.enabled);
        Bind("fov", cfg.fov.bind);
        SliderI("FOV", cfg.fov.fov, 60, 130, "%.0f");
    });
}

void PageHud(Settings& cfg) {
    Card(0, "Spectator list", "\uf0c0", [&] {
        Toggle("Enable spectator list", cfg.spectators.enabled);
        Bind("spectators", cfg.spectators.bind);
    });
    Card(1, "Spotify", "\uf1bc", [&] { Toggle("Enable Spotify card", cfg.spotify.enabled); });
    Card(1, "Layout", "\uf0b2", [&] { Hint("Drag HUD elements with the mouse while this menu is open."); });
}

void PageWatermark(Settings& cfg) {
    Settings::Watermark& w = cfg.watermark;
    Card(0, "Content", "\uf02b", [&] {
        Toggle("Enable watermark", w.enabled);
        Toggle("Show text", w.showText);
        if (w.showText) TextField("Text", w.text, 40);
        Toggle("FPS", w.showFps);
        Toggle("Frame time", w.showFrameTime);
        Toggle("Clock", w.showClock);
        if (w.showClock) {
            Toggle("24-hour", w.clock24h);
            Toggle("Seconds", w.showSeconds);
        }
        Toggle("Date", w.showDate);
        Toggle("Game status", w.showStatus);
        Combo("Separator", w.separator, {"|", "-", "/", "::", "."});
    });
    Card(0, "Position", "\uf0b2", [&] {
        Combo("Anchor", w.anchor, {"Free", "Top left", "Top right", "Bottom left", "Bottom right", "Top center"});
        if (w.anchor != 0) SliderF("Margin", w.margin, 0.0f, 100.0f, "%.0f px");
        else Hint("Drag it with the mouse while this menu is open.");
    });
    Card(1, "Style", "\uf1fc", [&] {
        SliderF("Scale", w.scale, 0.7f, 2.0f, "%.2fx");
        SliderF("Padding", w.padding, 2.0f, 20.0f, "%.0f px");
        SliderF("Rounding", w.rounding, 0.0f, 12.0f, "%.0f px");
        SliderF("Background opacity", w.bgOpacity, 0.0f, 1.0f);
        Toggle("Border", w.border);
        Toggle("Text shadow", w.textShadow);
        Combo("Accent bar", w.accentBar, {"None", "Top", "Bottom", "Left"});
        if (w.accentBar != 0) SliderF("Bar thickness", w.accentThickness, 1.0f, 6.0f, "%.0f px");
    });
    Card(1, "Colors", "\uf53f", [&] {
        Toggle("Use theme accent", w.useThemeAccent);
        if (!w.useThemeAccent) ColorEdit("Accent", w.accentColor);
        ColorEdit("Text", w.textColor);
        ColorEdit("Background", w.bgColor);
    });
}

void PageSettings(Settings& cfg, MenuInfo& info) {
    Card(0, "Interface", "\uf013", [&] {
        ColorEdit("Accent", cfg.theme.accent);
        KeyRow("Menu key", cfg.menuKey);
        Toggle("Allow build mismatch", cfg.allowBuildMismatch);
    });
    Card(0, "Config", "\uf0c7", [&] {
        if (Button("Save config", true)) info.saveRequested = true;
        if (Button("Load config")) info.loadRequested = true;
        if (Button("Reset to defaults")) info.resetRequested = true;
        if (Button("Unload")) info.quitRequested = true;
    });
    Card(0, "Profiles", "\uf0c7", [&] {
        g_profSel = std::clamp(g_profSel, 0, std::max(0, static_cast<int>(info.profiles.size()) - 1));
        if (info.profiles.empty()) {
            Hint("No profiles yet. Name one below and save it.");
        } else {
            std::vector<const char*> ptrs;
            for (const std::string& s : info.profiles) ptrs.push_back(s.c_str());
            ComboItems("Profile", g_profSel, ptrs);
            const size_t sel = static_cast<size_t>(g_profSel);
            const std::string name = info.profiles[sel];
            if (Button("Load profile", true)) {
                info.profileAction = MenuInfo::ProfileAction::Load;
                info.profileName = name;
                g_confirmDelete.clear();
            }
            if (Button("Overwrite with current")) {
                info.profileAction = MenuInfo::ProfileAction::Save;
                info.profileName = name;
            }
            if (g_confirmDelete == name) {
                if (Button("Confirm delete")) {
                    info.profileAction = MenuInfo::ProfileAction::Delete;
                    info.profileName = name;
                    g_confirmDelete.clear();
                }
            } else if (Button("Delete profile")) {
                g_confirmDelete = name;
            }
            int key = sel < info.profileKeys.size() ? info.profileKeys[sel] : 0;
            const int before = key;
            KeyRow("Hotkey", key);
            if (key != before) {
                info.profileHotkeyChanged = true;
                info.profileHotkeyName = name;
                info.profileHotkeyKey = key;
            }
        }
        TextField("New profile", g_profileName, 40);
        if (Button("Save as new")) {
            info.profileAction = MenuInfo::ProfileAction::Save;
            info.profileName = g_profileName;
        }
        if (!info.activeProfile.empty()) Hint(("active: " + info.activeProfile).c_str());
        if (!info.profileStatus.empty()) Hint(info.profileStatus.c_str());
        Hint("Menu key, theme and build override are not changed by a profile.");
    });
    Card(1, "Status", "\uf05a", [&] {
        char line[200];
        const auto put = [&](const char* fmt, auto... args) {
            std::snprintf(line, sizeof(line), fmt, args...);
            Hint(line);
        };
        put("game: %s", info.attached ? "cs2.exe attached" : "cs2.exe not running");
        put("gate: %s", info.gate.empty() ? "open" : info.gate.c_str());
        put("offsets: %s", info.offsetStatus.c_str());
        put("source: %s", info.offsetSource.c_str());
        put("dump build: %d", info.dumpBuild);
        put("running build: %d", info.runningBuild);
        put("bones: %s", info.boneStatus.empty() ? "n/a" : info.boneStatus.c_str());
        if (!info.missing.empty()) {
            std::string m = "missing: ";
            for (size_t i = 0; i < info.missing.size() && i < 8; ++i) m += (i ? ", " : "") + info.missing[i];
            Hint(m.c_str());
        }
        if (Button("Refetch offsets")) info.refetchRequested = true;
    });
}

struct TabDef {
    const char* name;
};
constexpr TabDef kTabs[] = {{"visuals"}, {"aim"}, {"rage"}, {"movement"}, {"misc"}, {"hud"}, {"watermark"}, {"settings"}};

std::string BuildDate() {
    static const char* const months[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    const std::string d = __DATE__;  // "Mmm dd yyyy"
    const size_t m = std::string("JanFebMarAprMayJunJulAugSepOctNovDec").find(d.substr(0, 3)) / 3;
    return std::to_string(std::atoi(d.substr(4, 2).c_str())) + " " + months[m % 12] + " " + d.substr(7, 4);
}

}  // namespace

void Menu::Setup() {
    ImGuiIO& io = ImGui::GetIO();
    const ImWchar* ranges = io.Fonts->GetGlyphRangesCyrillic();

    // The first font added becomes ImGui's default, which the HUD draws with.
    const char* hud[] = {"C:\\Windows\\Fonts\\tahoma.ttf", "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf"};
    const auto load = [&](const char* const* list, int n, float size, bool crisp) -> ImFont* {
        for (int i = 0; i < n; ++i) {
            if (GetFileAttributesA(list[i]) == INVALID_FILE_ATTRIBUTES) continue;
            ImFontConfig cfg;
            if (crisp) {
                cfg.OversampleH = cfg.OversampleV = 1;
                cfg.PixelSnapH = true;
            }
            if (ImFont* f = io.Fonts->AddFontFromFileTTF(list[i], size, &cfg, ranges)) return f;
        }
        return nullptr;
    };
    ImFont* body = load(hud, 3, 13.0f, false);
    if (!body) {
        ImFontConfig cfg;
        cfg.SizePixels = 13.0f;
        body = io.Fonts->AddFontDefault(&cfg);
    }
    const char* regular[] = {"C:\\Windows\\Fonts\\verdana.ttf", "C:\\Windows\\Fonts\\tahoma.ttf", "C:\\Windows\\Fonts\\arial.ttf"};
    const char* bold[] = {"C:\\Windows\\Fonts\\verdanab.ttf", "C:\\Windows\\Fonts\\tahomabd.ttf", "C:\\Windows\\Fonts\\arialbd.ttf"};
    g_fonts.body = load(regular, 3, kFont, true);
    g_fonts.bold = load(bold, 3, kFont, true);
    if (!g_fonts.body) g_fonts.body = body;
    if (!g_fonts.bold) g_fonts.bold = g_fonts.body;
}

void Menu::SelectTab(int tab) { tab_ = std::clamp(tab, 0, 7); }

bool Menu::Draw(Settings& cfg, MenuInfo& info, ImVec2 screen) {
    g_changed = false;
    g_accent = ImGui::ColorConvertFloat4ToU32(ImVec4(cfg.theme.accent[0], cfg.theme.accent[1], cfg.theme.accent[2], 1.0f));

    if (!placed_) {
        pos_ = ImVec2(std::floor((screen.x - kWinW) * 0.5f), std::floor((screen.y - kWinH) * 0.5f));
        placed_ = true;
    }
    if (screen.x > kWinW + 16.0f && screen.y > kWinH + 16.0f) {
        pos_.x = std::clamp(pos_.x, 8.0f, screen.x - kWinW - 8.0f);
        pos_.y = std::clamp(pos_.y, 8.0f, screen.y - kWinH - 8.0f);
    }
    pos_ = ImVec2(std::floor(pos_.x), std::floor(pos_.y));

    ImGui::SetNextWindowPos(pos_, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kWinW, kWinH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kPad, kPad));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    ImGui::PushFont(g_fonts.body);
    const bool visible = ImGui::Begin("##lithium", nullptr,
                                      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing);
    if (visible) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 w0 = ImGui::GetWindowPos();
        const ImVec2 w1(w0.x + kWinW, w0.y + kWinH);

        // frame: body, the two bands and their fading accent lines, outline
        dl->AddRectFilled(w0, w1, kWindowBg, kRound);
        dl->AddRectFilled(w0, ImVec2(w1.x, w0.y + kBand), kFrameBg, kRound, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(ImVec2(w0.x, w1.y - kBand), w1, kFrameBg, kRound, ImDrawFlags_RoundCornersBottom);
        GlowLine(dl, w0.x, w1.x, w0.y + kBand - 1.0f);
        GlowLine(dl, w0.x, w1.x, w1.y - kBand);
        dl->AddRect(w0, w1, kEdgeSolid, kRound);

        // drag by the title band
        ImGui::SetCursorPos(ImVec2(0, 0));
        ImGui::InvisibleButton("##drag", ImVec2(kWinW, kBand));
        if (ImGui::IsItemActive()) pos_ = pos_ + ImGui::GetIO().MouseDelta;

        {   // "lithium" bold white + " | <build date>" accent, centred as one line
            static const std::string date = " | " + BuildDate();
            const ImVec2 ns = TextSize(g_fonts.bold, "lithium"), ds = TextSize(g_fonts.body, date.c_str());
            const float x = w0.x + (kWinW - ns.x - ds.x) * 0.5f, y = w0.y + (kBand - ns.y) * 0.5f;
            Text(dl, g_fonts.bold, ImVec2(x, y), kWhite, "lithium");
            Text(dl, g_fonts.body, ImVec2(x + ns.x, y), g_accent, date.c_str());
        }

        // tabs: text only; white at half strength, full on hover, accent when selected
        {
            const float tw = kWinW / 8.0f;
            for (int i = 0; i < 8; ++i) {
                ImGui::SetCursorPos(ImVec2(std::floor(static_cast<float>(i) * tw), kWinH - kBand));
                const ImVec2 a = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton(kTabs[i].name, ImVec2(std::floor(tw), kBand)) && tab_ != i) {
                    tab_ = i;
                    g_capturing = 0;
                }
                const ImGuiID id = ImGui::GetItemID();
                const float hot = Ease(id + 1, ImGui::IsItemHovered() ? 1.0f : 0.0f, 16.0f);
                const float sel = Ease(id + 2, tab_ == i ? 1.0f : 0.0f, 14.0f);
                TextCenter(dl, g_fonts.bold, a, ImVec2(a.x + tw, a.y + kBand), Lerp(Dimmed(hot), g_accent, sel), kTabs[i].name);
            }
        }

        // page: scrolls when the panels are taller than the space between the bands
        ImGui::SetCursorPos(ImVec2(0.0f, kBand));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImGui::ColorConvertU32ToFloat4(IM_COL32(50, 50, 50, 255)));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImGui::ColorConvertU32ToFloat4(Alpha(g_accent, 0.7f)));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImGui::ColorConvertU32ToFloat4(g_accent));
        if (ImGui::BeginChild("##page", ImVec2(kWinW, kWinH - 2.0f * kBand), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            g_base = ImVec2(kPad, kPad);
            g_colY[0] = g_colY[1] = kPad;
            switch (tab_) {
                case 0: PageVisuals(cfg); break;
                case 1: PageAim(cfg, info); break;
                case 2: PageRage(cfg); break;
                case 3: PageMovement(cfg); break;
                case 4: PageMisc(cfg); break;
                case 5: PageHud(cfg); break;
                case 6: PageWatermark(cfg); break;
                default: PageSettings(cfg, info); break;
            }
            ImGui::SetCursorPos(ImVec2(0.0f, std::max(g_colY[0], g_colY[1])));
            ImGui::Dummy(ImVec2(1, 0));
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(2);
    }
    ImGui::End();
    ImGui::PopFont();
    ImGui::PopStyleVar(4);
    return g_changed;
}

}  // namespace li
