#include "Binds.hpp"

namespace li {
namespace {

bool KeyDown(int vk) { return vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

const KeyBind& BindFor(const Settings& s, BindId id) {
    switch (id) {
        case BindId::Esp: return s.esp.bind;
        case BindId::Bomb: return s.bomb.bind;
        case BindId::Aim: return s.aim.bind;
        case BindId::Rcs: return s.rcs.bind;
        case BindId::Trigger: return s.trigger.bind;
        case BindId::Bhop: return s.bhop.bind;
        case BindId::Hit: return s.hit.bind;
        case BindId::NoFlash: return s.noFlash.bind;
        case BindId::Spectators: return s.spectators.bind;
        case BindId::Fov: return s.fov.bind;
        case BindId::Rage: return s.rage.bind;
        case BindId::Weapons: return s.weapons.bind;
        case BindId::Arrows: return s.arrows.bind;
        case BindId::Trajectory: return s.trajectory.bind;
        case BindId::Count: break;
    }
    return s.esp.bind;
}

}  // namespace

void BindEngine::Poll(const Settings& s, bool foreground) {
    uint32_t mask = 0;
    for (size_t i = 0; i < kCount; ++i) {
        const KeyBind& kb = BindFor(s, static_cast<BindId>(i));
        State& st = state_[i];
        bool active = false;
        switch (kb.mode) {
            case BindMode::Always:
                active = true;
                break;
            case BindMode::Hold:
                active = KeyDown(kb.key);
                break;
            case BindMode::Toggle: {
                const bool down = KeyDown(kb.key);
                if (foreground && down && !st.prev) st.toggled = !st.toggled;
                st.prev = down;
                active = st.toggled;
                break;
            }
        }
        if (active) mask |= (1u << i);
    }
    mask_.store(mask, std::memory_order_relaxed);
}

}  // namespace li
