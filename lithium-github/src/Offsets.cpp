#include "Offsets.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <initializer_list>
#include <sstream>

#include "Http.hpp"

namespace li {
namespace {

using json = nlohmann::json;

constexpr wchar_t kHost[] = L"raw.githubusercontent.com";
constexpr wchar_t kOffsetsPath[] = L"/maxieiguess/cs-dumper/main/output/offsets.json";
constexpr wchar_t kClientPath[] = L"/maxieiguess/cs-dumper/main/output/client_dll.json";
constexpr wchar_t kInfoPath[] = L"/maxieiguess/cs-dumper/main/output/info.json";

const json* At(const json& root, std::initializer_list<const char*> keys) {
    const json* cur = &root;
    for (const char* key : keys) {
        if (!cur->is_object()) return nullptr;
        auto it = cur->find(key);
        if (it == cur->end()) return nullptr;
        cur = &*it;
    }
    return cur;
}

Field ToField(const json* j) {
    if (!j || !j->is_number_unsigned()) return {};
    const auto value = j->get<uint64_t>();
    if (value > 0x7FFFFFFFull) return {};
    return Field{static_cast<uint32_t>(value)};
}

std::optional<std::string> ReadFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool WriteFile(const std::filesystem::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

void ApplyOverrides(OffsetSet& set, const std::filesystem::path& file) {
    auto text = ReadFile(file);
    if (!text) return;
    const json j = json::parse(*text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return;
    const auto apply = [&](const char* key, Field& target) {
        Field f = ToField(At(j, {key}));
        if (f.Has()) {
            target = f;
            set.overridden.emplace_back(key);
        }
    };
    apply("bone_array", set.boneArray);
    apply("head_bone_index", set.headBoneIndex);
    apply("entity_stride", set.entityStride);

    // Grenade flight constants: floats, accepted only when finite and inside a sanity range.
    const auto applyFloat = [&](const char* key, std::optional<float>& target, float lo, float hi) {
        const json* v = At(j, {key});
        if (!v || !v->is_number()) return;
        const double d = v->get<double>();
        if (!std::isfinite(d) || d < lo || d > hi) return;
        target = static_cast<float>(d);
        set.overridden.emplace_back(key);
    };
    applyFloat("grenade_gravity", set.grenade.gravity, 100.0f, 3000.0f);
    applyFloat("grenade_throw_speed", set.grenade.throwSpeed, 50.0f, 5000.0f);
    applyFloat("grenade_throw_min_fraction", set.grenade.throwMinFraction, 0.0f, 1.0f);
    applyFloat("grenade_pitch_bias_deg", set.grenade.pitchBiasDeg, -45.0f, 45.0f);
}

}  // namespace

std::optional<OffsetSet> ParseDump(std::string_view offsetsJson, std::string_view clientJson,
                                   std::string_view infoJson) {
    const json offs = json::parse(offsetsJson, nullptr, false);
    const json cl = json::parse(clientJson, nullptr, false);
    if (offs.is_discarded() || cl.is_discarded()) return std::nullopt;

    OffsetSet s;
    const json info = json::parse(infoJson, nullptr, false);
    if (!info.is_discarded()) {
        if (const json* b = At(info, {"build_number"}); b && b->is_number_integer()) s.dumpBuild = b->get<int>();
        if (const json* t = At(info, {"timestamp"}); t && t->is_string()) s.dumpTimestamp = t->get<std::string>();
    }

    const auto mod = [&](const char* dll, const char* name) {
        Field f = ToField(At(offs, {dll, name}));
        if (!f.Has()) s.missing.push_back(std::string(dll) + "!" + name);
        return f;
    };
    const auto fld = [&](const char* cls, const char* name) {
        Field f = ToField(At(cl, {"client.dll", "classes", cls, "fields", name}));
        if (!f.Has()) s.missing.push_back(std::string(cls) + "::" + name);
        return f;
    };

    s.entityList = mod("client.dll", "dwEntityList");
    s.localController = mod("client.dll", "dwLocalPlayerController");
    s.localPawn = mod("client.dll", "dwLocalPlayerPawn");
    s.viewMatrix = mod("client.dll", "dwViewMatrix");
    s.viewAngles = mod("client.dll", "dwViewAngles");
    s.plantedC4 = mod("client.dll", "dwPlantedC4");
    s.globalVars = mod("client.dll", "dwGlobalVars");
    s.buildNumber = mod("engine2.dll", "dwBuildNumber");

    s.sceneNode = fld("C_BaseEntity", "m_pGameSceneNode");
    s.health = fld("C_BaseEntity", "m_iHealth");
    s.teamNum = fld("C_BaseEntity", "m_iTeamNum");
    s.flags = fld("C_BaseEntity", "m_fFlags");
    s.absOrigin = fld("CGameSceneNode", "m_vecAbsOrigin");
    s.skelModelState = fld("CSkeletonInstance", "m_modelState");
    s.viewOffset = fld("C_BaseModelEntity", "m_vecViewOffset");
    s.ctrlPawnHandle = fld("CBasePlayerController", "m_hPawn");
    s.ctrlName = fld("CBasePlayerController", "m_iszPlayerName");
    s.ctrlPlayerPawn = fld("CCSPlayerController", "m_hPlayerPawn");
    s.ctrlPawnAlive = fld("CCSPlayerController", "m_bPawnIsAlive");
    s.ctrlActionTracking = fld("CCSPlayerController", "m_pActionTrackingServices");
    s.matchStats = fld("CCSPlayerController_ActionTrackingServices", "m_matchStats");
    s.statDamage = fld("CSPerRoundStats_t", "m_iDamage");
    s.statKills = fld("CSPerRoundStats_t", "m_iKills");
    s.spottedState = fld("C_CSPlayerPawn", "m_entitySpottedState");
    s.spottedMask = fld("EntitySpottedState_t", "m_bSpottedByMask");
    s.observerServices = fld("C_BasePlayerPawn", "m_pObserverServices");
    s.idEntIndex = fld("C_CSPlayerPawn", "m_iIDEntIndex");
    s.shotsFired = fld("C_CSPlayerPawn", "m_iShotsFired");
    s.flashMaxAlpha = fld("C_CSPlayerPawnBase", "m_flFlashMaxAlpha");
    s.obsTarget = fld("CPlayer_ObserverServices", "m_hObserverTarget");
    s.obsMode = fld("CPlayer_ObserverServices", "m_iObserverMode");
    s.cameraServices = fld("C_BasePlayerPawn", "m_pCameraServices");
    s.camPunch = fld("CPlayer_CameraServices", "m_vecCsViewPunchAngle");
    s.desiredFov = fld("CBasePlayerController", "m_iDesiredFOV");
    s.c4Ticking = fld("C_PlantedC4", "m_bBombTicking");
    s.c4Blow = fld("C_PlantedC4", "m_flC4Blow");
    s.c4Site = fld("C_PlantedC4", "m_nBombSite");
    s.c4BeingDefused = fld("C_PlantedC4", "m_bBeingDefused");
    s.c4DefuseCountdown = fld("C_PlantedC4", "m_flDefuseCountDown");
    s.c4Defused = fld("C_PlantedC4", "m_bBombDefused");
    s.identityDesignerName = fld("CEntityIdentity", "m_designerName");
    s.ownerEntity = fld("C_BaseEntity", "m_hOwnerEntity");
    s.weaponServices = fld("C_BasePlayerPawn", "m_pWeaponServices");
    s.activeWeapon = fld("CPlayer_WeaponServices", "m_hActiveWeapon");
    s.throwStrength = fld("C_BaseCSGrenade", "m_flThrowStrength");
    s.pinPulled = fld("C_BaseCSGrenade", "m_bPinPulled");
    s.absVelocity = fld("C_BaseEntity", "m_vecAbsVelocity");
    return s;
}

LoadResult LoadOffsets(const std::filesystem::path& dataDir) {
    std::error_code ec;
    std::filesystem::create_directories(dataDir, ec);

    const auto cacheOffsets = dataDir / "offsets.json";
    const auto cacheClient = dataDir / "client_dll.json";
    const auto cacheInfo = dataDir / "info.json";

    std::optional<OffsetSet> parsed;
    std::string status;

    auto a = HttpsGet(kHost, kOffsetsPath);
    auto b = HttpsGet(kHost, kClientPath);
    auto c = HttpsGet(kHost, kInfoPath);
    if (a && b && c) {
        parsed = ParseDump(*a, *b, *c);
        if (parsed) {
            parsed->source = "github";
            WriteFile(cacheOffsets, *a);
            WriteFile(cacheClient, *b);
            WriteFile(cacheInfo, *c);
            status = "fetched latest dump from GitHub";
        } else {
            status = "GitHub dump failed to parse";
        }
    } else {
        status = "GitHub fetch failed";
    }

    if (!parsed) {
        auto ca = ReadFile(cacheOffsets);
        auto cb = ReadFile(cacheClient);
        auto cc = ReadFile(cacheInfo);
        if (ca && cb && cc) {
            parsed = ParseDump(*ca, *cb, *cc);
            if (parsed) {
                parsed->source = "cache";
                status += "; using cached dump";
            }
        }
    }

    if (!parsed) {
        OffsetSet empty;
        empty.source = "none";
        return {std::make_shared<const OffsetSet>(std::move(empty)), status + "; no offsets available"};
    }

    ApplyOverrides(*parsed, dataDir / "overrides.json");
    return {std::make_shared<const OffsetSet>(std::move(*parsed)), status};
}

}  // namespace li
