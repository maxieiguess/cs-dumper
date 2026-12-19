#include "Game.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace li {
namespace {

// Entity list layout. CalibrateStride checks it against the running game by resolving the local controller's
// pawn handle and comparing it with dwLocalPlayerPawn.
constexpr uintptr_t kChunkTableOffset = 0x10;    // entity system -> chunk pointer table
constexpr uint32_t kHandleIndexMask = 0x7FFF;    // entity handle -> entity index
constexpr uint32_t kChunkShift = 9;              // 512 entities per chunk
constexpr uint32_t kChunkMask = 0x1FF;
constexpr std::array<uint32_t, 2> kStrideCandidates{0x70, 0x78};  // accepted only if one resolves the local pawn

// World entity scan. Assumption (not from the dump): networked weapons and projectiles stay below entity index
// 512 * kWorldChunks. Raise it if a map ever shows missing items.
constexpr uint32_t kWorldChunks = 4;
constexpr size_t kMaxWorldEntities = 256;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;  // CEntityHandle with no entity
constexpr auto kScanInterval = std::chrono::milliseconds(50);
constexpr size_t kNameCacheLimit = 1024;

constexpr int kMaxPlayers = 64;
constexpr float kMaxCoord = 32768.0f;
constexpr size_t kBoneStride = 32;  // position vec3 first, 32 bytes per bone; checked for plausibility

bool PlausibleOrigin(Vec3 v) {
    return IsFinite(v) && std::fabs(v.x) < kMaxCoord && std::fabs(v.y) < kMaxCoord && std::fabs(v.z) < kMaxCoord;
}

}  // namespace

bool GameReader::EnsureModules(std::string& gate) {
    if (!client_) client_ = proc_.FindModule(L"client.dll");
    if (!engine_) engine_ = proc_.FindModule(L"engine2.dll");
    if (!client_ || !engine_) {
        gate = "waiting for client.dll / engine2.dll";
        return false;
    }
    return true;
}

bool GameReader::CoreComplete(std::string& why) const {
    const OffsetSet& o = *o_;
    const std::pair<const Field*, const char*> required[] = {
        {&o.entityList, "dwEntityList"},         {&o.localController, "dwLocalPlayerController"},
        {&o.localPawn, "dwLocalPlayerPawn"},     {&o.viewMatrix, "dwViewMatrix"},
        {&o.viewAngles, "dwViewAngles"},         {&o.buildNumber, "dwBuildNumber"},
        {&o.sceneNode, "m_pGameSceneNode"},      {&o.health, "m_iHealth"},
        {&o.teamNum, "m_iTeamNum"},              {&o.absOrigin, "m_vecAbsOrigin"},
        {&o.viewOffset, "m_vecViewOffset"},      {&o.ctrlPlayerPawn, "m_hPlayerPawn"},
        {&o.ctrlPawnAlive, "m_bPawnIsAlive"},
    };
    for (const auto& [field, name] : required) {
        if (!field->Has()) {
            why = name;
            return false;
        }
    }
    return true;
}

std::optional<uintptr_t> GameReader::RPtr(uintptr_t address) const {
    auto p = proc_.Read<uintptr_t>(address);
    if (!p || !IsUserPointer(*p)) return std::nullopt;
    return *p;
}

std::optional<uintptr_t> GameReader::ResolveIndex(uint32_t index, uint32_t stride) const {
    if (index == 0 || index > kHandleIndexMask) return std::nullopt;
    auto list = RPtr(client_->base + o_->entityList.Get());
    if (!list) return std::nullopt;
    auto chunk = RPtr(*list + kChunkTableOffset + 8ull * (index >> kChunkShift));
    if (!chunk) return std::nullopt;
    return RPtr(*chunk + static_cast<uintptr_t>(stride) * (index & kChunkMask));
}

std::optional<uintptr_t> GameReader::ResolveHandle(uint32_t handle) const {
    if (!stride_ || handle == 0 || handle == 0xFFFFFFFFu) return std::nullopt;
    return ResolveIndex(handle & kHandleIndexMask, *stride_);
}

bool GameReader::CalibrateStride(std::string& gate) {
    if (stride_) return true;
    auto controller = RPtr(client_->base + o_->localController.Get());
    auto pawn = RPtr(client_->base + o_->localPawn.Get());
    if (!controller || !pawn) {
        gate = "waiting for a match (local player not spawned)";
        return false;
    }
    auto handle = proc_.Read<uint32_t>(*controller + o_->ctrlPlayerPawn.Get());
    if (!handle || *handle == 0 || *handle == 0xFFFFFFFFu) {
        gate = "waiting for a match (local pawn handle empty)";
        return false;
    }
    std::vector<uint32_t> candidates;
    if (o_->entityStride.Has()) candidates.push_back(o_->entityStride.Get());
    else candidates.assign(kStrideCandidates.begin(), kStrideCandidates.end());

    for (uint32_t stride : candidates) {
        auto resolved = ResolveIndex(*handle & kHandleIndexMask, stride);
        if (resolved && *resolved == *pawn) {
            stride_ = stride;
            return true;
        }
    }
    gate = "entity list layout could not be resolved for this build";
    return false;
}

std::string GameReader::ReadName(uintptr_t address) const {
    char buf[64]{};
    if (!proc_.ReadRaw(address, buf, sizeof(buf) - 1)) return {};
    const size_t len = strnlen(buf, sizeof(buf) - 1);
    for (size_t i = 0; i < len; ++i) {
        if (static_cast<unsigned char>(buf[i]) < 0x20) return {};
    }
    return std::string(buf, len);
}

const char* GameReader::BoneStatus() const {
    if (o_->boneArray.Has() && o_->headBoneIndex.Has()) return "override";
    return boneCal_ ? "calibrated" : "calibrating";
}

// Finds the bone array inside CModelState from live memory instead of trusting a number.
// Accepted when a pointer inside the model state leads to an array (32 bytes per bone, position first)
// whose root bone sits on the pawn origin, whose first 40 bones stay near it, and whose closest bone
// to the eye position is stable over several frames.
void GameReader::CalibrateBones(uintptr_t sceneNode, Vec3 origin, Vec3 eye) {
    const OffsetSet& o = *o_;
    if (!o.skelModelState.Has()) return;
    // Only bones 0..26 are checked. A live log showed bone 27 (and the entries after it) sitting ~1000 units from the
    // player while 0..26 stayed within ~70 units, so including it rejected the right array every time.
    constexpr int kBones = 27;
    const uintptr_t modelState = sceneNode + o.skelModelState.Get();
    for (uint32_t off = 0; off < 0x200; off += 8) {
        auto bones = RPtr(modelState + off);
        if (!bones) continue;
        std::array<std::array<float, 8>, kBones> raw{};  // 32 bytes per bone
        if (!proc_.ReadRaw(*bones, raw.data(), sizeof(raw))) continue;
        auto pos = [&](int i) { return Vec3{raw[i][0], raw[i][1], raw[i][2]}; };
        if (!IsFinite(pos(0)) || Distance(pos(0), origin) > 6.0f) continue;
        bool ok = true;
        int best = -1;
        float bestDist = 1e9f;
        for (int i = 0; i < kBones && ok; ++i) {
            const Vec3 p = pos(i);
            if (!IsFinite(p) || Distance(p, origin) > 120.0f) ok = false;
            else if (i > 0) {
                const float d = Distance(p, eye);
                if (d < bestDist) {
                    bestDist = d;
                    best = i;
                }
            }
        }
        if (!ok || best < 0 || bestDist > 8.0f) continue;
        // The skeleton overlay already treats bone 6 as the head. When that bone is also close to the eye, use it
        // instead of whichever neighbour happens to be a hair closer in this pose (that picked a bone beside the head).
        if (Distance(pos(6), eye) <= 8.0f) best = 6;
        const BoneCal cand{off, static_cast<uint32_t>(best)};
        if (cand == boneCandidate_) ++boneCandidateHits_;
        else {
            boneCandidate_ = cand;
            boneCandidateHits_ = 1;
        }
        if (boneCandidateHits_ >= 6) boneCal_ = cand;
        return;
    }
}

std::optional<Vec3> GameReader::ReadHead(uintptr_t sceneNode, Vec3 origin, Vec3 eye) {
    const OffsetSet& o = *o_;
    if (!o.skelModelState.Has()) return std::nullopt;
    uint32_t arrayOffset = 0;
    uint32_t headIndex = 0;
    if (o.boneArray.Has() && o.headBoneIndex.Has()) {
        arrayOffset = o.boneArray.Get();
        headIndex = o.headBoneIndex.Get();
    } else if (boneCal_) {
        arrayOffset = boneCal_->arrayOffset;
        headIndex = boneCal_->headIndex;
    } else {
        CalibrateBones(sceneNode, origin, eye);
        return std::nullopt;
    }
    if (headIndex > 512) return std::nullopt;
    auto bones = RPtr(sceneNode + o.skelModelState.Get() + arrayOffset);
    if (!bones) return std::nullopt;
    auto head = proc_.Read<Vec3>(*bones + kBoneStride * headIndex);
    if (!head || !PlausibleOrigin(*head)) return std::nullopt;
    if (Distance(*head, origin) > 100.0f || head->z <= origin.z) return std::nullopt;
    // The head sits within a few units of the eye. Far from it means a stale array or the wrong bone for this pose:
    // better no head this frame than an aim point beside the head. 24 units is a tolerance I picked, not game data.
    if (Distance(*head, eye) > 24.0f) return std::nullopt;
    return head;
}

// Joint positions by bone index for the standard CS2 player model (pelvis 0, spine 2 and 4, neck 5, head 6, left arm
// 8-10, right arm 13-15, left leg 22-24, right leg 25-27). The table is only trusted when the runtime-calibrated head
// bone is 6 and every joint sits plausibly around the player; otherwise no skeleton is returned.
std::optional<std::array<Vec3, 28>> GameReader::ReadSkeleton(uintptr_t sceneNode, Vec3 origin) {
    const OffsetSet& o = *o_;
    if (!o.skelModelState.Has()) return std::nullopt;
    uint32_t arrayOffset = 0, headIndex = 0;
    if (o.boneArray.Has() && o.headBoneIndex.Has()) {
        arrayOffset = o.boneArray.Get();
        headIndex = o.headBoneIndex.Get();
    } else if (boneCal_) {
        arrayOffset = boneCal_->arrayOffset;
        headIndex = boneCal_->headIndex;
    } else {
        return std::nullopt;
    }
    if (headIndex != 6) return std::nullopt;
    auto bones = RPtr(sceneNode + o.skelModelState.Get() + arrayOffset);
    if (!bones) return std::nullopt;
    std::array<std::array<float, 8>, 28> raw{};
    if (!proc_.ReadRaw(*bones, raw.data(), sizeof(raw))) return std::nullopt;
    {   // TEMP diagnostic, removed once the skeleton table is fixed: bone heights above the feet and horizontal offsets
        static auto lastLog = std::chrono::steady_clock::time_point{};
        const auto t = std::chrono::steady_clock::now();
        if (t - lastLog > std::chrono::seconds(1)) {
            lastLog = t;
            char tmp[MAX_PATH]{};
            GetTempPathA(MAX_PATH, tmp);
            FILE* f = nullptr;
            if (fopen_s(&f, (std::string(tmp) + "lithium_skel.txt").c_str(), "a") == 0 && f) {
                std::fprintf(f, "dz/dxy:");
                for (int i = 0; i < 27; ++i) {
                    const float dx = raw[i][0] - origin.x, dy = raw[i][1] - origin.y;
                    std::fprintf(f, " %d:%.0f/%.0f", i, raw[i][2] - origin.z, std::sqrt(dx * dx + dy * dy));
                }
                std::fputc('\n', f);
                std::fclose(f);
            }
        }
    }
    std::array<Vec3, 28> out{};
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = Vec3{raw[i][0], raw[i][1], raw[i][2]};
        if (!IsFinite(out[i]) || Distance(out[i], origin) > 120.0f) return std::nullopt;
    }
    if (out[6].z <= out[0].z || out[24].z > origin.z + 40.0f || out[27].z > origin.z + 40.0f) return std::nullopt;
    return out;
}

std::optional<PlayerInfo> GameReader::ReadPlayer(int index, uintptr_t controller) {
    const OffsetSet& o = *o_;
    auto alive = proc_.Read<uint8_t>(controller + o.ctrlPawnAlive.Get());
    auto handle = proc_.Read<uint32_t>(controller + o.ctrlPlayerPawn.Get());
    if (!alive || *alive == 0 || !handle) return std::nullopt;
    auto pawn = ResolveHandle(*handle);
    if (!pawn) return std::nullopt;

    auto health = proc_.Read<int32_t>(*pawn + o.health.Get());
    auto team = proc_.Read<uint8_t>(*pawn + o.teamNum.Get());
    auto node = RPtr(*pawn + o.sceneNode.Get());
    auto viewOffset = proc_.Read<Vec3>(*pawn + o.viewOffset.Get());
    if (!health || !team || !node || !viewOffset) return std::nullopt;
    auto origin = proc_.Read<Vec3>(*node + o.absOrigin.Get());
    if (!origin || !PlausibleOrigin(*origin)) return std::nullopt;
    if (*health < 1 || *health > 1000) return std::nullopt;
    if (!IsFinite(*viewOffset) || viewOffset->z < 0.0f || viewOffset->z > 200.0f) return std::nullopt;

    PlayerInfo p;
    p.index = index;
    p.pawn = *pawn;
    p.health = *health;
    p.team = *team;
    p.origin = *origin;
    p.eye = *origin + *viewOffset;
    if (o.ctrlName.Has()) p.name = ReadName(controller + o.ctrlName.Get());
    p.head = ReadHead(*node, *origin, p.eye);
    p.skeleton = ReadSkeleton(*node, *origin);
    if (o.spottedState.Has() && o.spottedMask.Has()) {
        if (auto m = proc_.Read<uint64_t>(*pawn + o.spottedState.Get() + o.spottedMask.Get())) p.spottedMask = *m;
    }
    return p;
}

std::optional<uintptr_t> GameReader::ResolveEntry(uint32_t index) const {
    if (!stride_ || index == 0 || index > kHandleIndexMask) return std::nullopt;
    auto list = RPtr(client_->base + o_->entityList.Get());
    if (!list) return std::nullopt;
    auto chunk = RPtr(*list + kChunkTableOffset + 8ull * (index >> kChunkShift));
    if (!chunk) return std::nullopt;
    return *chunk + static_cast<uintptr_t>(*stride_) * (index & kChunkMask);
}

std::optional<Vec3> GameReader::ReadOrigin(uintptr_t entity) const {
    auto node = RPtr(entity + o_->sceneNode.Get());
    if (!node) return std::nullopt;
    auto origin = proc_.Read<Vec3>(*node + o_->absOrigin.Get());
    if (!origin || !PlausibleOrigin(*origin)) return std::nullopt;
    return origin;
}

// Designer-name strings are interned per class, so the pointer identifies the class: each distinct string is read once.
// A failed read is not cached.
const GameReader::NameInfo* GameReader::ClassifyName(uintptr_t namePtr) {
    if (auto it = nameCache_.find(namePtr); it != nameCache_.end()) return &it->second;
    const std::string designer = ReadName(namePtr);
    if (designer.empty()) return nullptr;
    NameInfo info;
    info.kind = ClassifyDesignerName(designer);
    info.name = DisplayName(designer);
    info.designer = designer;
    return &nameCache_.emplace(namePtr, std::move(info)).first->second;
}

// Walks the first kWorldChunks entity list chunks in one read each and keeps every weapon / projectile candidate.
void GameReader::ScanWorld() {
    world_.clear();
    const OffsetSet& o = *o_;
    auto list = RPtr(client_->base + o.entityList.Get());
    if (!list) return;
    if (nameCache_.size() > kNameCacheLimit) nameCache_.clear();
    const uint32_t stride = *stride_;
    const uint32_t nameOffset = o.identityDesignerName.Get();
    const size_t chunkBytes = static_cast<size_t>(stride) * (kChunkMask + 1);
    chunkBuf_.resize(chunkBytes);

    for (uint32_t chunk = 0; chunk < kWorldChunks; ++chunk) {
        auto base = RPtr(*list + kChunkTableOffset + 8ull * chunk);
        if (!base || !proc_.ReadRaw(*base, chunkBuf_.data(), chunkBytes)) continue;  // partial read = skip the chunk
        for (uint32_t i = 0; i <= kChunkMask; ++i) {
            const uint32_t index = chunk * (kChunkMask + 1) + i;
            if (index <= static_cast<uint32_t>(kMaxPlayers)) continue;
            const uint8_t* record = chunkBuf_.data() + static_cast<size_t>(stride) * i;
            uintptr_t entity = 0, namePtr = 0;
            std::memcpy(&entity, record, sizeof(entity));
            std::memcpy(&namePtr, record + nameOffset, sizeof(namePtr));
            if (!IsUserPointer(entity) || !IsUserPointer(namePtr)) continue;
            const NameInfo* info = ClassifyName(namePtr);
            if (!info || info->kind == WorldKind::None) continue;
            world_.push_back({index, *base + static_cast<uintptr_t>(stride) * i, entity, info->kind, info->name});
            if (world_.size() >= kMaxWorldEntities) return;
        }
    }
}

void GameReader::ReadWorld(Snapshot& s, const WorldWant& want) {
    const OffsetSet& o = *o_;
    s.grenade = o.grenade;
    if (!want.any()) {
        world_.clear();
        return;
    }
    if (!o.identityDesignerName.Has() || o.identityDesignerName.Get() + sizeof(uintptr_t) > *stride_) {
        s.worldStatus = "dump is missing CEntityIdentity::m_designerName";
        world_.clear();
        return;
    }

    if (want.weapons || want.projectiles || want.bombCarrier) {
        if ((want.weapons || want.bombCarrier) && !o.ownerEntity.Has()) s.worldStatus = "dump is missing C_BaseEntity::m_hOwnerEntity";

        const auto now = std::chrono::steady_clock::now();
        if (now - lastScan_ >= kScanInterval) {
            lastScan_ = now;
            ScanWorld();
        }
        for (const WorldEntity& e : world_) {
            const bool isWeapon = e.kind == WorldKind::Weapon;
            const bool isC4 = isWeapon && e.name == "c4";
            if (isWeapon ? (!o.ownerEntity.Has() || !(want.weapons || (want.bombCarrier && isC4)))
                         : !want.projectiles)
                continue;
            // The list entry must still hold the same entity: a freed or recycled slot is dropped, not read.
            auto current = RPtr(e.entry);
            if (!current || *current != e.entity) continue;
            if (isWeapon) {
                auto owner = proc_.Read<uint32_t>(e.entity + o.ownerEntity.Get());
                if (!owner) continue;
                if (*owner != kInvalidHandle) {  // carried by someone: for the bomb, that someone is the carrier
                    if (isC4 && want.bombCarrier) {
                        if (auto pawn = ResolveHandle(*owner)) s.bombCarrierPawn = *pawn;
                    }
                    continue;
                }
                if (!want.weapons) continue;
                if (const auto origin = ReadOrigin(e.entity)) s.weapons.push_back({e.entity, e.name, *origin});
            } else if (const auto origin = ReadOrigin(e.entity)) {
                s.projectiles.push_back({e.entity, e.name, *origin});
            }
        }
    } else {
        world_.clear();
    }

    if (want.heldGrenade || want.activeWeapon) {
        if (!o.weaponServices.Has() || !o.activeWeapon.Has()) {
            s.worldStatus = std::string("dump is missing ") + (!o.weaponServices.Has() ? "C_BasePlayerPawn::m_pWeaponServices" : "CPlayer_WeaponServices::m_hActiveWeapon");
        } else if (auto services = RPtr(s.localPawn + o.weaponServices.Get())) {
            auto handle = proc_.Read<uint32_t>(*services + o.activeWeapon.Get());
            if (handle && *handle != 0 && *handle != kInvalidHandle) {
                const auto entry = ResolveEntry(*handle & kHandleIndexMask);
                const auto entity = entry ? RPtr(*entry) : std::nullopt;
                const auto namePtr = entry ? RPtr(*entry + o.identityDesignerName.Get()) : std::nullopt;
                const NameInfo* info = namePtr ? ClassifyName(*namePtr) : nullptr;
                if (entity && info && want.activeWeapon) s.activeWeapon = info->designer;
                if (entity && info && want.heldGrenade && IsGrenadeWeaponName(info->designer)) {
                    HeldGrenade held;
                    held.name = info->name;
                    if (o.throwStrength.Has()) {
                        if (auto v = proc_.Read<float>(*entity + o.throwStrength.Get()); v && std::isfinite(*v) && *v >= 0.0f && *v <= 1.5f)
                            held.throwStrength = *v;
                    }
                    if (o.pinPulled.Has()) {
                        if (auto v = proc_.Read<uint8_t>(*entity + o.pinPulled.Get()); v && *v <= 1) held.pinPulled = (*v == 1);
                    }
                    s.heldGrenade = std::move(held);
                }
            }
        }
    }
}

std::optional<float> GameReader::CurrentGameTime(float blowTime) {
    if (timeAddress_) {
        auto v = proc_.Read<float>(*timeAddress_);
        if (v && std::isfinite(*v)) return *v;
        timeAddress_.reset();
    }
    if (!o_->globalVars.Has()) return std::nullopt;

    // dwGlobalVars may hold a pointer to CGlobalVars or be the structure itself; try both.
    const uintptr_t slot = client_->base + o_->globalVars.Get();
    std::array<uintptr_t, 2> bases{};
    size_t count = 0;
    if (auto p = RPtr(slot)) bases[count++] = *p;
    bases[count++] = slot;

    const auto now = std::chrono::steady_clock::now();
    for (size_t b = 0; b < count; ++b) {
        std::array<float, 32> cur{};
        if (!proc_.ReadRaw(bases[b], cur.data(), sizeof(cur))) continue;
        TimeCal& cal = timeCal_[b];
        if (cal.valid) {
            const float dt = std::chrono::duration<float>(now - cal.at).count();
            if (dt >= 0.08f) {
                for (size_t i = 0; i < cur.size(); ++i) {
                    const float d = cur[i] - cal.prev[i];
                    const float left = blowTime - cur[i];
                    const bool fits = std::isfinite(cur[i]) && d > 0.7f * dt && d < 1.3f * dt && left > 0.0f && left <= 120.0f;
                    cal.hits[i] = fits ? cal.hits[i] + 1 : 0;
                    if (cal.hits[i] >= 2) {
                        timeAddress_ = bases[b] + 4 * i;
                        return cur[i];
                    }
                }
                cal.prev = cur;
                cal.at = now;
            }
        } else {
            cal.prev = cur;
            cal.at = now;
            cal.valid = true;
        }
    }
    return std::nullopt;
}

std::optional<BombInfo> GameReader::ReadBomb() {
    const OffsetSet& o = *o_;
    if (!o.plantedC4.Has() || !o.c4Ticking.Has() || !o.c4Blow.Has() || !o.c4Defused.Has()) return std::nullopt;
    // dwPlantedC4 holds a pointer to a slot that holds the planted C4 entity pointer.
    auto slot = RPtr(client_->base + o.plantedC4.Get());
    if (!slot) return std::nullopt;
    auto c4 = RPtr(*slot);
    if (!c4) return std::nullopt;

    auto ticking = proc_.Read<uint8_t>(*c4 + o.c4Ticking.Get());
    auto defused = proc_.Read<uint8_t>(*c4 + o.c4Defused.Get());
    auto blow = proc_.Read<float>(*c4 + o.c4Blow.Get());
    auto node = RPtr(*c4 + o.sceneNode.Get());
    if (!ticking || *ticking != 1 || !defused || *defused != 0 || !blow || !std::isfinite(*blow) || !node) return std::nullopt;
    auto pos = proc_.Read<Vec3>(*node + o.absOrigin.Get());
    if (!pos || !PlausibleOrigin(*pos)) return std::nullopt;

    BombInfo info;
    info.position = *pos;
    if (o.c4Site.Has()) {
        if (auto site = proc_.Read<int32_t>(*c4 + o.c4Site.Get()); site && *site >= 0 && *site < 8) info.site = *site;
    }
    if (o.c4BeingDefused.Has()) {
        if (auto d = proc_.Read<uint8_t>(*c4 + o.c4BeingDefused.Get())) info.defusing = (*d == 1);
    }
    if (auto now = CurrentGameTime(*blow)) {
        info.timeLeft = std::max(0.0f, *blow - *now);
        if (info.defusing && o.c4DefuseCountdown.Has()) {
            if (auto cd = proc_.Read<float>(*c4 + o.c4DefuseCountdown.Get()); cd && std::isfinite(*cd))
                info.defuseLeft = std::max(0.0f, *cd - *now);
        }
    }
    return info;
}

Snapshot GameReader::Capture(bool allowBuildMismatch, WorldWant want) {
    Snapshot s;
    const OffsetSet& o = *o_;
    s.dumpBuild = o.dumpBuild;

    if (o.source == "none") {
        s.gate = "no offsets loaded";
        return s;
    }
    if (!EnsureModules(s.gate)) return s;
    if (std::string why; !CoreComplete(why)) {
        s.gate = "offset dump is missing " + why;
        return s;
    }

    auto build = proc_.Read<int32_t>(engine_->base + o.buildNumber.Get());
    if (!build) {
        s.gate = "could not read the running build number";
        return s;
    }
    s.runningBuild = *build;
    if (o.dumpBuild >= 0 && *build != o.dumpBuild && !allowBuildMismatch) {
        s.gate = "build mismatch: dump " + std::to_string(o.dumpBuild) + " vs running " + std::to_string(*build);
        return s;
    }
    if (!CalibrateStride(s.gate)) return s;

    if (!proc_.ReadRaw(client_->base + o.viewMatrix.Get(), s.viewMatrix.data(), sizeof(float) * 16) ||
        !std::all_of(s.viewMatrix.begin(), s.viewMatrix.end(), [](float f) { return std::isfinite(f); })) {
        s.gate = "view matrix read failed";
        return s;
    }
    auto angles = proc_.Read<Angles>(client_->base + o.viewAngles.Get());
    if (!angles || !IsFinite(*angles) || std::fabs(angles->pitch) > 90.01f || std::fabs(angles->yaw) > 180.01f) {
        s.gate = "view angles implausible (layout check failed)";
        return s;
    }
    s.viewAngles = *angles;
    s.viewAnglesAddress = client_->base + o.viewAngles.Get();

    auto localController = RPtr(client_->base + o.localController.Get());
    auto localPawn = RPtr(client_->base + o.localPawn.Get());
    if (!localController || !localPawn) {
        s.gate = "waiting for a match (local player not spawned)";
        return s;
    }
    s.localPawn = *localPawn;
    s.localController = *localController;
    s.boneStatus = BoneStatus();
    auto localHealth = proc_.Read<int32_t>(*localPawn + o.health.Get());
    auto localTeam = proc_.Read<uint8_t>(*localPawn + o.teamNum.Get());
    auto localNode = RPtr(*localPawn + o.sceneNode.Get());
    auto localView = proc_.Read<Vec3>(*localPawn + o.viewOffset.Get());
    if (!localHealth || !localTeam || !localNode || !localView) {
        s.gate = "local pawn read failed";
        return s;
    }
    auto localOrigin = proc_.Read<Vec3>(*localNode + o.absOrigin.Get());
    if (!localOrigin || !PlausibleOrigin(*localOrigin) || !IsFinite(*localView)) {
        s.gate = "local position implausible";
        return s;
    }
    s.localAlive = *localHealth > 0 && *localHealth <= 1000;
    s.localTeam = *localTeam;
    s.localOrigin = *localOrigin;
    s.localEye = *localOrigin + *localView;
    if (o.absVelocity.Has()) {
        if (auto v = proc_.Read<Vec3>(*localPawn + o.absVelocity.Get()); v && IsFinite(*v) && Length(*v) < 10000.0f) s.localVelocity = *v;
    }
    if (o.flags.Has()) {
        if (auto f = proc_.Read<uint32_t>(*localPawn + o.flags.Get())) s.localFlags = *f;
    }
    if (o.shotsFired.Has()) {
        if (auto v = proc_.Read<int32_t>(*localPawn + o.shotsFired.Get()); v && *v >= 0 && *v < 1000) s.shotsFired = *v;
    }
    if (o.cameraServices.Has() && o.camPunch.Has()) {
        if (auto cam = RPtr(*localPawn + o.cameraServices.Get())) {
            if (auto p = proc_.Read<Vec3>(*cam + o.camPunch.Get()); p && IsFinite(*p) && std::fabs(p->x) < 90.0f && std::fabs(p->y) < 90.0f)
                s.punch = Angles{p->x, p->y};
        }
    }
    if (o.idEntIndex.Has()) {
        if (auto idx = proc_.Read<int32_t>(*localPawn + o.idEntIndex.Get()); idx && *idx > 0 && *idx < static_cast<int32_t>(kHandleIndexMask)) {
            if (auto ent = ResolveIndex(static_cast<uint32_t>(*idx), *stride_)) s.crosshairPawn = *ent;
        }
    }
    if (o.ctrlActionTracking.Has() && o.matchStats.Has()) {
        if (auto tracking = RPtr(*localController + o.ctrlActionTracking.Get())) {
            const uintptr_t stats = *tracking + o.matchStats.Get();
            if (o.statDamage.Has()) {
                if (auto v = proc_.Read<int32_t>(stats + o.statDamage.Get()); v && *v >= 0 && *v < 100000) s.damageDealt = *v;
            }
            if (o.statKills.Has()) {
                if (auto v = proc_.Read<int32_t>(stats + o.statKills.Get()); v && *v >= 0 && *v < 1000) s.kills = *v;
            }
        }
    }

    int localSlot = 0;
    for (int i = 1; i <= kMaxPlayers; ++i) {
        auto controller = ResolveIndex(static_cast<uint32_t>(i), *stride_);
        if (controller && *controller == *localController) localSlot = i;
        if (!controller || *controller == *localController) continue;

        if (auto p = ReadPlayer(i, *controller)) {
            if (p->pawn != *localPawn) s.players.push_back(std::move(*p));
        }

        if (o.ctrlPawnHandle.Has() && o.observerServices.Has() && o.obsTarget.Has()) {
            auto handle = proc_.Read<uint32_t>(*controller + o.ctrlPawnHandle.Get());
            if (!handle) continue;
            auto pawn = ResolveHandle(*handle);
            if (!pawn || *pawn == *localPawn) continue;
            auto services = RPtr(*pawn + o.observerServices.Get());
            if (!services) continue;
            auto target = proc_.Read<uint32_t>(*services + o.obsTarget.Get());
            if (!target) continue;
            auto targetPawn = ResolveHandle(*target);
            if (targetPawn && *targetPawn == *localPawn) {
                SpectatorInfo sp;
                if (o.ctrlName.Has()) sp.name = ReadName(*controller + o.ctrlName.Get());
                if (sp.name.empty()) sp.name = "player " + std::to_string(i);
                if (o.obsMode.Has()) {
                    if (auto m = proc_.Read<uint8_t>(*services + o.obsMode.Get())) sp.mode = *m;
                }
                s.spectators.push_back(std::move(sp));
            }
        }
    }

    // Spotted-by mask: one bit per player slot (controller index - 1). Whether a player is "visible" is the game's own
    // spotted state, which can lag a line of sight by a moment.
    if (localSlot >= 1 && localSlot <= 64) {
        for (auto& p : s.players) p.visible = ((p.spottedMask >> (localSlot - 1)) & 1u) != 0;
    }

    s.bomb = ReadBomb();
    ReadWorld(s, want);
    if (s.bombCarrierPawn != 0) {
        for (auto& p : s.players) p.hasBomb = (p.pawn == s.bombCarrierPawn);
    }
    s.captureSec = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return s;
}

}  // namespace li
