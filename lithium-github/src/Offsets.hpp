#pragma once
// Every build-dependent value lives here. "Unset" (nullopt) is distinct from a real 0.
//
// Provenance:
//  - Module RVAs (client.dll / engine2.dll): RVA from module base, from a2x/cs2-dumper offsets.json.
//  - Class fields: field offset inside the object, from a2x/cs2-dumper client_dll.json.
//  - Overrides: optional values the dump does not provide, read from overrides.json (user supplied).
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace li {

struct Field {
    std::optional<uint32_t> v;
    bool Has() const { return v.has_value(); }
    uint32_t Get() const { return *v; }
};

// Grenade flight constants. The dump has no values for these, so every one is optional and comes only from
// overrides.json (user supplied floats). Unset means unknown, never 0.
struct GrenadePhysics {
    std::optional<float> gravity;           // units / s^2 downward; when unset the overlay calibrates it from observed flights
    std::optional<float> throwSpeed;        // launch speed at throw strength 1, units / s; the held-grenade preview needs it
    std::optional<float> throwMinFraction;  // fraction of throwSpeed at strength 0; unset = speed does not scale with strength
    std::optional<float> pitchBiasDeg;      // added to the view pitch at launch (positive throws lower); unset = none applied
};

struct OffsetSet {
    std::string source;  // "github", "cache" or "none"
    int dumpBuild = -1;  // info.json build_number
    std::string dumpTimestamp;

    // client.dll RVAs
    Field entityList, localController, localPawn, viewMatrix, viewAngles, plantedC4, globalVars;
    // engine2.dll RVA (int32 build number)
    Field buildNumber;

    // C_BaseEntity
    Field sceneNode, health, teamNum, flags;
    // CGameSceneNode
    Field absOrigin;
    // CSkeletonInstance
    Field skelModelState;
    // C_BaseModelEntity
    Field viewOffset;
    // CBasePlayerController / CCSPlayerController
    Field ctrlPawnHandle, ctrlPlayerPawn, ctrlName, ctrlPawnAlive, ctrlActionTracking;
    // CCSPlayerController_ActionTrackingServices / CSPerRoundStats_t
    Field matchStats, statDamage, statKills;
    // C_BasePlayerPawn / C_CSPlayerPawn / C_CSPlayerPawnBase
    Field spottedState, spottedMask;  // C_CSPlayerPawn::m_entitySpottedState, EntitySpottedState_t::m_bSpottedByMask
    Field observerServices, idEntIndex, shotsFired, flashMaxAlpha;
    // CPlayer_ObserverServices
    Field obsTarget, obsMode;
    // C_BasePlayerPawn::m_pCameraServices and CPlayer_CameraServices::m_vecCsViewPunchAngle
    Field cameraServices, camPunch;
    // CBasePlayerController::m_iDesiredFOV
    Field desiredFov;
    // C_PlantedC4
    Field c4Ticking, c4Blow, c4Site, c4BeingDefused, c4DefuseCountdown, c4Defused;
    // CEntityIdentity (one entity list entry): pointer to the designer name string, e.g. "weapon_ak47"
    Field identityDesignerName;
    // C_BaseEntity::m_hOwnerEntity: handle of the carrier, 0xFFFFFFFF while a weapon lies on the ground
    Field ownerEntity;
    // C_BasePlayerPawn::m_pWeaponServices and CPlayer_WeaponServices::m_hActiveWeapon
    Field weaponServices, activeWeapon;
    // C_BaseCSGrenade
    Field throwStrength, pinPulled;
    // C_BaseEntity::m_vecAbsVelocity (local pawn only: the triggerbot's auto stop)
    Field absVelocity;

    GrenadePhysics grenade;

    // Optional manual values from overrides.json; when unset the game reader calibrates the bone array,
    // the head bone and the entity stride from live memory.
    Field boneArray;      // offset of the bone array pointer inside CModelState
    Field headBoneIndex;  // bone index of the head
    Field entityStride;   // size of one entity identity entry

    std::vector<std::string> missing;     // dump keys that were not found
    std::vector<std::string> overridden;  // keys taken from overrides.json
};

struct LoadResult {
    std::shared_ptr<const OffsetSet> set;
    std::string status;
};

// Pure: parses the three dump files. nullopt on malformed offsets/client JSON.
std::optional<OffsetSet> ParseDump(std::string_view offsetsJson, std::string_view clientJson,
                                   std::string_view infoJson);

// Fetches the latest dump from GitHub, falls back to the cache in dataDir, applies overrides.json.
LoadResult LoadOffsets(const std::filesystem::path& dataDir);

}  // namespace li
