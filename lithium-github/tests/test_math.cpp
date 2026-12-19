#undef NDEBUG  // keep asserts alive in Release builds
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "../src/Math.hpp"
#include "../src/Profiles.hpp"
#include "../src/Spotify.hpp"
#include "../src/World.hpp"

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
}  // namespace

int main() {
    using namespace li;

    // Yaw/pitch conventions
    assert(Near(CalcAngles({0, 0, 0}, {100, 0, 0}).yaw, 0.f));
    assert(Near(CalcAngles({0, 0, 0}, {0, 100, 0}).yaw, 90.f));
    assert(Near(CalcAngles({0, 0, 0}, {100, 0, 100}).pitch, -45.f));  // up is negative pitch
    assert(Near(CalcAngles({0, 0, 0}, {100, 0, -100}).pitch, 45.f));

    // Wrapping
    assert(Near(NormalizeYaw(190.f), -170.f));
    assert(Near(NormalizeYaw(-190.f), 170.f));
    assert(Near(Delta({0, 179.f}, {0, -179.f}).yaw, 2.f));
    assert(Near(AngularDistance({0, 0}, {3, 4}), 5.f));

    // Approach: dt == tau covers 1 - 1/e of the way; tau 0 snaps
    const Angles a = ApproachAngles({0, 0}, {0, 10}, 50.f, 50.f);
    assert(Near(a.yaw, 10.f * (1.f - std::exp(-1.f)), 1e-2f));
    assert(Near(ApproachAngles({0, 0}, {5, 10}, 1.f, 0.f).yaw, 10.f));

    // World to screen: identity-ish matrix with w = x (looking down +X)
    Matrix4 m{};
    m[1] = -1.f;   // clip x = -y
    m[6] = 1.f;    // clip y = z
    m[12] = 1.f;   // clip w = x
    auto center = WorldToScreen(m, {100, 0, 0}, 1920, 1080);
    assert(center && Near(center->x, 960.f) && Near(center->y, 540.f));
    assert(!WorldToScreen(m, {-100, 0, 0}, 1920, 1080));  // behind the camera

    // Entity classification and names
    assert(ClassifyDesignerName("weapon_ak47") == WorldKind::Weapon);
    assert(ClassifyDesignerName("smokegrenade_projectile") == WorldKind::Projectile);
    assert(ClassifyDesignerName("player") == WorldKind::None);
    assert(ClassifyDesignerName("weapon_") == WorldKind::None);
    assert(ClassifyDesignerName("") == WorldKind::None);
    assert(DisplayName("weapon_m4a1_silencer") == "m4a1 silencer");
    assert(DisplayName("hegrenade_projectile") == "hegrenade");
    assert(IsGrenadeWeaponName("weapon_flashbang") && !IsGrenadeWeaponName("weapon_ak47"));

    // Arrow placement: identity-ish matrix looking down +X (see above), view yaw 0, viewer at the origin
    {
        const Angles view{0.f, 0.f};
        assert(!PlaceArrow({0, 0, 0}, view, {100, 0, 0}, m, 1920, 1080, 200));  // dead ahead: on screen
        const auto left = PlaceArrow({0, 0, 0}, view, {0, 100, 0}, m, 1920, 1080, 200);  // +Y is to the left
        assert(left && Near(left->pos.x, 960.f - 200.f) && Near(left->pos.y, 540.f) && Near(left->dir.x, -1.f));
        const auto right = PlaceArrow({0, 0, 0}, view, {0, -100, 0}, m, 1920, 1080, 200);
        assert(right && Near(right->pos.x, 960.f + 200.f) && Near(right->dir.x, 1.f));
        const auto behind = PlaceArrow({0, 0, 0}, view, {-100, 0, 0}, m, 1920, 1080, 200);
        assert(behind && Near(behind->pos.x, 960.f) && Near(behind->pos.y, 540.f + 200.f) && Near(behind->dir.y, 1.f));
        const Angles turned{0.f, 90.f};  // now facing +Y: the target at +Y is ahead of the view yaw, not to the left
        const Matrix4 nothingVisible{};  // every point is "behind the camera", so every target gets an arrow
        const auto rel = PlaceArrow({0, 0, 0}, turned, {100, 0, 0}, nothingVisible, 1920, 1080, 200);
        assert(rel && Near(rel->dir.x, 1.f));  // +X is to the right of a view facing +Y
        assert(!PlaceArrow({0, 0, 0}, view, {0, 0, 500}, m, 1920, 1080, 200));  // no horizontal direction
        assert(PlaceArrow({0, 0, 0}, view, {0, 100, 0}, m, 1920, 1080, 5000)->pos.x >= 0.f);  // radius is clamped to the screen
    }

    // Flight fit and simulation: a parabola sampled with jittery timestamps must give gravity back
    {
        const double g = 800.0;
        const Vec3 p0{100, -50, 200}, v0{300, 120, 250};
        std::vector<TrackSample> samples;
        for (int i = 0; i < 40; ++i) {
            const double t = 0.01 * i;
            samples.push_back({t + (i % 2 ? 0.0003 : -0.0003),
                               {static_cast<float>(p0.x + v0.x * t), static_cast<float>(p0.y + v0.y * t),
                                static_cast<float>(p0.z + v0.z * t - 0.5 * g * t * t)}});
        }
        const auto fit = FitFlight(samples, 0.25, 8, 1.5);
        assert(fit && std::fabs(fit->gravity - g) < 25.0);
        assert(std::fabs(fit->velocity.x - 300.f) < 5.f && std::fabs(fit->velocity.z - (250.f - 800.f * 0.39f)) < 20.f);
        samples[20].p.z += 40.f;  // a bounce / glitch inside the window
        assert(!FitFlight(samples, 0.25, 8, 1.5));
        assert(!FitFlight({samples.begin(), samples.begin() + 3}, 0.25, 8, 1.5));  // too few samples
        assert(!FitFlight({}, 0.25, 8, 1.5));

        assert(!ConsensusGravity({800.0, 801.0}));  // not enough votes
        assert(ConsensusGravity({800.0, 805.0, 795.0, 802.0}));
        assert(!ConsensusGravity({400.0, 800.0, 1200.0}));  // no agreement

        const auto path = SimulateFlight({0, 0, 100}, {100, 0, 0}, 800.0, 0.01f, 2.0f, 0.0f);
        assert(path.size() > 2 && Near(path.back().z, 0.f, 1e-2f));  // ends exactly on the floor plane
        const float fall = std::sqrt(2.f * 100.f / 800.f);
        assert(Near(path.back().x, 100.f * fall, 1.0f));
        assert(SimulateFlight({0, 0, 0}, {1, 0, 0}, std::nan(""), 0.01f, 1.f).size() == 1);  // bad input: start point only
        assert(SimulateFlight({0, 0, 0}, {1, 0, 0}, 800.0, 0.01f, 0.5f).size() >= 50);
    }

    // Held grenade launch
    assert(Near(ViewForward({0.f, 0.f}).x, 1.f) && Near(ViewForward({0.f, 90.f}).y, 1.f) && Near(ViewForward({90.f, 0.f}).z, -1.f));
    assert(Near(ThrowSpeed(1000.f, std::nullopt, 0.f), 1000.f));
    assert(Near(ThrowSpeed(1000.f, 0.3f, 0.f), 300.f) && Near(ThrowSpeed(1000.f, 0.3f, 1.f), 1000.f) && Near(ThrowSpeed(1000.f, 0.3f, 2.f), 1000.f));
    assert(Near(LaunchVelocity({0.f, 0.f}, 500.f, 0.f, {10, 0, 0}).x, 510.f));
    assert(LaunchVelocity({0.f, 0.f}, 500.f, 10.f, {}).z < 0.f);  // positive bias throws lower

    // Triggerbot helpers
    assert(RayHitsSphere({0, 0, 0}, {1, 0, 0}, {100, 3, 0}, 5.f));
    assert(!RayHitsSphere({0, 0, 0}, {1, 0, 0}, {100, 3, 0}, 2.f));
    assert(!RayHitsSphere({0, 0, 0}, {1, 0, 0}, {-100, 0, 0}, 5.f));  // behind the origin
    assert(!RayHitsSphere({0, 0, 0}, {1, 0, 0}, {100, 0, 0}, 0.f));
    {
        const CounterKeys fwd = CounterStrafeKeys({200, 0, 0}, 0.f, 15.f);  // running forward: tap back
        assert(fwd.back && !fwd.forward && !fwd.left && !fwd.right);
        const CounterKeys left = CounterStrafeKeys({0, 200, 0}, 0.f, 15.f);  // sliding left: tap right
        assert(left.right && !left.left && !left.back && !left.forward);
        assert(!CounterStrafeKeys({5, 5, 0}, 0.f, 15.f).any());  // inside the dead zone
        const CounterKeys turned = CounterStrafeKeys({0, 200, 0}, 90.f, 15.f);  // facing +y, moving +y: forward speed
        assert(turned.back && !turned.right && !turned.left);
    }

    // Weapon profiles: the weapon's own enabled profile wins, everything else uses the global tuning
    {
        Settings::Trigger trig;
        trig.delayMs = 10;
        WeaponTrigger awp;
        awp.weapon = "weapon_awp";
        awp.tuning.delayMs = 99;
        awp.tuning.onlyHead = true;
        trig.weapons.push_back(awp);
        const ResolvedTrigger awpRes = ResolveTrigger(trig, "weapon_awp");
        assert(awpRes.profile && awpRes.tuning->delayMs == 99 && awpRes.tuning->onlyHead && awpRes.allowed);
        const ResolvedTrigger g = ResolveTrigger(trig, "weapon_ak47");
        assert(!g.profile && g.tuning->delayMs == 10 && g.allowed);
        assert(!ResolveTrigger(trig, "").profile);
        trig.weapons[0].enabled = false;
        assert(!ResolveTrigger(trig, "weapon_awp").profile);
        trig.weapons[0].enabled = true;
        trig.weapons[0].allow = false;
        assert(!ResolveTrigger(trig, "weapon_awp").allowed);
    }

    // Config profiles
    assert(ProfileStore::SanitizeName("  my:profile*1  ") == "myprofile1");
    assert(ProfileStore::SanitizeName("..\\evil") == "evil");
    assert(ProfileStore::SanitizeName("CON").empty() && ProfileStore::SanitizeName("hotkeys").empty() && ProfileStore::SanitizeName("???").empty());
    assert(ProfileStore::SanitizeName(std::string(80, 'a')).size() == 40);
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "lithium_profile_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        {
            ProfileStore store(dir);
            assert(store.List().empty());
            Settings s;
            s.trigger.delayMs = 77;
            s.esp.bombCarrier = true;
            WeaponTrigger w;
            w.weapon = "weapon_deagle";
            w.tuning.onlyHead = true;
            w.tuning.headRadius = 6.5f;
            s.trigger.weapons.push_back(w);
            assert(store.Save("legit", s) && store.Save("Rage", s));
            assert(!store.Save("..", s));
            assert(store.List().size() == 2 && store.List()[0] == "legit");
            store.SetHotkey("legit", 0x70);
            assert(store.Hotkey("legit") == 0x70 && store.Hotkey("Rage") == 0);

            Settings out;
            assert(store.Load("legit", out));
            assert(out.trigger.delayMs == 77 && out.esp.bombCarrier && out.trigger.weapons.size() == 1);
            assert(out.trigger.weapons[0].weapon == "weapon_deagle" && out.trigger.weapons[0].tuning.onlyHead &&
                   Near(out.trigger.weapons[0].tuning.headRadius, 6.5f));
            Settings untouched;
            untouched.trigger.delayMs = 5;
            assert(!store.Load("missing", untouched) && untouched.trigger.delayMs == 5);

            Settings cur;
            cur.menuKey = 0x2D;
            cur.allowBuildMismatch = true;
            const Settings applied = ApplyProfile(cur, out);
            assert(applied.menuKey == 0x2D && applied.allowBuildMismatch && applied.trigger.delayMs == 77);
        }
        {
            ProfileStore again(dir);  // hotkeys persist across runs
            assert(again.Hotkey("legit") == 0x70);
            assert(again.Delete("legit") && again.Hotkey("legit") == 0 && again.List().size() == 1);
            assert(!again.Delete("legit"));
        }
        fs::remove_all(dir, ec);
    }

    // Old configs without the new keys keep their defaults
    {
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "lithium_old_cfg.json";
        {
            std::ofstream f(file, std::ios::binary);
            f << R"({"trigger":{"enabled":true,"delayMs":40}})";
        }
        Settings s;
        assert(LoadSettings(s, file.wstring()));
        assert(s.trigger.enabled && s.trigger.delayMs == 40 && !s.trigger.onlyHead && s.trigger.weapons.empty() && s.trigger.stopSpeed == 30.0f);
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }

    // Spotify title parsing
    assert(!ParseSpotifyTitle("Spotify Premium").playing);
    const auto t = ParseSpotifyTitle("Artist - Some Song");
    assert(t.playing && t.artist == "Artist" && t.title == "Some Song");

    std::puts("math tests passed");
    return 0;
}
