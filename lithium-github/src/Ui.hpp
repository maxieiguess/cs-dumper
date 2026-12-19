#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <d3d11.h>
#include <imgui.h>
#include <wrl/client.h>

#include "Binds.hpp"
#include "Game.hpp"
#include "Settings.hpp"
#include "Spotify.hpp"
#include "World.hpp"

namespace li {

// HUD drawing (esp, bomb, spectators, Spotify card, watermark). The menu lives in Menu.cpp (zgui).
class Ui {
public:
    void Setup(ID3D11Device* device) { device_ = device; }
    // Returns true when a draggable widget moved.
    bool DrawOverlay(const Snapshot& snap, Settings& cfg, const BindEngine& binds, const SpotifyTrack& spotify,
                     ImVec2 screen, bool menuOpen);

private:
    void UpdateCover(const SpotifyTrack& spotify);

    ID3D11Device* device_ = nullptr;
    float spotifyAnim_ = 0.0f;
    float spectatorAnim_ = 0.0f;
    float bombAnim_ = 0.0f;
    uint64_t coverId_ = ~0ull;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> coverSrv_;
    float coverFade_ = 0.0f;
    float bars_[48]{};
    struct PlayerAnim {
        Vec3 origin{};
        Vec3 eye{};
        Vec3 head{};
        float health = 0.0f;
        uint64_t seen = 0;
        bool init = false;
    };
    std::unordered_map<uintptr_t, PlayerAnim> players_;
    uint64_t frame_ = 0;

    // World features. Positions of each thrown grenade are kept as timestamped samples (one per new game position) so
    // the flight can be fitted; the fit also yields the gravity when none was supplied.
    struct FlightTrack {
        std::vector<TrackSample> samples;
        std::string name;
        double lastVote = 0.0;
        uint64_t seen = 0;
    };
    void DrawWeapons(const Snapshot& snap, const Settings& cfg, ImVec2 screen);
    void DrawArrows(const Snapshot& snap, const Settings& cfg, ImVec2 screen);
    void DrawTrajectory(const Snapshot& snap, const Settings& cfg, ImVec2 screen, std::vector<std::string>& notices);
    void UpdateFlights(const Snapshot& snap, const Settings& cfg);
    std::optional<float> EffectiveGravity(const Snapshot& snap) const;

    std::unordered_map<uintptr_t, FlightTrack> flights_;
    std::vector<double> gravityVotes_;
    std::optional<double> calibratedGravity_;
    double lastCaptureSec_ = 0.0;
    float progressSec_ = 0.0f;  // locally advanced playback position, eased towards the polled one
    uint64_t progressTrack_ = ~0ull;
};

}  // namespace li
