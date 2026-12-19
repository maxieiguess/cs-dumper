#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Math.hpp"
#include "Offsets.hpp"
#include "Process.hpp"
#include "World.hpp"

namespace li {

struct PlayerInfo {
    int index = 0;  // controller slot 1..64
    uintptr_t pawn = 0;
    int health = 0;
    int team = 0;
    Vec3 origin{};
    Vec3 eye{};                // origin + m_vecViewOffset
    uint64_t spottedMask = 0;  // bit (spotter slot) set when that player is spotted; 0 when unreadable
    bool visible = false;      // spotted by the local player
    bool hasBomb = false;      // carrying the C4 (only filled when the bomb carrier was requested)
    std::optional<std::array<Vec3, 28>> skeleton;  // joints by bone index 0..27, only when the bone layout checks out
    std::optional<Vec3> head;  // only when bone_array and head_bone_index are set and plausible
    std::string name;
};

struct BombInfo {
    Vec3 position{};
    int site = -1;
    bool defusing = false;
    float timeLeft = NAN;    // NaN until the game-time field has been calibrated
    float defuseLeft = NAN;
};

struct SpectatorInfo {
    std::string name;
    int mode = 0;
};

// A weapon entity lying on the ground (owner handle empty).
struct WorldWeapon {
    uintptr_t entity = 0;
    std::string name;  // designer name without the "weapon_" prefix
    Vec3 origin{};
};

// A thrown grenade in flight or at rest.
struct WorldProjectile {
    uintptr_t entity = 0;
    std::string name;  // designer name without the "_projectile" suffix
    Vec3 origin{};
};

// The grenade the local player is holding.
struct HeldGrenade {
    std::string name;
    std::optional<float> throwStrength;  // unset when the field is missing from the dump or unreadable
    std::optional<bool> pinPulled;
};

// Which world data a capture should read; each flag costs memory reads, so only ask for what is drawn.
struct WorldWant {
    bool weapons = false;
    bool projectiles = false;
    bool heldGrenade = false;
    bool bombCarrier = false;   // which player holds the C4
    bool activeWeapon = false;  // designer name of the local player's active weapon
    bool any() const { return weapons || projectiles || heldGrenade || bombCarrier || activeWeapon; }
};

struct Snapshot {
    std::string gate;  // non-empty: nothing below is trustworthy, features must stay off
    int dumpBuild = -1;
    int runningBuild = -1;

    Matrix4 viewMatrix{};
    Angles viewAngles{};
    uintptr_t viewAnglesAddress = 0;  // absolute address, write target for the aimbot
    bool localAlive = false;
    uintptr_t localPawn = 0;
    uintptr_t localController = 0;
    int localTeam = 0;
    Vec3 localEye{};
    Vec3 localOrigin{};
    double captureSec = 0.0;  // steady-clock seconds when this capture finished reading the world
    uint32_t localFlags = 0;
    std::optional<int> shotsFired;
    std::optional<Angles> punch;
    uintptr_t crosshairPawn = 0;
    std::optional<int> damageDealt;
    std::optional<int> kills;

    std::string boneStatus;  // "override", "calibrating" or "calibrated"
    std::vector<PlayerInfo> players;  // everyone except the local player
    std::vector<SpectatorInfo> spectators;
    std::optional<BombInfo> bomb;

    std::vector<WorldWeapon> weapons;
    std::vector<WorldProjectile> projectiles;
    std::optional<HeldGrenade> heldGrenade;
    uintptr_t bombCarrierPawn = 0;
    std::string activeWeapon;  // e.g. "weapon_ak47"; empty when not requested or unreadable
    std::optional<Vec3> localVelocity;
    std::string worldStatus;  // non-empty: a requested world feature cannot run, and why
    GrenadePhysics grenade;   // copy of the override constants, so the overlay needs no access to the offsets
};

// Latest published snapshot, shared between the capture thread (writer) and the render thread (reader).
class SnapshotHub {
public:
    void Publish(Snapshot snap) {
        auto p = std::make_shared<const Snapshot>(std::move(snap));
        std::lock_guard lock(m_);
        latest_ = std::move(p);
    }
    std::shared_ptr<const Snapshot> Latest() const {
        std::lock_guard lock(m_);
        return latest_;
    }
    void Clear() {
        std::lock_guard lock(m_);
        latest_.reset();
    }

private:
    mutable std::mutex m_;
    std::shared_ptr<const Snapshot> latest_;
};

class GameReader {
public:
    GameReader(const Process& process, std::shared_ptr<const OffsetSet> offsets)
        : proc_(process), o_(std::move(offsets)) {}

    Snapshot Capture(bool allowBuildMismatch, WorldWant want = {});
    const char* BoneStatus() const;

private:
    struct NameInfo {
        WorldKind kind = WorldKind::None;
        std::string name;  // display name
        std::string designer;
    };
    struct WorldEntity {
        uint32_t index = 0;
        uintptr_t entry = 0;   // address of the entity list entry; its first pointer is the entity
        uintptr_t entity = 0;
        WorldKind kind = WorldKind::None;
        std::string name;
    };

    std::optional<uintptr_t> ResolveEntry(uint32_t index) const;
    const NameInfo* ClassifyName(uintptr_t namePtr);
    void ScanWorld();
    void ReadWorld(Snapshot& s, const WorldWant& want);
    std::optional<Vec3> ReadOrigin(uintptr_t entity) const;

    struct TimeCal {
        std::array<float, 32> prev{};
        std::chrono::steady_clock::time_point at{};
        std::array<int, 32> hits{};
        bool valid = false;
    };

    bool EnsureModules(std::string& gate);
    bool CoreComplete(std::string& why) const;
    bool CalibrateStride(std::string& gate);
    std::optional<uintptr_t> RPtr(uintptr_t address) const;
    std::optional<uintptr_t> ResolveIndex(uint32_t index, uint32_t stride) const;
    std::optional<uintptr_t> ResolveHandle(uint32_t handle) const;
    std::string ReadName(uintptr_t address) const;
    std::optional<PlayerInfo> ReadPlayer(int index, uintptr_t controller);
    std::optional<std::array<Vec3, 28>> ReadSkeleton(uintptr_t sceneNode, Vec3 origin);
    std::optional<Vec3> ReadHead(uintptr_t sceneNode, Vec3 origin, Vec3 eye);
    void CalibrateBones(uintptr_t sceneNode, Vec3 origin, Vec3 eye);
    std::optional<BombInfo> ReadBomb();
    std::optional<float> CurrentGameTime(float blowTime);

    const Process& proc_;
    std::shared_ptr<const OffsetSet> o_;
    std::optional<ModuleInfo> client_;
    std::optional<ModuleInfo> engine_;
    std::optional<uint32_t> stride_;
    std::optional<uintptr_t> timeAddress_;
    std::array<TimeCal, 2> timeCal_{};

    struct BoneCal {
        uint32_t arrayOffset = 0;
        uint32_t headIndex = 0;
        bool operator==(const BoneCal&) const = default;
    };
    std::optional<BoneCal> boneCal_;
    BoneCal boneCandidate_{};
    int boneCandidateHits_ = 0;
    bool skeletonOk_ = false;  // last skeleton read passed the layout checks

    std::vector<WorldEntity> world_;  // candidate world entities from the last scan; revalidated on every capture
    std::chrono::steady_clock::time_point lastScan_{};
    std::unordered_map<uintptr_t, NameInfo> nameCache_;  // designer-name string pointer -> classification
    std::vector<uint8_t> chunkBuf_;
};

}  // namespace li
