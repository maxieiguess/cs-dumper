#pragma once
#include <optional>

#include "Game.hpp"

namespace li {

// Where rage aim points on a player. hitbox: 0 head, 1 chest, 2 pelvis. A head without a readable bone gives no point
// (no aim rather than a guess). Chest and pelvis come from the skeleton table (bone 4 and bone 0, as listed in
// GameReader::ReadSkeleton); without a validated skeleton they fall back to a fraction of the eye height above the origin.
// baimBelowHp > 0 switches a head aim to the chest once the target's health is at or under that value.
inline std::optional<Vec3> RageAimPoint(const PlayerInfo& p, int hitbox, int baimBelowHp, float bodyHeight) {
    int box = hitbox;
    if (box == 0 && baimBelowHp > 0 && p.health <= baimBelowHp) box = 1;
    if (box == 0) return p.head;
    if (p.skeleton) return (*p.skeleton)[box == 1 ? 4 : 0];
    return p.origin + (p.eye - p.origin) * bodyHeight;
}

}  // namespace li
