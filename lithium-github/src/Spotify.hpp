#pragma once
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace li {

struct CoverImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

struct SpotifyTrack {
    bool running = false;
    bool playing = false;
    std::string artist;
    std::string title;
    float positionSec = -1.0f;  // playback position at `sampledAt`; negative = not provided by the source
    float durationSec = -1.0f;
    uint64_t coverId = 0;       // changes whenever `cover` changes
    std::shared_ptr<const CoverImage> cover;
    bool fromMediaSession = false;
    std::chrono::steady_clock::time_point sampledAt{};
};

// Pure: splits a Spotify window title. "Artist - Title" means playing; the bare product names mean idle.
SpotifyTrack ParseSpotifyTitle(const std::string& windowTitle);

// Fallback source: finds the Spotify desktop window (spotify.exe) and parses its title. Only call off the UI thread.
SpotifyTrack PollSpotifyWindow();

// Polls on its own thread so nothing here can stall rendering. Primary source: the Windows media session
// (title, artist, cover art, position, duration). If that is unavailable it falls back to the window title.
class SpotifyPoller {
public:
    SpotifyPoller();
    ~SpotifyPoller();
    SpotifyPoller(const SpotifyPoller&) = delete;
    SpotifyPoller& operator=(const SpotifyPoller&) = delete;
    SpotifyTrack Get() const;

private:
    void Loop(std::stop_token stop);
    mutable std::mutex m_;
    SpotifyTrack track_;
    std::jthread thread_;
};

}  // namespace li
