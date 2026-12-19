#pragma once
#include <array>
#include <atomic>
#include <cstdint>

#include "Settings.hpp"

namespace li {

enum class BindId : int { Esp, Bomb, Aim, Rcs, Trigger, Bhop, Hit, NoFlash, Spectators, Fov, Rage, Weapons, Arrows, Trajectory, Count };

// Resolves every feature's key bind (always / hold / toggle) into one active bit.
// Poll() has a single writer (the feature thread); Active() may be read from any thread.
class BindEngine {
public:
    // `foreground` must be true only while the game window has focus, so toggles never flip while typing elsewhere.
    void Poll(const Settings& s, bool foreground);
    bool Active(BindId id) const {
        return ((mask_.load(std::memory_order_relaxed) >> static_cast<int>(id)) & 1u) != 0;
    }

private:
    struct State {
        bool prev = false;
        bool toggled = false;
    };
    static constexpr size_t kCount = static_cast<size_t>(BindId::Count);
    std::array<State, kCount> state_{};
    std::atomic<uint32_t> mask_{0};
};

}  // namespace li
