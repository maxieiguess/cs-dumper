#include "Spotify.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <unknwn.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#include <stb_image.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>

namespace li {
namespace {

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

bool IsSpotifyProcess(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t path[MAX_PATH * 2]{};
    DWORD len = static_cast<DWORD>(std::size(path));
    const bool ok = QueryFullProcessImageNameW(h, 0, path, &len) != 0;
    CloseHandle(h);
    if (!ok) return false;
    std::wstring name = std::filesystem::path(path).filename().wstring();
    std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return name == L"spotify.exe";
}

struct EnumState {
    SpotifyTrack track;
    bool found = false;
};

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lparam) {
    auto* state = reinterpret_cast<EnumState*>(lparam);
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
    if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!IsSpotifyProcess(pid)) return TRUE;  // check the owner first: never ask a foreign window for text before this
    // WM_GETTEXT with a timeout: a hung Spotify window can no longer block the caller.
    wchar_t buf[512]{};
    DWORD_PTR got = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXT, static_cast<WPARAM>(std::size(buf) - 1), reinterpret_cast<LPARAM>(buf),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 150, &got) ||
        got == 0)
        return TRUE;
    SpotifyTrack t = ParseSpotifyTitle(Narrow(std::wstring(buf, static_cast<size_t>(got))));
    if (!state->found || t.playing) {
        state->track = t;
        state->found = true;
    }
    return TRUE;
}

std::shared_ptr<const CoverImage> DecodeCover(const std::vector<uint8_t>& bytes) {
    int w = 0, h = 0, comp = 0;
    unsigned char* px = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return nullptr;
    }
    auto img = std::make_shared<CoverImage>();
    img->width = w;
    img->height = h;
    img->rgba.assign(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    stbi_image_free(px);
    return img;
}

std::vector<uint8_t> ReadThumbnail(const winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionMediaProperties& props) {
    using namespace winrt::Windows::Storage::Streams;
    std::vector<uint8_t> out;
    const auto ref = props.Thumbnail();
    if (!ref) return out;
    const IRandomAccessStreamWithContentType stream = ref.OpenReadAsync().get();
    const uint64_t size = stream.Size();
    if (size == 0 || size > 8ull * 1024 * 1024) return out;
    DataReader reader(stream.GetInputStreamAt(0));
    reader.LoadAsync(static_cast<uint32_t>(size)).get();
    out.resize(static_cast<size_t>(size));
    reader.ReadBytes(winrt::array_view<uint8_t>(out));
    return out;
}

}  // namespace

SpotifyTrack ParseSpotifyTitle(const std::string& title) {
    SpotifyTrack t;
    t.running = true;
    if (title.empty() || title == "Spotify" || title == "Spotify Free" || title == "Spotify Premium") return t;
    const size_t sep = title.find(" - ");
    if (sep == std::string::npos) return t;
    t.playing = true;
    t.artist = title.substr(0, sep);
    t.title = title.substr(sep + 3);
    return t;
}

SpotifyTrack PollSpotifyWindow() {
    EnumState state;
    EnumWindows(EnumProc, reinterpret_cast<LPARAM>(&state));
    return state.found ? state.track : SpotifyTrack{};
}

SpotifyPoller::SpotifyPoller() {
    thread_ = std::jthread([this](std::stop_token st) { Loop(st); });
}

SpotifyPoller::~SpotifyPoller() {
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
}

SpotifyTrack SpotifyPoller::Get() const {
    std::lock_guard lock(m_);
    return track_;
}

void SpotifyPoller::Loop(std::stop_token stop) {
    using namespace winrt::Windows::Media::Control;
    using Clock = std::chrono::steady_clock;

    bool sessionsOk = false;
    GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        sessionsOk = static_cast<bool>(manager);
    } catch (...) {
        sessionsOk = false;
    }

    std::string coverKey;
    int coverTries = 0;
    Clock::time_point lastCoverTry{};
    uint64_t coverId = 0;
    std::shared_ptr<const CoverImage> cover;

    while (!stop.stop_requested()) {
        SpotifyTrack next;
        bool have = false;
        if (sessionsOk) {
            try {
                for (const auto& session : manager.GetSessions()) {
                    std::wstring id(session.SourceAppUserModelId());
                    std::transform(id.begin(), id.end(), id.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
                    if (id.find(L"spotify") == std::wstring::npos) continue;
                    const auto props = session.TryGetMediaPropertiesAsync().get();
                    next.running = true;
                    next.fromMediaSession = true;
                    next.title = Narrow(std::wstring(props.Title()));
                    next.artist = Narrow(std::wstring(props.Artist()));
                    next.playing = !next.title.empty() &&
                                   session.GetPlaybackInfo().PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    const auto tl = session.GetTimelineProperties();
                    const double dur = std::chrono::duration<double>(tl.EndTime() - tl.StartTime()).count();
                    double pos = std::chrono::duration<double>(tl.Position() - tl.StartTime()).count();
                    if (dur > 1.0) {
                        if (next.playing) {  // the session reports the position at its last update; bring it up to now
                            const double since = std::chrono::duration<double>(winrt::clock::now() - tl.LastUpdatedTime()).count();
                            if (since > 0 && since < dur) pos += since;
                        }
                        next.durationSec = static_cast<float>(dur);
                        next.positionSec = static_cast<float>(std::clamp(pos, 0.0, dur));
                        next.sampledAt = Clock::now();
                    }
                    const std::string key = next.artist + "\n" + next.title;
                    // The thumbnail is often not ready at the moment the track changes, so keep retrying about once a
                    // second (up to 12 times) until a cover decodes.
                    const bool newTrack = key != coverKey;
                    if (newTrack) {
                        coverKey = key;
                        cover.reset();
                        coverTries = 0;
                        ++coverId;
                    }
                    if (!cover && coverTries < 12 && (newTrack || Clock::now() - lastCoverTry >= std::chrono::seconds(1))) {
                        ++coverTries;
                        lastCoverTry = Clock::now();
                        try {
                            const auto bytes = ReadThumbnail(props);
                            if (!bytes.empty()) cover = DecodeCover(bytes);
                        } catch (...) {
                        }
                        if (cover) ++coverId;
                    }
                    next.cover = cover;
                    next.coverId = coverId;
                    have = true;
                    break;
                }
            } catch (...) {
                have = false;
            }
        }
        if (!have) next = PollSpotifyWindow();
        {
            std::lock_guard lock(m_);
            track_ = std::move(next);
        }
        for (int i = 0; i < 5 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

}  // namespace li
