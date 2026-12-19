#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>

#include "Binds.hpp"
#include "Features.hpp"
#include "Game.hpp"
#include "Menu.hpp"
#include "Sounds.hpp"
#include "Offsets.hpp"
#include "Overlay.hpp"
#include "Process.hpp"
#include "Profiles.hpp"
#include "Settings.hpp"
#include "Spotify.hpp"
#include "Ui.hpp"

namespace {

using Clock = std::chrono::steady_clock;

std::filesystem::path DataDir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    const bool ok = n > 0 && n < MAX_PATH;
    return (ok ? std::filesystem::path(buf) : std::filesystem::temp_directory_path()) / L"lithium";
}

struct FindState {
    DWORD pid = 0;
    HWND best = nullptr;
    long area = 0;
};

BOOL CALLBACK EnumGameWindow(HWND hwnd, LPARAM lparam) {
    auto* st = reinterpret_cast<FindState*>(lparam);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != st->pid) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    const long area = (rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > st->area) {
        st->area = area;
        st->best = hwnd;
    }
    return TRUE;
}

HWND FindGameWindow(DWORD pid) {
    FindState st;
    st.pid = pid;
    EnumWindows(EnumGameWindow, reinterpret_cast<LPARAM>(&st));
    return st.best;
}

bool GameClientRect(HWND hwnd, RECT& out) {
    RECT client{};
    if (!hwnd || IsIconic(hwnd) || !GetClientRect(hwnd, &client)) return false;
    POINT origin{0, 0};
    if (!ClientToScreen(hwnd, &origin)) return false;
    out = {origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    return true;
}


// LITHIUM_SHOT=<file.bmp>: renders one frame of the HUD and menu from synthetic data into a file and exits.
// The overlay window stays hidden, so nothing touches the screen and no game process is needed.
int RunShot(li::Overlay& overlay, li::Ui& ui, li::Menu& menu, const wchar_t* path) {
    const bool hudOnly = GetEnvironmentVariableW(L"LITHIUM_SHOT_NOMENU", nullptr, 0) > 0;  // HUD only, menu hidden
    li::Settings cfg;
    cfg.esp.boxes = true;
    cfg.esp.health = true;
    cfg.esp.names = true;
    cfg.esp.distance = true;
    cfg.esp.enabled = cfg.bomb.enabled = cfg.aim.enabled = cfg.spectators.enabled = true;
    cfg.spotify.enabled = cfg.watermark.enabled = true;
    cfg.hit.enabled = true;
    cfg.watermark.showClock = cfg.watermark.showStatus = true;
    cfg.esp.boxStyle = 1;
    cfg.esp.healthText = true;
    cfg.esp.snaplines = true;
    cfg.esp.boxFill = true;
    li::Snapshot snap;
    snap.dumpBuild = snap.runningBuild = 14201;
    snap.localTeam = 3;
    snap.localEye = {0, 0, 64};
    snap.viewMatrix = {};
    snap.viewMatrix[1] = -1.0f;
    snap.viewMatrix[6] = 1.7778f;
    snap.viewMatrix[12] = 1.0f;
    const auto player = [](int idx, const char* name, float x, float y, int hp, int team) {
        li::PlayerInfo p;
        p.index = idx;
        p.pawn = 0x1000 + static_cast<uintptr_t>(idx);  // the overlay keys per-player state by pawn
        p.name = name;
        p.health = hp;
        p.team = team;
        p.origin = {x, y, 0};
        p.eye = {x, y, 64};
        return p;
    };
    snap.players = {player(1, "enemy one", 500, -180, 100, 2), player(2, "enemy two", 900, 260, 55, 2), player(3, "enemy three", 330, 90, 18, 2)};
    li::BombInfo bomb;
    bomb.position = {700, -40, 0};
    bomb.site = 1;
    bomb.timeLeft = 23.4f;
    bomb.defusing = true;
    bomb.defuseLeft = 4.2f;
    snap.bomb = bomb;
    snap.localAlive = true;
    snap.localOrigin = {0, 0, 0};
    snap.players.push_back(player(4, "behind you", -400, 200, 100, 2));  // off screen: gets an out-of-view arrow
    snap.players.push_back(player(5, "far left", 150, 700, 80, 2));
    cfg.weapons.enabled = cfg.arrows.enabled = cfg.trajectory.enabled = true;
    cfg.arrows.showDistance = true;
    snap.weapons = {{1, "ak47", {600, 150, 0}}, {2, "awp", {450, -300, 0}}, {3, "m4a1 silencer", {900, -40, 0}}};
    snap.heldGrenade = li::HeldGrenade{"hegrenade", 1.0f, true};
    snap.grenade.gravity = 800.0f;  // synthetic values for this render only, not game data
    snap.grenade.throwSpeed = 700.0f;
    snap.spectators = {{"spec one", 4}, {"spec two", 5}};
    li::SpotifyTrack spotify{true, true, "Some Artist", "A Long Track Title"};
    spotify.positionSec = 83.0f;
    spotify.durationSec = 214.0f;
    spotify.fromMediaSession = true;
    spotify.sampledAt = std::chrono::steady_clock::now();
    {   // synthetic cover so the offscreen render shows the card layout
        auto img = std::make_shared<li::CoverImage>();
        img->width = img->height = 64;
        img->rgba.resize(64 * 64 * 4);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                uint8_t* px = &img->rgba[static_cast<size_t>(y * 64 + x) * 4];
                px[0] = static_cast<uint8_t>(40 + x * 3);
                px[1] = static_cast<uint8_t>(90 + y);
                px[2] = static_cast<uint8_t>(160 - x);
                px[3] = 255;
            }
        spotify.cover = img;
        spotify.coverId = 1;
    }
    li::BindEngine binds;  // all binds default to "always", so Poll makes everything active
    binds.Poll(cfg, false);
    li::MenuInfo info;
    info.attached = true;
    info.offsetSource = "github";
    info.offsetStatus = "fetched latest dump from GitHub";
    info.dumpBuild = info.runningBuild = 14201;
    info.boneStatus = "calibrating";
    const int kFrames = 150;
    for (int i = 0; i < kFrames; ++i) {
        overlay.BeginFrame();
        const SIZE sz = overlay.Size();
        const ImVec2 scr(static_cast<float>(sz.cx), static_cast<float>(sz.cy));
        {   // one synthetic grenade in free flight, one capture per frame so the trail and prediction have samples
            const double t = 0.006 * i;  // ends mid-flight on the last (captured) frame
            snap.captureSec = 100.0 + t;
            snap.projectiles = {{7, "hegrenade",
                                 {static_cast<float>(150.0 + 400.0 * t), static_cast<float>(-120.0 + 60.0 * t),
                                  static_cast<float>(60.0 + 350.0 * t - 400.0 * t * t)}}};
        }
        ui.DrawOverlay(snap, cfg, binds, spotify, scr, true);
        if (!hudOnly) menu.Draw(cfg, info, scr);
        overlay.EndFrame(i == kFrames - 1 ? path : nullptr);
        Sleep(16);
    }
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // The render thread competes with the game for CPU and GPU; a slightly higher priority keeps its frame pacing even.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    timeBeginPeriod(1);

    li::Overlay overlay;
    if (!overlay.Ok()) {
        MessageBoxW(nullptr, L"Could not create the overlay window or D3D11 device.", L"lithium", MB_ICONERROR);
        return 1;
    }
    {   // optional <name>.wav cues are looked up next to the exe
        wchar_t exe[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) SetCurrentDirectoryW(std::filesystem::path(exe).parent_path().c_str());
    }
    li::Ui ui;
    ui.Setup(overlay.Device());
    li::Menu menu;
    menu.Setup();
    li::sounds::Init();

    wchar_t shotPath[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LITHIUM_SHOT", shotPath, MAX_PATH) > 0) {
        wchar_t tabBuf[8]{};
        if (GetEnvironmentVariableW(L"LITHIUM_SHOT_TAB", tabBuf, 8) > 0) menu.SelectTab(_wtoi(tabBuf));
        return RunShot(overlay, ui, menu, shotPath);
    }

    const auto dataDir = DataDir();
    const std::wstring configPath = (dataDir / L"config.json").wstring();

    li::SettingsStore store;
    li::Settings cfg = store.Get();
    li::LoadSettings(cfg, configPath);
    store.Set(cfg);
    bool dirty = false;
    auto lastChange = std::chrono::steady_clock::now();

    li::ProfileStore profiles(dataDir / "profiles");
    std::vector<std::string> profileNames = profiles.List();
    std::vector<int> profileKeys;
    std::string activeProfile;
    std::string profileStatus;
    std::map<int, bool> hotkeyWasDown;  // edge detection for the profile hotkeys
    auto lastProfileScan = std::chrono::steady_clock::now();
    const auto refreshProfiles = [&] {
        profileNames = profiles.List();
        profileKeys.clear();
        for (const std::string& n : profileNames) profileKeys.push_back(profiles.Hotkey(n));
        lastProfileScan = std::chrono::steady_clock::now();
    };
    refreshProfiles();
    const auto loadProfile = [&](const std::string& name) {
        li::Settings loaded = cfg;
        if (profiles.Load(name, loaded)) {
            cfg = li::ApplyProfile(cfg, loaded);
            store.Set(cfg);
            dirty = true;
            lastChange = std::chrono::steady_clock::now();
            activeProfile = name;
            profileStatus = "loaded " + name;
        } else {
            profileStatus = "could not load " + name;
        }
    };

    std::future<li::LoadResult> loading = std::async(std::launch::async, [dataDir] { return li::LoadOffsets(dataDir); });
    std::shared_ptr<const li::OffsetSet> offsets;
    std::string offsetStatus = "fetching latest offsets...";

    li::BindEngine binds;
    std::unique_ptr<li::Process> proc;
    std::unique_ptr<li::FeatureRunner> runner;
    li::SnapshotHub hub;
    li::SpotifyPoller spotifyPoller;  // own thread: nothing here can stall a frame
    HWND gameWnd = nullptr;
    Clock::time_point lastWindowFind = Clock::now() - std::chrono::seconds(10);
    Clock::time_point lastAttach = Clock::now() - std::chrono::seconds(10);
    bool menuOpen = true;
    bool menuKeyWasDown = false;
    // LITHIUM_DEBUG=1 appends one frame-stats line per second to %TEMP%\lithium_debug.txt
    const bool debugLog = GetEnvironmentVariableW(L"LITHIUM_DEBUG", nullptr, 0) > 0;
    Clock::time_point lastDebug = Clock::now();
    int frames = 0;

    while (overlay.PumpMessages()) {
        const auto now = Clock::now();

        if (loading.valid() && loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            li::LoadResult result = loading.get();
            offsets = result.set;
            offsetStatus = result.status;
            runner.reset();  // features hold the old offsets; rebuild them against the new set
        }

        if (proc && !proc->IsAlive()) {
            runner.reset();
            proc.reset();
            gameWnd = nullptr;
        }
        if (!proc && now - lastAttach > std::chrono::seconds(1)) {
            lastAttach = now;
            if (auto p = li::Process::Attach(L"cs2.exe")) proc = std::make_unique<li::Process>(std::move(*p));
        }
        if (proc && offsets && !runner) runner = std::make_unique<li::FeatureRunner>(*proc, offsets, store, binds, hub);

        const bool menuKeyDown = cfg.menuKey > 0 && (GetAsyncKeyState(cfg.menuKey) & 0x8000) != 0;
        if (menuKeyDown && !menuKeyWasDown) {
            menuOpen = !menuOpen;
            if (!menuOpen && dirty) {  // closing the menu persists changes
                li::SaveSettings(cfg, configPath);
                dirty = false;
            }
        }
        menuKeyWasDown = menuKeyDown;
        if (GetAsyncKeyState(VK_END) & 0x8000) PostQuitMessage(0);

        // Profile hotkeys: only while the game is in front or the menu is open, never while typing in a menu field.
        {
            bool gameFront = false;
            if (proc) {
                DWORD fgPid = 0;
                if (HWND fg = GetForegroundWindow()) GetWindowThreadProcessId(fg, &fgPid);
                gameFront = fgPid == proc->Pid();
            }
            const bool listening = (gameFront || menuOpen) && !ImGui::GetIO().WantTextInput;
            for (const auto& [name, vk] : profiles.Hotkeys()) {
                const bool down = listening && vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
                bool& was = hotkeyWasDown[vk];
                if (down && !was) loadProfile(name);
                was = down;
            }
        }

        // EnumWindows is not free: look for the game window a few times a second, not every frame.
        if (!proc) {
            gameWnd = nullptr;
        } else if (!gameWnd || !IsWindow(gameWnd) || now - lastWindowFind > std::chrono::milliseconds(500)) {
            lastWindowFind = now;
            gameWnd = FindGameWindow(proc->Pid());
        }
        RECT rect{};
        const bool onGame = GameClientRect(gameWnd, rect);
        if (!onGame) rect = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        const bool visible = onGame || menuOpen;
        overlay.Place(rect, visible);
        overlay.SetInteractive(menuOpen && visible, gameWnd);
        if (!visible) {  // nothing to draw: do not spin on a hidden window
            Sleep(16);
            continue;
        }

        // The render thread never reads game memory: it draws whatever the capture thread last published.
        std::shared_ptr<const li::Snapshot> published = runner ? hub.Latest() : nullptr;
        li::Snapshot fallback;
        if (!published) {
            fallback.gate = !proc ? "cs2.exe not running" : (!offsets ? "waiting for offsets" : "waiting for first capture");
            published = std::make_shared<const li::Snapshot>(std::move(fallback));
        }
        const li::Snapshot& snap = *published;
        const li::SpotifyTrack spotify = spotifyPoller.Get();

        li::MenuInfo info;
        info.attached = proc != nullptr;
        info.offsetsLoading = loading.valid();
        info.offsetStatus = offsetStatus;
        info.gate = snap.gate;
        info.boneStatus = snap.boneStatus;
        info.dumpBuild = snap.dumpBuild;
        info.runningBuild = snap.runningBuild;
        if (offsets) {
            info.offsetSource = offsets->source;
            info.dumpBuild = offsets->dumpBuild;
            info.dumpTimestamp = offsets->dumpTimestamp;
            info.missing = offsets->missing;
            info.overridden = offsets->overridden;
        }

        if (menuOpen && now - lastProfileScan > std::chrono::seconds(2)) refreshProfiles();
        info.profiles = profileNames;
        info.profileKeys = profileKeys;
        info.activeProfile = activeProfile;
        info.profileStatus = profileStatus;
        info.activeWeapon = snap.activeWeapon;

        overlay.BeginFrame();
        const SIZE size = overlay.Size();
        const ImVec2 screen(static_cast<float>(size.cx), static_cast<float>(size.cy));
        bool changed = ui.DrawOverlay(snap, cfg, binds, spotify, screen, menuOpen);
        if (menuOpen) changed |= menu.Draw(cfg, info, screen);
        if (changed) {
            store.Set(cfg);
            dirty = true;
            lastChange = now;
        }
        // Autosave: every edit lands in config.json shortly after the last change (loaded again at start-up).
        if (dirty && now - lastChange > std::chrono::milliseconds(600)) dirty = !li::SaveSettings(cfg, configPath);
        overlay.EndFrame();
        ++frames;
        if (debugLog && now - lastDebug >= std::chrono::seconds(1)) {
            wchar_t tmp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmp);
            FILE* f = nullptr;
            if (_wfopen_s(&f, (std::wstring(tmp) + L"lithium_debug.txt").c_str(), L"a") == 0 && f) {
                const ImGuiIO& io = ImGui::GetIO();
                std::fprintf(f, "frames/s=%d display=%.0fx%.0f onGame=%d menuOpen=%d rect=%ld,%ld,%ld,%ld gate=%s\n", frames,
                             io.DisplaySize.x, io.DisplaySize.y, onGame ? 1 : 0, menuOpen ? 1 : 0, rect.left, rect.top,
                             rect.right, rect.bottom, snap.gate.c_str());
                std::fclose(f);
            }
            frames = 0;
            lastDebug = now;
        }

        if (info.refetchRequested && !loading.valid()) {
            offsetStatus = "refetching...";
            loading = std::async(std::launch::async, [dataDir] { return li::LoadOffsets(dataDir); });
        }
        if (info.saveRequested) {
            dirty = !li::SaveSettings(cfg, configPath);
        }
        if (info.loadRequested) {
            li::Settings loaded = cfg;
            if (li::LoadSettings(loaded, configPath)) {
                cfg = loaded;
                store.Set(cfg);
            }
        }
        if (info.resetRequested) {
            cfg = li::Settings{};
            store.Set(cfg);
            dirty = true;
            lastChange = now;
        }
        switch (info.profileAction) {
            case li::MenuInfo::ProfileAction::Load: loadProfile(info.profileName); break;
            case li::MenuInfo::ProfileAction::Save: {
                const std::string clean = li::ProfileStore::SanitizeName(info.profileName);
                if (!clean.empty() && profiles.Save(clean, cfg)) {
                    activeProfile = clean;
                    profileStatus = "saved " + clean;
                } else {
                    profileStatus = "could not save (use letters, digits, space, - _ .)";
                }
                refreshProfiles();
                break;
            }
            case li::MenuInfo::ProfileAction::Delete:
                profileStatus = profiles.Delete(info.profileName) ? "deleted " + info.profileName : "could not delete " + info.profileName;
                if (activeProfile == info.profileName) activeProfile.clear();
                refreshProfiles();
                break;
            default: break;
        }
        if (info.profileHotkeyChanged) {
            profiles.SetHotkey(info.profileHotkeyName, info.profileHotkeyKey);
            refreshProfiles();
        }
        if (info.quitRequested) PostQuitMessage(0);
    }

    // One cleanup path: stop the feature thread (releases held input, restores values) before the handle closes.
    runner.reset();
    proc.reset();
    if (dirty) li::SaveSettings(cfg, configPath);
    timeEndPeriod(1);
    return 0;
}
