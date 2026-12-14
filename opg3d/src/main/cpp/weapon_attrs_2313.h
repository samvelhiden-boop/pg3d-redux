#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) table-driven weapon attribute rebalance (Redux v9.6)
//
// What a weapon "attribute" is in 23.1.3
// -------------------------------------
// It lives in two places:
//   * the icon list shown in the shop/armory:
//       ItemRecord.inShopEffects (List<WeaponSounds.Effect>, +0x60), read through
//       ItemRecord.get_InShopEffects (RVA 0x21F38F4), and the per-prefab copy
//       WeaponSounds.InShopEffects (+0x480);
//   * the behaviour flags on the weapon's WeaponSounds component, e.g.
//       criticalHitChance / criticalHitCoef, isSlowdown / slowdownCoeff /
//       slowdownTime, enemyMarker / enemyMarkerWhenShot, isShotGun / countShots,
//       teammateDamageBoostBuff + radius/multiplier/times, isPoisoning, ...
// Icons alone are cosmetic, and flags alone work without an icon, so a
// rebalance sets both. Only simple value attributes are in scope: nothing that
// needs its own projectile, prefab or animation (rockets, harpoon, polymorph...).
//
// The table
// ---------
// /storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-weapons.txt
// (falls back to the built-in default below when the file is absent).
// One command per line; '#' starts a comment:
//
//   <weapon_tag> icons+ Name,Name,...   add icons (enum names, see kEffects)
//   <weapon_tag> icons- Name,Name,...   remove icons
//   <weapon_tag> set field=value ...    set WeaponSounds bool/int/float/string fields
//   <weapon_tag> record-set field=value set the weapon's ItemRecord fields (the
//                                       item database copy: ammo, shot-melee ...)
//   dump <weapon_tag> <weapon_tag> ...  log every bool/int/float field and the
//                                       icon list of those weapons when loaded
//   anims <weapon_tag> ...              log the weapon's legacy Animation clips
//                                       (name, length) and its transform tree
//   <weapon_tag> rename old=new ...     rename transforms of the weapon model so
//                                       a donor's clips bind (clip paths are names)
//   <weapon_tag> anims-from <donor>     give the weapon every Animation clip of
//                                       the donor weapon's prefab (same names)
//   trace-loads                         log every distinct asset path the game
//                                       loads (asset bundles + Resources), to
//                                       find a weapon's projectile/effect asset
//   <weapon_tag> ground-effect-from <donor>
//                                       use the donor's on-ground effect
//                                       (OnGroundWeaponEffects/<prefab>_OnGroundEffect,
//                                       e.g. Ice Club's spikes) for this weapon
//   <weapon_tag> child-from <donor> <path> [parent|.] [x,y,z]
//                                       (v11.19) copy a part of the donor's model
//                                       (Boar's Roar's aura circle) onto this
//                                       weapon; '_' in a path also matches a space,
//                                       x,y,z shifts the copy
//   <weapon_tag> balance-from <donor>   answer the BalanceController ammo lookups
//                                       (clip / initial / max) for this weapon's
//                                       item index with the donor's numbers
//   <weapon_tag> prefab-set field=value (v11.9) also set WeaponSounds fields on
//                                       the weapon prefab: the armory panel reads
//                                       stats there (Mobility = speedModifier)
//   <weapon_tag> mobility-from <donor>  (v11.10) armory Mobility and the speed
//                                       multiplier from the donor's balance
//                                       (BalanceController 0x4719D70 / 0x4719CB8)
//   <weapon_tag> damage-from <donor>    (v11.20) the donor's damage coefficient
//                                       (BalanceController 0x4719908; a shot deals
//                                       efficiency x coefficient)
//   <weapon_tag> damage-mult <x>        (v11.23) multiply that coefficient (one-shot
//                                       weapons); 1 = unchanged
//   <weapon_tag> mobility-set <n> <spd> (v11.23) armory Mobility number and the real
//                                       speed multiplier
//   <weapon_tag> firerate-from <donor>  (v11.20) the armory Fire rate number only
//                                       (0x4719C0C); the real rate is anim-speed
//   %<gadgetId> gadget-set cooldown=s duration=s
//                                       (v11.21) a gadget's times, in seconds
//   turret-shot pellets=N spread=X pierce=N area=R
//                                       (v11.21) the Turret gadget's gun: rays per
//                                       shot, spread multiplier of the extra rays,
//                                       enemies behind the first, splash radius (m)
//   probe-balance <tagA> <tagB>         (v11.10, diagnostic) log every static
//                                       BalanceController (int)->int/float getter
//                                       for both weapons' item indexes
//   <weapon_tag> anim-speed Clip=x ...  (v11.12) play the weapon's clips faster
//                                       (AnimationState.speed), e.g. Shoot=2
//   trace-weapons                       (v11.11) log every weapon that loads
//                                       with its tag and GameObject name; one
//                                       without an item record (a gadget's mech
//                                       gun) is addressed as @<GameObject name>
//   rocket-dump <num> ...               (v11.7) log the components of projectile
//                                       Rocket_<num> (the weapon's rocketNum) and
//                                       their fields, e.g. RocketSettings.typeFly
//   rocket-jump <num> ...               (v11.23) own chain (typeFly 9) explosions push
//                                       the shooter; stock code skips that type
//   rocket-set <num> Comp.field=value   (v11.7) set such a field on that
//                                       projectile, e.g. a chain shot:
//                                       RocketSettings.typeFly=9 (+countJumpLightning)
//
// A melee weapon becomes a shooter with isMelee=false isShotMelee=true
// bazooka=true rocketNum=<donor> (on both WeaponSounds and the record); a
// volley is countInSeriaBazooka/stepTimeInSeriaBazooka (see redux-weapons.txt).
//
// Weapon tags are the 23.1.3 ItemRecord tags (siege_minigun, sleipnir, ...).
// WeaponSounds changes are applied right after WeaponSounds.Awake (RVA
// 0x1B0E5EC). The weapon is identified through its own ItemRecord getter
// (0x1B0BED8) and ItemRecord._tag (+0xB8). Field names are resolved through
// IL2CPP metadata and type-checked; unknown or non-scalar fields are refused
// and logged. Each hook pointer must equal base + its verified RVA.
// -----------------------------------------------------------------------------

#include <cmath>
#include <dlfcn.h>
#include <unistd.h>
#include <shadowhook.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "config.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace weapon_attrs_2313 {
namespace detail {

constexpr uintptr_t kAwakeRva = 0x1B0E5ECu;          // WeaponSounds.Awake
constexpr uintptr_t kGetRecordRva = 0x1B0BED8u;      // WeaponSounds -> ItemRecord
constexpr uintptr_t kRecordEffectsRva = 0x21F38F4u;  // ItemRecord.get_InShopEffects
constexpr uintptr_t kRecordByTagRva = 0x1ECEDE4u;    // ItemDb: ItemRecord by tag
constexpr size_t kRecordEffectsOffset = 0x60u;       // ItemRecord.inShopEffects
constexpr size_t kRecordTagOffset = 0xB8u;           // ItemRecord._tag
constexpr size_t kSoundsEffectsOffset = 0x480u;      // WeaponSounds.InShopEffects
constexpr const char* kTablePath =
    "/storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-weapons.txt";

// The released balance (src/main/embedded/redux-weapons.txt), the same for everyone.
constexpr const char kDefaultTable[] =
#include "redux-weapons.txt.inc"
    ;

struct EffectName {
    const char* name;
    int32_t value;
};
// WeaponSounds.丑丏丐丝丂东专丏丑 (TypeDefIndex of the nested enum), 23.1.3.
constexpr EffectName kEffects[] = {
    {"Automatic", 0}, {"SingleShot", 1}, {"Rockets", 2}, {"Mortar", 3}, {"Laser", 4},
    {"Shotgun", 5}, {"Chainsaw", 6}, {"Flamethrower", 7}, {"ElectroThrower", 8},
    {"WallBreak", 9}, {"AreaDamage", 10}, {"Zoom", 11}, {"ThroughEnemies", 12},
    {"Detonation", 13}, {"GuidedAmmunition", 14}, {"Ricochet", 15},
    {"SeveralMissiles", 16}, {"Silent", 17}, {"ForSandbox", 18}, {"SlowTheTarget", 19},
    {"SemiAuto", 20}, {"ChargingShot", 21}, {"StickyMines", 22},
    {"DamageAbsorbtion", 23}, {"ChainShot", 24}, {"AutoHoming", 25},
    {"DamageSphere", 26}, {"PoisonShots", 27}, {"PoisonMines", 28},
    {"GravitationForce", 29}, {"Healing", 30}, {"Flying", 31}, {"Radiation", 32},
    {"DamageReflection", 33}, {"Invisibility", 34}, {"Resurrection", 35},
    {"Burning", 36}, {"TimeShift", 37}, {"LifeSteal", 38}, {"Melee", 39},
    {"GadgetBlocker", 40}, {"AreaOfEffects", 41}, {"Bleeding", 42},
    {"CriticalDamage", 43}, {"DamageBoost", 44}, {"DamageTransfer", 45},
    {"DisableJump", 46}, {"Charm", 47}, {"Random", 48}, {"Ghost", 49},
    {"RocketControl", 50}, {"SelfExplosion", 51}, {"ArmorBonus", 52},
    {"XRayVision", 53}, {"ClusterBomb", 54}, {"DoubleJump", 55}, {"Minigun", 56},
    {"TeammateHealing", 57}, {"Harpoon", 58}, {"Teleportation", 59}, {"Spray", 60},
    {"EnemyDetector", 61}, {"Curse", 62}, {"PolymorphSheep", 63},
    {"PolymorphBeetle", 64}, {"ReloadingDamage", 65}, {"RandomRockets", 66},
    {"Nothing", 67}, {"BurnProtection", 68}, {"MarkingEnemies", 69},
    {"BoostDamageTeammate", 70}, {"SequentialExplosions", 71}, {"IncreaseHead", 72},
    {"SuperKick", 73}, {"Shield", 74}, {"Spurt", 75}, {"HealingArea", 76},
    {"KilledTargetExplode", 77}, {"PlayerHologram", 78},
    {"EnemyKillCancellation", 79}, {"TimeDilation", 80}, {"Vampirism", 81},
    {"StreamBeam", 82}, {"Boomerang", 83}, {"SeriesHits", 84},
    {"CoinDropChance", 85}, {"Weakening", 86}, {"Blind", 87}, {"PlasmaRocket", 88},
    {"AmmoRestore", 89}, {"WaterCannon", 90}, {"InvisibilityReloading", 91},
    {"Barrier", 92}, {"UnlimitedAmmo", 93}, {"NoSelfDamage", 94},
    {"BonusPointsOnRevenge", 95}, {"ShieldsPenetration", 96},
    {"ReloadingBlocksGadget", 97}, {"ThermalVision", 98}, {"TeleportationShoot", 99},
    {"ShieldReloading", 100}, {"BonusPointsForKill", 101},
    {"BonusPointsForAssisits", 102}, {"AmmoSteal", 103}, {"SuperBurning", 104},
    {"InvisibilityAfterKill", 105}, {"SuperRocketJump", 106},
    {"PolymorphMutant", 107}, {"TargetFreeze", 108}, {"ReloadingHealing", 109},
    {"SpurtIfFullCharged", 110}, {"ReloadingHealingTeammate", 111},
    {"DamageBoostAfterKill", 112}, {"ShotgunLaser", 113}, {"ReloadingHologram", 114},
    {"ElectroShock", 115}, {"FastAfterKill", 116}, {"ClusterMine", 117},
    {"HarpoonIfFullCharged", 118}, {"IncreaseHeadDamage", 119},
    {"InvisibilityAfterRespawn", 120}, {"ReloadingArmorRestore", 121},
    {"GemDropChance", 122}, {"PoisonProtection", 123}, {"ReducedHeadDamage", 124},
    {"LifeAndArmorSteal", 125}, {"BleedingProtection", 126}, {"DotgProtection", 127},
};

inline int32_t effect_value(const std::string& name) {
    for (const EffectName& e : kEffects) {
        if (name == e.name) return e.value;
    }
    return -1;
}
inline const char* effect_name(int32_t value) {
    for (const EffectName& e : kEffects) {
        if (e.value == value) return e.name;
    }
    return "?";
}

// ----------------------------------------------------------------- table

struct Assign {
    std::string field;
    std::string value;
};
struct ChildFrom {
    std::string donor, path, parent;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
struct Rule {
    std::vector<ChildFrom> child_from;
    std::vector<int32_t> add;
    std::vector<int32_t> remove;
    std::vector<Assign> set;
    std::vector<Assign> record_set;
    std::vector<Assign> prefab_set;
    std::vector<Assign> anim_speed;  // clip=multiplier
    std::vector<Assign> rename;
    std::string anims_from;
    std::string balance_from;
    std::string mobility_from;
    std::string damage_from;
    std::string firerate_from;
    float damage_mult = 1.0f;
    int32_t mobility_num = -1;
    int32_t firerate_num = -1;  // (v11.51) firerate-set
    float mobility_speed = 0.0f;
    std::string ground_from;
};

inline std::unordered_map<std::string, Rule> g_rules;
// Projectile prefabs ("Rockets/Rocket_<num>"), keyed by the number as text.
inline std::unordered_set<std::string> g_rocket_dump;
inline std::unordered_set<std::string> g_rocket_jump;  // rocket-jump <num> ...
inline std::string g_probe_a, g_probe_b;          // probe-balance <tagA> <tagB> [skip...]
inline std::unordered_set<std::string> g_probe_skip;
inline bool g_probe_done = false;
inline std::vector<std::string> g_class_info;  // class-info <Name> ... (diagnostic)
inline bool g_class_info_done = false;
inline std::unordered_map<std::string, std::vector<Assign>> g_rocket_set;
// (v11.51) rocket-camera <num> x,y,z: a camera point child at that local position,
// for rockets the player steers (typeFly 26 = ControlledByJoystick, the Judge).
inline std::unordered_map<std::string, std::vector<float>> g_rocket_camera;
inline std::unordered_set<std::string> g_dump;
inline std::unordered_set<std::string> g_anims;
inline bool g_trace_loads = false;
// asset-alias <path> <real path> [fallback path]: loads of <path> get another asset.
struct AssetAlias { std::string to, fallback; };
inline std::unordered_map<std::string, AssetAlias> g_asset_alias;
// ground-snap <pool path> [pitch degrees] [lift above the floor]
struct GroundSnap { float pitch = 0.0f, lift = 0.05f; };
inline std::unordered_map<std::string, GroundSnap> g_ground_snap;
struct GadgetStat { float cooldown = -1.0f, duration = -1.0f; bool seen_a = false, seen_b = false; };
inline std::unordered_map<std::string, GadgetStat> g_gadget_stat;
struct TurretShot { int pellets = 1, pierce = 0; float spread = 1.0f, area = 0.0f; bool on = false; };
inline TurretShot g_turret_shot;
inline bool g_trace_weapons = false;
inline std::unordered_set<std::string> g_traced_weapons;
inline bool g_loaded = false;

inline std::vector<std::string> split(const std::string& s, const char* seps) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (std::strchr(seps, c) != nullptr) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

inline void parse_line(const std::string& raw, int line_no) {
    const std::string line = raw.substr(0, raw.find('#'));
    const std::vector<std::string> tok = split(line, " \t\r");
    if (tok.empty()) return;
    if (tok[0] == "dump") {
        for (size_t i = 1; i < tok.size(); ++i) g_dump.insert(tok[i]);
        return;
    }
    if (tok[0] == "turret-shot") {
        g_turret_shot = TurretShot{};
        for (size_t i = 1; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos) continue;
            const std::string k = tok[i].substr(0, eq);
            const float v = std::strtof(tok[i].c_str() + eq + 1, nullptr);
            if (k == "pellets") g_turret_shot.pellets = v < 1 ? 1 : v > 12 ? 12 : static_cast<int>(v);
            else if (k == "pierce") g_turret_shot.pierce = v < 0 ? 0 : v > 10 ? 10 : static_cast<int>(v);
            else if (k == "spread") g_turret_shot.spread = v;
            else if (k == "area") g_turret_shot.area = v > 10 ? 10 : v;
            else LOGW("23.1.3-weapon-attrs: line %d turret-shot: unknown '%s'", line_no, k.c_str());
        }
        g_turret_shot.on = true;
        return;
    }
    if (tok.size() >= 3 && tok[0][0] == '%' && tok[1] == "gadget-set") {
        GadgetStat& g = g_gadget_stat[tok[0].substr(1)];
        for (size_t i = 2; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos) continue;
            const float v = std::strtof(tok[i].c_str() + eq + 1, nullptr);
            if (tok[i].compare(0, eq, "cooldown") == 0) g.cooldown = v;
            else if (tok[i].compare(0, eq, "duration") == 0) g.duration = v;
            else LOGW("23.1.3-weapon-attrs: line %d gadget-set: unknown '%s'", line_no, tok[i].c_str());
        }
        return;
    }
    if (tok[0] == "ground-snap") {
        if (tok.size() < 2) return;
        GroundSnap& g = g_ground_snap[tok[1]];
        if (tok.size() > 2) g.pitch = std::strtof(tok[2].c_str(), nullptr);
        if (tok.size() > 3) g.lift = std::strtof(tok[3].c_str(), nullptr);
        return;
    }
    if (tok[0] == "asset-alias") {
        if (tok.size() < 3) {
            LOGW("23.1.3-weapon-attrs: line %d asset-alias needs <path> <real path>", line_no);
            return;
        }
        g_asset_alias[tok[1]] = {tok[2], tok.size() > 3 ? tok[3] : std::string()};
        return;
    }
    if (tok[0] == "trace-loads") {
        g_trace_loads = true;
        return;
    }
    if (tok[0] == "trace-weapons") {
        g_trace_weapons = true;
        return;
    }
    if (tok[0] == "anims") {
        for (size_t i = 1; i < tok.size(); ++i) g_anims.insert(tok[i]);
        return;
    }
    if (tok[0] == "class-info") {
        for (size_t i = 1; i < tok.size(); ++i) g_class_info.push_back(tok[i]);
        return;
    }
    if (tok[0] == "probe-balance") {
        if (tok.size() >= 3) {
            g_probe_a = tok[1];
            g_probe_b = tok[2];
            for (size_t i = 3; i < tok.size(); ++i) g_probe_skip.insert(tok[i]);
        }
        return;
    }
    if (tok[0] == "rocket-jump") {
        for (size_t i = 1; i < tok.size(); ++i) g_rocket_jump.insert(tok[i]);
        return;
    }
    if (tok[0] == "rocket-dump") {
        for (size_t i = 1; i < tok.size(); ++i) g_rocket_dump.insert(tok[i]);
        return;
    }
    if (tok[0] == "rocket-camera") {
        const std::vector<std::string> v = tok.size() >= 3 ? split(tok[2], ",") : std::vector<std::string>();
        if (v.size() != 3) {
            LOGW("23.1.3-weapon-attrs: line %d rocket-camera needs <num> x,y,z", line_no);
            return;
        }
        g_rocket_camera[tok[1]] = {std::strtof(v[0].c_str(), nullptr), std::strtof(v[1].c_str(), nullptr),
                                   std::strtof(v[2].c_str(), nullptr)};
        return;
    }
    if (tok[0] == "rocket-set") {
        if (tok.size() < 3) {
            LOGW("23.1.3-weapon-attrs: line %d rocket-set needs <num> Comp.field=value", line_no);
            return;
        }
        for (size_t i = 2; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos || eq == 0) {
                LOGW("23.1.3-weapon-attrs: line %d bad assignment '%s'", line_no, tok[i].c_str());
                continue;
            }
            g_rocket_set[tok[1]].push_back({tok[i].substr(0, eq), tok[i].substr(eq + 1)});
        }
        return;
    }
    if (tok.size() < 3) {
        LOGW("23.1.3-weapon-attrs: line %d ignored (too short)", line_no);
        return;
    }
    Rule& rule = g_rules[tok[0]];
    const std::string& op = tok[1];
    if (op == "icons+" || op == "icons-") {
        for (size_t i = 2; i < tok.size(); ++i) {
            for (const std::string& name : split(tok[i], ",")) {
                const int32_t v = effect_value(name);
                if (v < 0) {
                    LOGW("23.1.3-weapon-attrs: line %d unknown attribute '%s'", line_no,
                         name.c_str());
                    continue;
                }
                (op == "icons+" ? rule.add : rule.remove).push_back(v);
            }
        }
    } else if (op == "anims-from") {
        rule.anims_from = tok[2];
    } else if (op == "child-from") {
        if (tok.size() < 4) {
            LOGW("23.1.3-weapon-attrs: line %d child-from needs <donor> <path>", line_no);
            return;
        }
        ChildFrom c;
        c.donor = tok[2];
        c.path = tok[3];
        if (tok.size() > 4 && tok[4] != ".") c.parent = tok[4];
        if (tok.size() > 5) std::sscanf(tok[5].c_str(), "%f,%f,%f", &c.x, &c.y, &c.z);
        rule.child_from.push_back(c);
    } else if (op == "balance-from") {
        rule.balance_from = tok[2];
    } else if (op == "damage-from") {
        rule.damage_from = tok[2];
    } else if (op == "damage-mult") {
        const float v = std::strtof(tok[2].c_str(), nullptr);
        if (v > 0.0f && v <= 1000.0f) rule.damage_mult = v;
        else LOGW("23.1.3-weapon-attrs: line %d bad damage-mult '%s'", line_no, tok[2].c_str());
    } else if (op == "mobility-set") {
        const float spd = tok.size() > 3 ? std::strtof(tok[3].c_str(), nullptr) : 0.0f;
        if (spd > 0.0f && spd <= 5.0f) {
            rule.mobility_num = static_cast<int32_t>(std::strtol(tok[2].c_str(), nullptr, 10));
            rule.mobility_speed = spd;
        } else {
            LOGW("23.1.3-weapon-attrs: line %d mobility-set needs <number> <speed>", line_no);
        }
    } else if (op == "firerate-set") {
        rule.firerate_num = static_cast<int32_t>(std::strtol(tok[2].c_str(), nullptr, 10));
    } else if (op == "firerate-from") {
        rule.firerate_from = tok[2];
    } else if (op == "mobility-from") {
        rule.mobility_from = tok[2];
    } else if (op == "ground-effect-from") {
        rule.ground_from = tok[2];
    } else if (op == "rename") {
        for (size_t i = 2; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos || eq == 0 || eq + 1 >= tok[i].size()) continue;
            rule.rename.push_back({tok[i].substr(0, eq), tok[i].substr(eq + 1)});
        }
    } else if (op == "anim-speed") {
        for (size_t i = 2; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos || eq == 0 || eq + 1 >= tok[i].size()) continue;
            rule.anim_speed.push_back({tok[i].substr(0, eq), tok[i].substr(eq + 1)});
        }
    } else if (op == "set" || op == "record-set" || op == "prefab-set") {
        for (size_t i = 2; i < tok.size(); ++i) {
            const size_t eq = tok[i].find('=');
            if (eq == std::string::npos || eq == 0) {
                LOGW("23.1.3-weapon-attrs: line %d bad assignment '%s'", line_no,
                     tok[i].c_str());
                continue;
            }
            (op == "set" ? rule.set : op == "record-set" ? rule.record_set : rule.prefab_set)
                .push_back({tok[i].substr(0, eq), tok[i].substr(eq + 1)});
        }
    } else {
        LOGW("23.1.3-weapon-attrs: line %d unknown op '%s'", line_no, op.c_str());
    }
}

inline void load_table() {
    if (g_loaded) return;
    g_loaded = true;
    std::string text;
    const char* source = "built-in default";
    // Only the owner's builds read the file: a player could edit it to cheat.
    if (FILE* f = REDUX_GRANTS ? std::fopen(kTablePath, "rb") : nullptr) {
        char buf[4096];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        std::fclose(f);
        source = kTablePath;
    } else {
        text = kDefaultTable;
    }
    int line_no = 0;
    for (const std::string& line : split(text, "\n")) parse_line(line, ++line_no);
    LOGI("23.1.3-weapon-attrs: table from %s: %zu weapon rule(s), %zu dump target(s), "
         "%zu rocket dump(s), %zu rocket rule(s)",
         source, g_rules.size(), g_dump.size(), g_rocket_dump.size(), g_rocket_set.size());
}

// ------------------------------------------------------- IL2CPP extras

using ClassGetFieldsFn = void* (*)(void* klass, void** iter);
using FieldGetNameFn = const char* (*)(void* field);
using FieldGetOffsetFn = size_t (*)(void* field);
using FieldGetTypeFn = const void* (*)(void* field);
using FieldGetFlagsFn = int (*)(void* field);
using TypeGetTypeFn = int (*)(const void* type);
using ArrayNewSpecificFn = void* (*)(void* array_class, uintptr_t length);
using WbarrierSetFieldFn = void (*)(void* obj, void** target, void* value);

inline ClassGetFieldsFn g_class_get_fields = nullptr;
inline FieldGetNameFn g_field_get_name = nullptr;
inline FieldGetOffsetFn g_field_get_offset = nullptr;
inline FieldGetTypeFn g_field_get_type = nullptr;
inline FieldGetFlagsFn g_field_get_flags = nullptr;
inline TypeGetTypeFn g_type_get_type = nullptr;
inline ArrayNewSpecificFn g_array_new_specific = nullptr;
inline WbarrierSetFieldFn g_wbarrier_set_field = nullptr;
inline void* (*g_class_get_parent)(void* klass) = nullptr;
inline void* (*g_class_from_type)(const void* type) = nullptr;
inline bool (*g_class_is_enum)(const void* klass) = nullptr;
inline char* (*g_type_get_name)(const void* type) = nullptr;
inline void (*g_il2cpp_free)(void* ptr) = nullptr;
inline const char* (*g_class_get_namespace)(void* klass) = nullptr;
inline const char* (*g_method_get_name)(void* method) = nullptr;
inline uint32_t (*g_method_get_param_count)(void* method) = nullptr;
inline const void* (*g_method_get_param)(void* method, uint32_t index) = nullptr;
inline const void* (*g_method_get_return_type)(void* method) = nullptr;
inline uint32_t (*g_method_get_flags)(void* method, uint32_t* iflags) = nullptr;

constexpr int kTypeBoolean = 0x02;
constexpr int kTypeI4 = 0x08;
constexpr int kTypeR4 = 0x0c;
constexpr int kTypeString = 0x0e;
constexpr int kFieldStatic = 0x10;

template <typename Fn>
inline void bind_sym(void* lib, Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(dlsym(lib, name));
}

inline bool resolve_extras() {
    void* lib = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
    if (lib == nullptr) return false;
    bind_sym(lib, g_class_get_fields, "il2cpp_class_get_fields");
    bind_sym(lib, g_field_get_name, "il2cpp_field_get_name");
    bind_sym(lib, g_field_get_offset, "il2cpp_field_get_offset");
    bind_sym(lib, g_field_get_type, "il2cpp_field_get_type");
    bind_sym(lib, g_field_get_flags, "il2cpp_field_get_flags");
    bind_sym(lib, g_type_get_type, "il2cpp_type_get_type");
    bind_sym(lib, g_array_new_specific, "il2cpp_array_new_specific");
    bind_sym(lib, g_wbarrier_set_field, "il2cpp_gc_wbarrier_set_field");
    bind_sym(lib, g_class_get_parent, "il2cpp_class_get_parent");
    bind_sym(lib, g_class_from_type, "il2cpp_class_from_type");
    bind_sym(lib, g_class_is_enum, "il2cpp_class_is_enum");
    bind_sym(lib, g_type_get_name, "il2cpp_type_get_name");
    bind_sym(lib, g_il2cpp_free, "il2cpp_free");
    bind_sym(lib, g_class_get_namespace, "il2cpp_class_get_namespace");
    bind_sym(lib, g_method_get_name, "il2cpp_method_get_name");
    bind_sym(lib, g_method_get_param_count, "il2cpp_method_get_param_count");
    bind_sym(lib, g_method_get_param, "il2cpp_method_get_param");
    bind_sym(lib, g_method_get_return_type, "il2cpp_method_get_return_type");
    bind_sym(lib, g_method_get_flags, "il2cpp_method_get_flags");
    return g_class_get_fields && g_field_get_name && g_field_get_offset &&
           g_field_get_type && g_field_get_flags && g_type_get_type &&
           g_array_new_specific;
}

inline std::string class_ns(void* klass) {
    const char* ns = klass != nullptr && g_class_get_namespace != nullptr
                         ? g_class_get_namespace(klass) : nullptr;
    return ns != nullptr ? ns : "";
}
inline std::string class_nm(void* klass) {
    const char* n = klass != nullptr && il2cpp::class_get_name != nullptr
                        ? il2cpp::class_get_name(klass) : nullptr;
    return n != nullptr ? n : "?";
}
inline bool is_engine(void* klass) {
    const std::string ns = class_ns(klass);
    return ns.rfind("UnityEngine", 0) == 0 || ns.rfind("System", 0) == 0;
}
inline std::string type_text(const void* type) {
    if (g_type_get_name == nullptr || type == nullptr) return "?";
    char* n = g_type_get_name(type);
    std::string s = n != nullptr ? n : "?";
    if (n != nullptr && g_il2cpp_free != nullptr) g_il2cpp_free(n);
    return s;
}

struct ScalarField {
    size_t offset = 0;
    int kind = 0;  // kTypeBoolean / kTypeI4 / kTypeR4 / kTypeString
};

struct FieldMap {
    std::unordered_map<std::string, ScalarField> by_name;
    std::vector<std::string> order;
};

// Instance bool/int/float/string fields declared on a class, by name. Every
// attribute field is declared on WeaponSounds / ItemRecord themselves, so
// inherited fields are not needed.
inline FieldMap g_sounds_fields;
inline FieldMap g_record_fields;

inline void index_fields(void* klass, FieldMap& out, const char* label) {
    if (!out.by_name.empty() || klass == nullptr) return;
    void* iter = nullptr;
    while (void* f = g_class_get_fields(klass, &iter)) {
        if ((g_field_get_flags(f) & kFieldStatic) != 0) continue;
        int kind = g_type_get_type(g_field_get_type(f));
        // int-backed enums (e.g. the poison/burn/bleed kind) read and write as I4
        if (kind == 0x11 && g_class_from_type != nullptr && g_class_is_enum != nullptr) {
            void* ek = g_class_from_type(g_field_get_type(f));
            if (ek != nullptr && g_class_is_enum(ek)) kind = kTypeI4;
        }
        if (kind != kTypeBoolean && kind != kTypeI4 && kind != kTypeR4 && kind != kTypeString) {
            continue;
        }
        const char* name = g_field_get_name(f);
        if (name == nullptr) continue;
        out.by_name[name] = {g_field_get_offset(f), kind};
        out.order.push_back(name);
    }
    LOGI("23.1.3-weapon-attrs: %s has %zu bool/int/float/string fields", label,
         out.by_name.size());
}

inline std::string field_text(void* obj, const ScalarField& sf) {
    char buf[48];
    const char* p = static_cast<const char*>(obj) + sf.offset;
    if (sf.kind == kTypeString) {
        void* s = *reinterpret_cast<void* const*>(p);
        return s != nullptr ? "\"" + il2cpp::to_utf8(s, 64u) + "\"" : "null";
    }
    if (sf.kind == kTypeBoolean) return *reinterpret_cast<const bool*>(p) ? "true" : "false";
    if (sf.kind == kTypeI4) {
        std::snprintf(buf, sizeof(buf), "%d", *reinterpret_cast<const int32_t*>(p));
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%g", *reinterpret_cast<const float*>(p));
    return buf;
}

inline bool write_field(void* obj, const ScalarField& sf, const std::string& text) {
    char* p = static_cast<char*>(obj) + sf.offset;
    char* end = nullptr;
    if (sf.kind == kTypeString) {
        void* s = text == "null" ? nullptr : il2cpp::string_new(text.c_str());
        if (text != "null" && s == nullptr) return false;
        if (g_wbarrier_set_field != nullptr) {
            g_wbarrier_set_field(obj, reinterpret_cast<void**>(p), s);
        } else {
            *reinterpret_cast<void**>(p) = s;
        }
        return true;
    }
    if (sf.kind == kTypeBoolean) {
        if (text == "true" || text == "1") {
            *reinterpret_cast<bool*>(p) = true;
        } else if (text == "false" || text == "0") {
            *reinterpret_cast<bool*>(p) = false;
        } else {
            return false;
        }
        return true;
    }
    if (sf.kind == kTypeI4) {
        const long v = std::strtol(text.c_str(), &end, 10);
        if (end == text.c_str() || *end != '\0') return false;
        *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>(v);
        return true;
    }
    const float v = std::strtof(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0') return false;
    *reinterpret_cast<float*>(p) = v;
    return true;
}

// ------------------------------------------------- List<enum> mutation
// List<T>: _items (T[]) +0x10, _size +0x18, _version +0x1C.
// Il2CppArray: max_length +0x18, data +0x20 (enum elements are int32).

inline int32_t* list_data(void* items) {
    return reinterpret_cast<int32_t*>(static_cast<char*>(items) + 0x20);
}

inline std::string list_text(void* list) {
    if (list == nullptr) return "<null>";
    void* items = *reinterpret_cast<void**>(static_cast<char*>(list) + 0x10);
    const int32_t size = *reinterpret_cast<int32_t*>(static_cast<char*>(list) + 0x18);
    std::string out;
    for (int32_t i = 0; items != nullptr && i < size; ++i) {
        if (!out.empty()) out += ",";
        out += effect_name(list_data(items)[i]);
    }
    return out.empty() ? "<empty>" : out;
}

inline bool apply_icons(void* list, const Rule& rule) {
    if (list == nullptr || (rule.add.empty() && rule.remove.empty())) return false;
    auto* lp = static_cast<char*>(list);
    void* items = *reinterpret_cast<void**>(lp + 0x10);
    const int32_t size = *reinterpret_cast<int32_t*>(lp + 0x18);
    if (items == nullptr || size < 0) return false;
    const std::vector<int32_t> values(list_data(items), list_data(items) + size);
    std::vector<int32_t> next;
    for (int32_t v : values) {
        bool drop = false;
        for (int32_t r : rule.remove) drop |= (r == v);
        if (!drop) next.push_back(v);
    }
    for (int32_t a : rule.add) {
        bool have = false;
        for (int32_t v : next) have |= (v == a);
        if (!have) next.push_back(a);
    }
    if (next == values) return false;
    const uintptr_t capacity = *reinterpret_cast<uintptr_t*>(static_cast<char*>(items) + 0x18);
    if (next.size() > capacity) {
        void* klass =
            il2cpp::object_get_class != nullptr ? il2cpp::object_get_class(items) : nullptr;
        void* grown = klass != nullptr ? g_array_new_specific(klass, next.size()) : nullptr;
        if (grown == nullptr) return false;
        if (g_wbarrier_set_field != nullptr) {
            g_wbarrier_set_field(list, reinterpret_cast<void**>(lp + 0x10), grown);
        } else {
            *reinterpret_cast<void**>(lp + 0x10) = grown;
        }
        items = grown;
    }
    for (size_t i = 0; i < next.size(); ++i) list_data(items)[i] = next[i];
    *reinterpret_cast<int32_t*>(lp + 0x18) = static_cast<int32_t>(next.size());
    *reinterpret_cast<int32_t*>(lp + 0x1C) += 1;  // _version: invalidate enumerators
    return true;
}

inline std::string record_tag(void* record) {
    if (record == nullptr) return std::string();
    void* s = *reinterpret_cast<void**>(static_cast<char*>(record) + kRecordTagOffset);
    return s != nullptr ? il2cpp::to_utf8(s, 64u) : std::string();
}

// ------------------------------------------------------------------ hooks

using AwakeFn = void (*)(void* self, void* method);
using GetRecordFn = void* (*)(void* self, void* method);
using GetEffectsFn = void* (*)(void* self, void* method);
using RecordByTagFn = void* (*)(void* tag, void* method);
inline RecordByTagFn g_record_by_tag = nullptr;
inline std::unordered_set<std::string> g_records_done;
inline AwakeFn g_orig_awake = nullptr;
inline GetRecordFn g_get_record = nullptr;
inline GetEffectsFn g_orig_effects = nullptr;
inline std::unordered_set<void*> g_patched_lists;
inline std::unordered_set<std::string> g_dumped;

// The armory info panel reads ItemRecord.inShopEffects directly (the getter is
// inlined there), so the record's own list is patched as soon as the item
// database can answer the tag lookup. Retried on later calls until it can.
// Applies `assigns` to obj using the field map; logs every change.
inline void apply_assigns(void* obj, FieldMap& fields, const std::vector<Assign>& assigns,
                          const std::string& tag, const char* where) {
    for (const Assign& a : assigns) {
        const auto f = fields.by_name.find(a.field);
        if (f == fields.by_name.end()) {
            LOGW("23.1.3-weapon-attrs: %s: no %s field '%s'", tag.c_str(), where,
                 a.field.c_str());
            continue;
        }
        const std::string before = field_text(obj, f->second);
        if (!write_field(obj, f->second, a.value)) {
            LOGW("23.1.3-weapon-attrs: %s: bad value '%s' for %s.%s", tag.c_str(),
                 a.value.c_str(), where, a.field.c_str());
            continue;
        }
        LOGI("23.1.3-weapon-attrs: %s %s.%s %s -> %s", tag.c_str(), where, a.field.c_str(),
             before.c_str(), field_text(obj, f->second).c_str());
    }
}

inline void dump_fields(void* obj, FieldMap& fields, const std::string& tag, const char* where) {
    std::string line;
    for (const std::string& name : fields.order) {
        const std::string piece = name + "=" + field_text(obj, fields.by_name[name]) + " ";
        if (line.size() + piece.size() > 700) {
            LOGI("23.1.3-weapon-attrs: DUMP %s %s %s", tag.c_str(), where, line.c_str());
            line.clear();
        }
        line += piece;
    }
    if (!line.empty()) LOGI("23.1.3-weapon-attrs: DUMP %s %s %s", tag.c_str(), where, line.c_str());
}

// ------------------------------------------------ balance index remap
// ItemRecord ammo getters ask BalanceController by the record's _index (+0xD0),
// e.g. get_AmmoInClipWithoutEffects -> 0x4719E1C. A weapon without balance ammo
// (a melee sword) gets 0 and every shot-melee swing says "out of ammo". The
// hooks below answer those lookups for the mapped index with the donor's index.
constexpr size_t kRecordIndexOffset = 0xD0u;
inline std::unordered_map<int32_t, int32_t> g_index_remap;
inline std::unordered_map<int32_t, int32_t> g_mobility_remap;
inline std::unordered_set<std::string> g_mobility_done;
inline std::unordered_set<std::string> g_remap_done;

inline void* record_for(const std::string& tag) {
    if (g_record_by_tag == nullptr || il2cpp::string_new == nullptr) return nullptr;
    void* s = il2cpp::string_new(tag.c_str());
    return s != nullptr ? g_record_by_tag(s, nullptr) : nullptr;
}

constexpr size_t kRecordPrefabOffset = 0xC8u;  // ItemRecord._prefabName
inline std::unordered_map<std::string, std::string> g_prefab_remap;
inline std::unordered_set<std::string> g_ground_done;
inline std::mutex g_prefab_mutex;

inline std::string record_prefab(void* rec) {
    void* s = rec != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(rec) + kRecordPrefabOffset)
                             : nullptr;
    return s != nullptr ? il2cpp::to_utf8(s, 64u) : std::string();
}

inline void build_remaps() {
    for (const auto& kv : g_rules) {
        if (kv.second.ground_from.empty() || g_ground_done.count(kv.first) != 0) continue;
        const std::string from = record_prefab(record_for(kv.first));
        const std::string to = record_prefab(record_for(kv.second.ground_from));
        if (from.empty() || to.empty()) continue;
        g_ground_done.insert(kv.first);
        {
            std::lock_guard<std::mutex> lock(g_prefab_mutex);
            g_prefab_remap[from] = to;
        }
        LOGI("23.1.3-weapon-attrs: %s on-ground effect from %s (%s -> %s)", kv.first.c_str(),
             kv.second.ground_from.c_str(), from.c_str(), to.c_str());
    }
    for (const auto& kv : g_rules) {
        if (kv.second.balance_from.empty() || g_remap_done.count(kv.first) != 0) continue;
        void* rec = record_for(kv.first);
        void* donor = record_for(kv.second.balance_from);
        if (rec == nullptr || donor == nullptr) continue;
        g_remap_done.insert(kv.first);
        const int32_t from = *reinterpret_cast<int32_t*>(static_cast<char*>(rec) + kRecordIndexOffset);
        const int32_t to = *reinterpret_cast<int32_t*>(static_cast<char*>(donor) + kRecordIndexOffset);
        g_index_remap[from] = to;
        LOGI("23.1.3-weapon-attrs: %s balance ammo from %s (index %d -> %d)", kv.first.c_str(),
             kv.second.balance_from.c_str(), from, to);
    }
}

using BalanceIntFn = int32_t (*)(int32_t index, void* method);
struct BalanceHook {
    const char* name;
    uintptr_t rva;
    BalanceIntFn orig;
};
inline BalanceHook g_balance[4] = {
    {"丞七丙丞丂不东业世", 0x4719E1Cu, nullptr},  // clip size
    {"丞不丕丕上丂七丟专", 0x471A498u, nullptr},  // max ammo
    {"丑专丟丞东丐丙丁七", 0x47199C0u, nullptr},  // initial ammo
    {"丙七丙七不丛下丌万", 0x471A338u, nullptr},  // initial ammo (second source)
};

template <int I>
int32_t balance_hook(int32_t index, void* method) {
    const auto it = g_index_remap.find(index);
    const int32_t use = it != g_index_remap.end() ? it->second : index;
    return g_balance[I].orig != nullptr ? g_balance[I].orig(use, method) : 0;
}

inline void patch_prefab(const std::string& tag, const Rule& rule);

inline void build_mobility_remaps() {
    for (const auto& kv : g_rules) {
        if (kv.second.mobility_from.empty() || g_mobility_done.count(kv.first) != 0) continue;
        void* rec = record_for(kv.first);
        void* donor = record_for(kv.second.mobility_from);
        if (rec == nullptr || donor == nullptr) continue;
        g_mobility_done.insert(kv.first);
        const int32_t from = *reinterpret_cast<int32_t*>(static_cast<char*>(rec) + kRecordIndexOffset);
        const int32_t to = *reinterpret_cast<int32_t*>(static_cast<char*>(donor) + kRecordIndexOffset);
        g_mobility_remap[from] = to;
        LOGI("23.1.3-weapon-attrs: %s mobility from %s (index %d -> %d)", kv.first.c_str(),
             kv.second.mobility_from.c_str(), from, to);
    }
}

// Mobility per item index (probe 2026-12-05: jet_spear 65 / 1.1, double_cashback
// 100 / 1.3): the armory number and the speed multiplier.
using BalanceFloatFn = float (*)(int32_t index, void* method);
inline BalanceIntFn g_orig_mobility_num = nullptr;
inline BalanceFloatFn g_orig_mobility_speed = nullptr;
inline int32_t mobility_index(int32_t index) {
    const auto it = g_mobility_remap.find(index);
    return it != g_mobility_remap.end() ? it->second : index;
}
// Values given outright (v11.23), by item index.
struct StatValue { float damage_mult = 1.0f; int32_t mobility_num = -1; float mobility_speed = 0.0f; int32_t firerate_num = -1; bool logged = false; };
inline std::unordered_map<int32_t, StatValue> g_stat_values;
inline std::unordered_set<std::string> g_stat_values_done;
inline void build_stat_values() {
    for (const auto& kv : g_rules) {
        if ((kv.second.damage_mult == 1.0f && kv.second.mobility_speed <= 0.0f && kv.second.firerate_num < 0) ||
            g_stat_values_done.count(kv.first) != 0) continue;
        void* rec = record_for(kv.first);
        if (rec == nullptr) continue;
        g_stat_values_done.insert(kv.first);
        const int32_t index = *reinterpret_cast<int32_t*>(static_cast<char*>(rec) + kRecordIndexOffset);
        StatValue& v = g_stat_values[index];
        v.damage_mult = kv.second.damage_mult;
        v.mobility_num = kv.second.mobility_num;
        v.mobility_speed = kv.second.mobility_speed;
        v.firerate_num = kv.second.firerate_num;
        LOGI("23.1.3-weapon-attrs: %s (index %d) damage x%g mobility %d speed %g", kv.first.c_str(),
             index, v.damage_mult, v.mobility_num, v.mobility_speed);
    }
}
inline StatValue* stat_value(int32_t index) {
    const auto it = g_stat_values.find(index);
    return it != g_stat_values.end() ? &it->second : nullptr;
}
inline int32_t mobility_num_hook(int32_t index, void* method) {
    if (const StatValue* v = stat_value(index); v != nullptr && v->mobility_speed > 0.0f) return v->mobility_num;
    return g_orig_mobility_num != nullptr ? g_orig_mobility_num(mobility_index(index), method) : 0;
}
inline float mobility_speed_hook(int32_t index, void* method) {
    if (const StatValue* v = stat_value(index); v != nullptr && v->mobility_speed > 0.0f) return v->mobility_speed;
    return g_orig_mobility_speed != nullptr ? g_orig_mobility_speed(mobility_index(index), method)
                                            : 1.0f;
}

// Damage coefficient and armory fire rate per item index (v11.20).
struct StatRemap {
    const char* what;
    std::string Rule::*from;
    std::unordered_map<int32_t, int32_t> map;
    std::unordered_set<std::string> done;
};
inline StatRemap g_damage_remap{"damage", &Rule::damage_from, {}, {}};
inline StatRemap g_firerate_remap{"fire rate number", &Rule::firerate_from, {}, {}};
inline BalanceFloatFn g_orig_damage_coef = nullptr;
inline BalanceIntFn g_orig_firerate_num = nullptr;
inline void build_stat_remap(StatRemap& r) {
    for (const auto& kv : g_rules) {
        const std::string& donor_tag = kv.second.*(r.from);
        if (donor_tag.empty() || r.done.count(kv.first) != 0) continue;
        void* rec = record_for(kv.first);
        void* donor = record_for(donor_tag);
        if (rec == nullptr || donor == nullptr) continue;
        r.done.insert(kv.first);
        const int32_t from = *reinterpret_cast<int32_t*>(static_cast<char*>(rec) + kRecordIndexOffset);
        const int32_t to = *reinterpret_cast<int32_t*>(static_cast<char*>(donor) + kRecordIndexOffset);
        r.map[from] = to;
        LOGI("23.1.3-weapon-attrs: %s %s from %s (index %d -> %d)", kv.first.c_str(), r.what,
             donor_tag.c_str(), from, to);
    }
}
inline int32_t stat_index(const StatRemap& r, int32_t index) {
    const auto it = r.map.find(index);
    return it != r.map.end() ? it->second : index;
}
inline float damage_coef_hook(int32_t index, void* method) {
    const float coef = g_orig_damage_coef != nullptr
                           ? g_orig_damage_coef(stat_index(g_damage_remap, index), method) : 1.0f;
    StatValue* v = stat_value(index);
    if (v == nullptr || v->damage_mult == 1.0f) return coef;
    if (!v->logged) {
        v->logged = true;
        LOGI("23.1.3-weapon-attrs: index %d damage coefficient %g -> %g", index, coef, coef * v->damage_mult);
    }
    return coef * v->damage_mult;
}
inline int32_t firerate_num_hook(int32_t index, void* method) {
    if (const StatValue* v = stat_value(index); v != nullptr && v->firerate_num >= 0) return v->firerate_num;
    return g_orig_firerate_num != nullptr
               ? g_orig_firerate_num(stat_index(g_firerate_remap, index), method) : 0;
}

// ------------------------------------------- gadget card icons ("%<gadgetId>")
// The gadget registry 东不万专下丐下一丝 keeps a static Dictionary<string, gadget
// info 丞丏丂下丗丘业丆万>; the info's effect list (+0x58) feeds the armory card.
// Dictionary<string, ref>: entries +0x18, count +0x20; Entry = {hash, next,
// key, value} = 0x18 bytes, array data at +0x20.
constexpr size_t kGadgetEffectsOffset = 0x58u;
inline std::unordered_set<std::string> g_gadgets_done;
inline bool g_gadget_keys_logged = false;

inline void* gadget_registry() {
    static void* field = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        void* k = il2cpp::find_class("", "东不万专下丐下一丝");
        field = k != nullptr && il2cpp::class_get_field_from_name != nullptr
                    ? il2cpp::class_get_field_from_name(k, "丕业丂丁丆丂丘万东")
                    : nullptr;
        if (field == nullptr || g_field_get_flags == nullptr ||
            (g_field_get_flags(field) & kFieldStatic) == 0) {
            LOGW("23.1.3-weapon-attrs: gadget registry field unavailable (%p)", field);
            field = nullptr;
        }
    }
    if (field == nullptr || il2cpp::field_static_get_value == nullptr) return nullptr;
    void* dict = nullptr;
    il2cpp::field_static_get_value(field, &dict);
    return dict;
}

inline void patch_gadgets() {
    bool pending = false;
    for (const auto& kv : g_rules) {
        if (kv.first[0] == '%' && g_gadgets_done.count(kv.first) == 0) pending = true;
    }
    if (!pending) return;
    void* dict = gadget_registry();
    if (dict == nullptr) return;
    auto* d = static_cast<char*>(dict);
    void* entries = *reinterpret_cast<void**>(d + 0x18);
    const int32_t count = *reinterpret_cast<int32_t*>(d + 0x20);
    if (entries == nullptr || count <= 0) return;
    const uintptr_t cap = *reinterpret_cast<uintptr_t*>(static_cast<char*>(entries) + 0x18);
    std::string keys;
    for (int32_t i = 0; i < count && static_cast<uintptr_t>(i) < cap; ++i) {
        char* e = static_cast<char*>(entries) + 0x20 + static_cast<size_t>(i) * 0x18u;
        if (*reinterpret_cast<int32_t*>(e) < 0) continue;  // free slot
        void* key = *reinterpret_cast<void**>(e + 0x8);
        void* info = *reinterpret_cast<void**>(e + 0x10);
        if (key == nullptr || info == nullptr) continue;
        const std::string id = il2cpp::to_utf8(key, 64u);
        if (!g_gadget_keys_logged) keys += id + " ";
        const auto it = g_rules.find("%" + id);
        if (it == g_rules.end() || g_gadgets_done.count(it->first) != 0) continue;
        g_gadgets_done.insert(it->first);
        void* list = *reinterpret_cast<void**>(static_cast<char*>(info) + kGadgetEffectsOffset);
        const std::string before = list_text(list);
        apply_icons(list, it->second);
        LOGI("23.1.3-weapon-attrs: gadget %s card icons %s -> %s", id.c_str(), before.c_str(),
             list_text(list).c_str());
    }
    if (!g_gadget_keys_logged) {
        g_gadget_keys_logged = true;
        for (size_t at = 0; at < keys.size(); at += 700) {
            LOGI("23.1.3-weapon-attrs: gadget ids %s", keys.substr(at, 700).c_str());
        }
    }
}

inline void patch_records() {
    patch_gadgets();
    build_stat_remap(g_damage_remap);
    build_stat_remap(g_firerate_remap);
    build_mobility_remaps();
    build_stat_values();
    build_remaps();
    for (const auto& kv : g_rules) patch_prefab(kv.first, kv.second);
    if (g_record_by_tag == nullptr || il2cpp::string_new == nullptr) return;
    for (const auto& kv : g_rules) {
        if (g_records_done.count(kv.first) != 0) continue;
        if (kv.first[0] == '@' || kv.first[0] == '%' || (kv.second.add.empty() && kv.second.remove.empty() && kv.second.record_set.empty())) {
            g_records_done.insert(kv.first);
            continue;
        }
        void* tag = il2cpp::string_new(kv.first.c_str());
        void* record = tag != nullptr ? g_record_by_tag(tag, nullptr) : nullptr;
        if (record == nullptr) continue;
        g_records_done.insert(kv.first);
        if (!kv.second.record_set.empty() && il2cpp::object_get_class != nullptr) {
            index_fields(il2cpp::object_get_class(record), g_record_fields, "ItemRecord");
            apply_assigns(record, g_record_fields, kv.second.record_set, kv.first, "record");
        }
        void* list = *reinterpret_cast<void**>(static_cast<char*>(record) + kRecordEffectsOffset);
        if (list == nullptr || g_patched_lists.count(list) != 0) continue;
        g_patched_lists.insert(list);
        if (apply_icons(list, kv.second)) {
            LOGI("23.1.3-weapon-attrs: %s shop icons -> %s", kv.first.c_str(),
                 list_text(list).c_str());
        }
    }
}

inline void* effects_hook(void* self, void* method) {
    void* list = g_orig_effects != nullptr ? g_orig_effects(self, method) : nullptr;
    if (self == nullptr || list == nullptr) return list;
    load_table();
    patch_records();
    if (g_rules.empty() || g_patched_lists.count(list) != 0) return list;
    const std::string tag = record_tag(self);
    const auto it = g_rules.find(tag);
    if (it == g_rules.end()) return list;
    g_patched_lists.insert(list);
    if (apply_icons(list, it->second)) {
        LOGI("23.1.3-weapon-attrs: %s shop icons -> %s", tag.c_str(), list_text(list).c_str());
    }
    return list;
}

inline void dump_weapon(void* self, const std::string& tag, void* sounds_list) {
    LOGI("23.1.3-weapon-attrs: DUMP %s icons=%s", tag.c_str(), list_text(sounds_list).c_str());
    dump_fields(self, g_sounds_fields, tag, "sounds");
    void* record = g_get_record != nullptr ? g_get_record(self, nullptr) : nullptr;
    if (record != nullptr && il2cpp::object_get_class != nullptr) {
        index_fields(il2cpp::object_get_class(record), g_record_fields, "ItemRecord");
        dump_fields(record, g_record_fields, tag, "record");
    }
}

// ------------------------------------------- animation diagnostics (read-only)
// WeaponSounds keeps its legacy Animation at +0x678. Unity managed wrappers
// are called directly on the main thread (Awake), exactly as game code does.
constexpr size_t kSoundsAnimationOffset = 0x678u;
constexpr uintptr_t kAnimStateCountRva = 0x25D6F84u;   // Animation.GetStateCount
constexpr uintptr_t kAnimStateAtRva = 0x25D6F40u;      // Animation.GetStateAtIndex
constexpr uintptr_t kStateNameRva = 0x25D73E0u;        // AnimationState.get_name
constexpr uintptr_t kStateLengthRva = 0x25D7360u;      // AnimationState.get_length
constexpr uintptr_t kGetTransformRva = 0x4436F18u;     // Component.get_transform
constexpr uintptr_t kChildCountRva = 0x44443E8u;       // Transform.get_childCount
constexpr uintptr_t kGetChildRva = 0x4444858u;         // Transform.GetChild
constexpr uintptr_t kObjectNameRva = 0x4409188u;       // Object.get_name
constexpr uintptr_t kInChildrenRva = 0x44370E0u;  // Component.GetComponentInChildren(Type,bool)
constexpr uintptr_t kGoComponentsInChildrenRva = 0x442152Cu;  // GameObject.GetComponentsInChildren(Type,bool)
inline void* g_animation_type = nullptr;  // System.Type of UnityEngine.Animation (cached)
inline uintptr_t g_base = 0u;
inline std::unordered_set<std::string> g_anims_done;

template <typename Fn>
inline Fn at(uintptr_t rva) {
    return reinterpret_cast<Fn>(g_base + rva);
}

inline std::string obj_name(void* obj) {
    if (obj == nullptr) return "<null>";
    void* s = at<void* (*)(void*, void*)>(kObjectNameRva)(obj, nullptr);
    return s != nullptr ? il2cpp::to_utf8(s, 48u) : "?";
}

inline void walk_tree(void* tr, int depth, std::string& out, int& budget) {
    if (tr == nullptr || budget <= 0) return;
    --budget;
    out += std::string(static_cast<size_t>(depth), '.') + obj_name(tr) + " ";
    if (depth >= 4) return;
    const int n = at<int32_t (*)(void*, void*)>(kChildCountRva)(tr, nullptr);
    for (int i = 0; i < n && budget > 0; ++i) {
        walk_tree(at<void* (*)(void*, int32_t, void*)>(kGetChildRva)(tr, i, nullptr), depth + 1,
                  out, budget);
    }
}

// The +0x678 field is still empty at Awake, so the Animation is looked up the
// way Unity would: GetComponentInChildren(typeof(Animation), true).
inline void* find_animation(void* self) {
    void* anim = *reinterpret_cast<void**>(static_cast<char*>(self) + kSoundsAnimationOffset);
    if (anim != nullptr) return anim;
    if (g_animation_type == nullptr && il2cpp::class_get_type != nullptr &&
        il2cpp::type_get_object != nullptr) {
        if (void* klass = il2cpp::find_class("UnityEngine", "Animation")) {
            g_animation_type = il2cpp::type_get_object(il2cpp::class_get_type(klass));
        }
    }
    if (g_animation_type == nullptr) return nullptr;
    return at<void* (*)(void*, void*, bool, void*)>(kInChildrenRva)(self, g_animation_type,
                                                                    true, nullptr);
}

// ------------------------------------------------ animation transplant
constexpr uintptr_t kPrefabByTagRva = 0x1436390u;   // WeaponManager.GetPrefabByTag(string)
constexpr uintptr_t kGoTransformRva = 0x4408260u;   // GameObject.get_transform
constexpr uintptr_t kSetNameRva = 0x4422444u;       // Object.set_name
constexpr uintptr_t kGetClipRva = 0x25D6FC0u;       // Animation.GetClip(string)
constexpr uintptr_t kAddClipRva = 0x25D6CC4u;       // Animation.AddClip(clip, string)

inline void* find_node(void* tr, const std::string& name, int depth) {
    if (tr == nullptr || depth > 6) return nullptr;
    if (obj_name(tr) == name) return tr;
    const int n = at<int32_t (*)(void*, void*)>(kChildCountRva)(tr, nullptr);
    for (int i = 0; i < n; ++i) {
        void* hit = find_node(at<void* (*)(void*, int32_t, void*)>(kGetChildRva)(tr, i, nullptr),
                              name, depth + 1);
        if (hit != nullptr) return hit;
    }
    return nullptr;
}

inline void transplant(void* self, const std::string& tag, const Rule& rule) {
    void* root = at<void* (*)(void*, void*)>(kGetTransformRva)(self, nullptr);
    for (const Assign& r : rule.rename) {
        void* node = find_node(root, r.field, 0);
        if (node == nullptr) {
            LOGW("23.1.3-weapon-attrs: %s rename: no node '%s'", tag.c_str(), r.field.c_str());
            continue;
        }
        at<void (*)(void*, void*, void*)>(kSetNameRva)(node, il2cpp::string_new(r.value.c_str()),
                                                       nullptr);
        LOGI("23.1.3-weapon-attrs: %s rename %s -> %s", tag.c_str(), r.field.c_str(),
             r.value.c_str());
    }
    if (rule.anims_from.empty()) return;
    void* target = find_animation(self);
    void* prefab = at<void* (*)(void*, void*)>(kPrefabByTagRva)(
        il2cpp::string_new(rule.anims_from.c_str()), nullptr);
    void* prefab_tr = prefab != nullptr ? at<void* (*)(void*, void*)>(kGoTransformRva)(prefab, nullptr)
                                        : nullptr;
    void* donor = nullptr;
    if (prefab_tr != nullptr && g_animation_type != nullptr) {
        donor = at<void* (*)(void*, void*, bool, void*)>(kInChildrenRva)(prefab_tr, g_animation_type,
                                                                         true, nullptr);
    }
    if (target == nullptr || donor == nullptr) {
        LOGW("23.1.3-weapon-attrs: %s anims-from %s: target=%p prefab=%p donor=%p; skipped",
             tag.c_str(), rule.anims_from.c_str(), target, prefab, donor);
        return;
    }
    std::string added;
    const int n = at<int32_t (*)(void*, void*)>(kAnimStateCountRva)(donor, nullptr);
    for (int i = 0; i < n && i < 40; ++i) {
        void* st = at<void* (*)(void*, int32_t, void*)>(kAnimStateAtRva)(donor, i, nullptr);
        void* nm = st != nullptr ? at<void* (*)(void*, void*)>(kStateNameRva)(st, nullptr) : nullptr;
        if (nm == nullptr) continue;
        void* clip = at<void* (*)(void*, void*, void*)>(kGetClipRva)(donor, nm, nullptr);
        if (clip == nullptr) continue;
        at<void (*)(void*, void*, void*, void*)>(kAddClipRva)(target, clip, nm, nullptr);
        added += il2cpp::to_utf8(nm, 40u) + " ";
    }
    LOGI("23.1.3-weapon-attrs: %s clips from %s: %s", tag.c_str(), rule.anims_from.c_str(),
         added.empty() ? "<none>" : added.c_str());
}

// ------------------------------------------------ model parts (child-from)
struct PartPos { float x, y, z; };
inline void* (*g_part_go)(void*, void*) = nullptr;                          // Component.get_gameObject
inline void* (*g_part_clone)(void*, void*, bool, void*) = nullptr;         // Object.Instantiate(o, parent, stays)
inline PartPos (*g_part_get_pos)(void*, void*) = nullptr;                  // Transform.get_localPosition
inline void (*g_part_set_pos)(void*, PartPos, void*) = nullptr;
inline bool g_part_bound = false;

inline bool bind_parts() {
    if (!g_part_bound) {
        g_part_bound = true;
        auto bind = [](auto& fn, const char* klass, const char* name, int args) {
            void* m = il2cpp::find_method_info("UnityEngine", klass, name, args);
            if (m != nullptr) fn = reinterpret_cast<std::decay_t<decltype(fn)>>(il2cpp::method_pointer(m));
        };
        bind(g_part_go, "Component", "get_gameObject", 0);
        bind(g_part_get_pos, "Transform", "get_localPosition", 0);
        bind(g_part_set_pos, "Transform", "set_localPosition", 1);
        void* klass = il2cpp::find_class("UnityEngine", "Object");
        void* iter = nullptr;
        while (void* m = klass != nullptr && il2cpp::class_get_methods != nullptr &&
                                 g_method_get_name != nullptr && g_method_get_param_count != nullptr &&
                                 g_method_get_param != nullptr
                             ? il2cpp::class_get_methods(klass, &iter)
                             : nullptr) {
            const char* n = g_method_get_name(m);
            if (n == nullptr || std::strcmp(n, "Instantiate") != 0 || g_method_get_param_count(m) != 3u) continue;
            if (type_text(g_method_get_param(m, 0)) != "UnityEngine.Object" ||
                type_text(g_method_get_param(m, 1)) != "UnityEngine.Transform" ||
                type_text(g_method_get_param(m, 2)) != "System.Boolean") {
                continue;
            }
            g_part_clone = reinterpret_cast<decltype(g_part_clone)>(il2cpp::method_pointer(m));
        }
        LOGI("23.1.3-weapon-attrs: child-from go=%d clone=%d pos=%d", g_part_go != nullptr,
             g_part_clone != nullptr, g_part_get_pos != nullptr && g_part_set_pos != nullptr);
    }
    return g_part_go != nullptr && g_part_clone != nullptr;
}

inline bool part_named(void* tr, const std::string& want) {
    std::string name = obj_name(tr);
    if (name == want) return true;
    for (char& c : name) {
        if (c == ' ') c = '_';
    }
    return name == want;
}

// The shallowest descendant with each name of "A/B/C" in turn.
inline void* find_part(void* root, const std::string& path) {
    for (const std::string& want : split(path, "/")) {
        std::vector<void*> level{root};
        void* hit = nullptr;
        for (int depth = 0; depth < 8 && hit == nullptr && !level.empty(); ++depth) {
            std::vector<void*> next;
            for (void* tr : level) {
                const int n = at<int32_t (*)(void*, void*)>(kChildCountRva)(tr, nullptr);
                for (int i = 0; i < n; ++i) {
                    void* c = at<void* (*)(void*, int32_t, void*)>(kGetChildRva)(tr, i, nullptr);
                    if (c == nullptr) continue;
                    if (part_named(c, want)) { hit = c; break; }
                    next.push_back(c);
                }
                if (hit != nullptr) break;
            }
            level.swap(next);
        }
        if (hit == nullptr) return nullptr;
        root = hit;
    }
    return root;
}

inline void add_parts(void* self, const std::string& tag, const Rule& rule) {
    if (rule.child_from.empty() || !bind_parts()) return;
    void* root = at<void* (*)(void*, void*)>(kGetTransformRva)(self, nullptr);
    for (size_t i = 0; i < rule.child_from.size(); ++i) {
        const ChildFrom& c = rule.child_from[i];
        const std::string mark = "redux-part-" + std::to_string(i);
        void* parent = c.parent.empty() ? root : find_part(root, c.parent);
        if (parent == nullptr) {
            LOGW("23.1.3-weapon-attrs: %s child-from: no '%s' on the weapon", tag.c_str(), c.parent.c_str());
            continue;
        }
        if (find_part(parent, mark) != nullptr) continue;
        void* prefab = at<void* (*)(void*, void*)>(kPrefabByTagRva)(il2cpp::string_new(c.donor.c_str()), nullptr);
        void* ptr = prefab != nullptr ? at<void* (*)(void*, void*)>(kGoTransformRva)(prefab, nullptr) : nullptr;
        void* node = ptr != nullptr ? find_part(ptr, c.path) : nullptr;
        void* go = node != nullptr ? g_part_go(node, nullptr) : nullptr;
        void* copy = go != nullptr ? g_part_clone(go, parent, false, nullptr) : nullptr;
        if (copy == nullptr) {
            LOGW("23.1.3-weapon-attrs: %s child-from %s %s: prefab=%p node=%p copy=%p", tag.c_str(),
                 c.donor.c_str(), c.path.c_str(), prefab, node, copy);
            continue;
        }
        at<void (*)(void*, void*, void*)>(kSetNameRva)(copy, il2cpp::string_new(mark.c_str()), nullptr);
        void* tr = at<void* (*)(void*, void*)>(kGoTransformRva)(copy, nullptr);
        PartPos p{};
        if (g_part_get_pos != nullptr && g_part_set_pos != nullptr) {
            p = g_part_get_pos(tr, nullptr);
            p = {p.x + c.x, p.y + c.y, p.z + c.z};
            g_part_set_pos(tr, p, nullptr);
        }
        LOGI("23.1.3-weapon-attrs: %s PART %s/%s copied, local (%.2f %.2f %.2f)", tag.c_str(),
             c.donor.c_str(), c.path.c_str(), p.x, p.y, p.z);
    }
}

// The armory info panel reads stats such as Mobility (speedModifier) from the
// weapon's prefab, not from the instance whose Awake the rules patch, so the
// `prefab-set` applies its fields to the prefab (WeaponManager.GetPrefabByTag)
// as well; pair it with the same `set` for the weapon in hand.
inline std::unordered_set<std::string> g_prefab_done;
inline void* g_sounds_type = nullptr;

inline void patch_prefab(const std::string& tag, const Rule& rule) {
    if (rule.prefab_set.empty() || !g_prefab_done.insert(tag).second) return;
    void* prefab = at<void* (*)(void*, void*)>(kPrefabByTagRva)(il2cpp::string_new(tag.c_str()), nullptr);
    if (g_sounds_type == nullptr && il2cpp::class_get_type != nullptr &&
        il2cpp::type_get_object != nullptr) {
        if (void* k = il2cpp::find_class("", "WeaponSounds")) {
            g_sounds_type = il2cpp::type_get_object(il2cpp::class_get_type(k));
        }
    }
    void* arr = prefab != nullptr && g_sounds_type != nullptr
                    ? at<void* (*)(void*, void*, bool, void*)>(kGoComponentsInChildrenRva)(
                          prefab, g_sounds_type, true, nullptr)
                    : nullptr;
    const uintptr_t n = arr != nullptr ? *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 0x18) : 0u;
    if (n == 0u) {
        LOGW("23.1.3-weapon-attrs: %s prefab=%p: no WeaponSounds on the prefab", tag.c_str(), prefab);
        return;
    }
    void* ws = reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20)[0];
    if (il2cpp::object_get_class != nullptr) {
        index_fields(il2cpp::object_get_class(ws), g_sounds_fields, "WeaponSounds");
    }
    apply_assigns(ws, g_sounds_fields, rule.prefab_set, tag, "prefab");
}

// anim-speed (v11.12): AnimationState.speed of named clips on the weapon in hand,
// e.g. a faster Shoot clip for a gun whose cadence follows its animation.
inline void apply_anim_speed(void* self, const std::string& tag, const Rule& rule) {
    if (rule.anim_speed.empty()) return;
    static void* (*get_item)(void*, void*, void*) = nullptr;
    static void (*set_speed)(void*, float, void*) = nullptr;
    if (get_item == nullptr) {
        void* gi = il2cpp::find_method_info("UnityEngine", "Animation", "get_Item", 1);
        void* ss = il2cpp::find_method_info("UnityEngine", "AnimationState", "set_speed", 1);
        get_item = gi != nullptr ? reinterpret_cast<void* (*)(void*, void*, void*)>(il2cpp::method_pointer(gi)) : nullptr;
        set_speed = ss != nullptr ? reinterpret_cast<void (*)(void*, float, void*)>(il2cpp::method_pointer(ss)) : nullptr;
    }
    void* anim = find_animation(self);
    if (anim == nullptr || get_item == nullptr || set_speed == nullptr) {
        LOGW("23.1.3-weapon-attrs: %s anim-speed: animation=%p get_Item=%p set_speed=%p", tag.c_str(),
             anim, reinterpret_cast<void*>(get_item), reinterpret_cast<void*>(set_speed));
        return;
    }
    for (const Assign& a : rule.anim_speed) {
        // (v11.51) "Prefix*=x": every clip whose name starts with Prefix ("*" = all).
        if (!a.field.empty() && a.field.back() == '*') {
            const std::string prefix = a.field.substr(0, a.field.size() - 1);
            const float v = std::strtof(a.value.c_str(), nullptr);
            const int cnt = at<int32_t (*)(void*, void*)>(kAnimStateCountRva)(anim, nullptr);
            std::string hit;
            for (int i = 0; i < cnt && i < 40 && v > 0.0f; ++i) {
                void* st = at<void* (*)(void*, int32_t, void*)>(kAnimStateAtRva)(anim, i, nullptr);
                void* nm = st != nullptr ? at<void* (*)(void*, void*)>(kStateNameRva)(st, nullptr) : nullptr;
                const std::string name = nm != nullptr ? il2cpp::to_utf8(nm, 40u) : std::string();
                if (name.compare(0, prefix.size(), prefix) != 0) continue;
                set_speed(st, v, nullptr);
                hit += name + " ";
            }
            LOGI("23.1.3-weapon-attrs: %s clips %s speed x%g: %s", tag.c_str(), a.field.c_str(), v,
                 hit.empty() ? "<none>" : hit.c_str());
            continue;
        }
        void* st = get_item(anim, il2cpp::string_new(a.field.c_str()), nullptr);
        const float v = std::strtof(a.value.c_str(), nullptr);
        if (st == nullptr || v <= 0.0f) {
            LOGW("23.1.3-weapon-attrs: %s anim-speed: no clip '%s'", tag.c_str(), a.field.c_str());
            continue;
        }
        set_speed(st, v, nullptr);
        LOGI("23.1.3-weapon-attrs: %s clip %s speed x%g", tag.c_str(), a.field.c_str(), v);
    }
}

inline void dump_anims(void* self, const std::string& tag) {
    void* anim = find_animation(self);
    std::string clips;
    if (anim != nullptr) {
        const int n = at<int32_t (*)(void*, void*)>(kAnimStateCountRva)(anim, nullptr);
        for (int i = 0; i < n && i < 40; ++i) {
            void* st = at<void* (*)(void*, int32_t, void*)>(kAnimStateAtRva)(anim, i, nullptr);
            if (st == nullptr) continue;
            void* nm = at<void* (*)(void*, void*)>(kStateNameRva)(st, nullptr);
            const float len = at<float (*)(void*, void*)>(kStateLengthRva)(st, nullptr);
            char buf[24];
            std::snprintf(buf, sizeof(buf), "(%.2fs) ", len);
            clips += (nm != nullptr ? il2cpp::to_utf8(nm, 40u) : std::string("?")) + buf;
        }
    }
    LOGI("23.1.3-weapon-attrs: ANIMS %s animation=%p on '%s' clips: %s", tag.c_str(), anim,
         anim != nullptr ? obj_name(anim).c_str() : "-", clips.empty() ? "<none>" : clips.c_str());
    void* root = at<void* (*)(void*, void*)>(kGetTransformRva)(self, nullptr);
    std::string tree;
    int budget = 80;
    walk_tree(root, 0, tree, budget);
    for (size_t pos = 0; pos < tree.size(); pos += 700) {
        LOGI("23.1.3-weapon-attrs: TREE %s %s", tag.c_str(), tree.substr(pos, 700).c_str());
    }
}

// probe-balance (diagnostic, v11.10): call every static BalanceController
// method of shape (int) -> int/float with the item index of two weapons and log
// both answers, to find which per-index balance value a stat comes from. Each
// name is logged before its call, so a crash points at the method to skip.
inline void probe_balance() {
    if (g_probe_done || g_probe_a.empty()) return;
    void* ra = record_for(g_probe_a);
    void* rb = record_for(g_probe_b);
    void* klass = il2cpp::find_class("", "BalanceController");
    if (ra == nullptr || rb == nullptr || klass == nullptr || g_method_get_param_count == nullptr ||
        g_method_get_param == nullptr || g_method_get_return_type == nullptr ||
        g_method_get_flags == nullptr || g_method_get_name == nullptr) {
        return;
    }
    g_probe_done = true;
    const int32_t ia = *reinterpret_cast<int32_t*>(static_cast<char*>(ra) + kRecordIndexOffset);
    const int32_t ib = *reinterpret_cast<int32_t*>(static_cast<char*>(rb) + kRecordIndexOffset);
    LOGI("23.1.3-weapon-attrs: PROBE BalanceController %s=%d %s=%d", g_probe_a.c_str(), ia,
         g_probe_b.c_str(), ib);
    void* iter = nullptr;
    int n = 0;
    while (void* m = il2cpp::class_get_methods(klass, &iter)) {
        uint32_t iflags = 0;
        if ((g_method_get_flags(m, &iflags) & 0x10u) == 0u) continue;  // static only
        if (g_method_get_param_count(m) != 1u) continue;
        if (g_type_get_type(g_method_get_param(m, 0)) != kTypeI4) continue;
        const int ret = g_type_get_type(g_method_get_return_type(m));
        if (ret != kTypeI4 && ret != kTypeR4) continue;
        const char* name = g_method_get_name(m);
        const std::string nm = name != nullptr ? name : "?";
        void* fn = il2cpp::method_pointer(m);
        if (fn == nullptr || g_probe_skip.count(nm) != 0) continue;
        const uintptr_t rva = reinterpret_cast<uintptr_t>(fn) - g_base;
        LOGI("23.1.3-weapon-attrs: PROBE call %s 0x%" PRIxPTR, nm.c_str(), rva);
        if (ret == kTypeI4) {
            auto f = reinterpret_cast<int32_t (*)(int32_t, void*)>(fn);
            const int32_t a = f(ia, m), b = f(ib, m);
            LOGI("23.1.3-weapon-attrs: PROBE int   %s 0x%" PRIxPTR " %d %d%s", nm.c_str(), rva, a, b,
                 a != b ? "  <-- differs" : "");
        } else {
            auto f = reinterpret_cast<float (*)(int32_t, void*)>(fn);
            const float a = f(ia, m), b = f(ib, m);
            LOGI("23.1.3-weapon-attrs: PROBE float %s 0x%" PRIxPTR " %g %g%s", nm.c_str(), rva, a, b,
                 a != b ? "  <-- differs" : "");
        }
        ++n;
    }
    LOGI("23.1.3-weapon-attrs: PROBE done, %d method(s) called", n);
}

// class-info (diagnostic, v11.13): log every field (with type and offset) and
// every method (with return type and argument count) of the named classes.
inline void class_info() {
    if (g_class_info_done || g_class_info.empty()) return;
    g_class_info_done = true;
    // "class-info *Effect" scans every Assembly-CSharp class for fields whose
    // type name contains the text after '*' and logs class + field.
    if (g_class_info[0][0] == '*') {
        const std::string needle = g_class_info[0].substr(1);
        void* lib = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
        auto count_fn = reinterpret_cast<size_t (*)(const void*)>(dlsym(lib, "il2cpp_image_get_class_count"));
        auto class_fn = reinterpret_cast<void* (*)(const void*, size_t)>(dlsym(lib, "il2cpp_image_get_class"));
        void* image = il2cpp::find_image("Assembly-CSharp.dll");
        if (count_fn == nullptr || class_fn == nullptr || image == nullptr) {
            LOGW("23.1.3-weapon-attrs: CLASS scan unavailable");
            return;
        }
        const size_t n = count_fn(image);
        int hits = 0;
        for (size_t i = 0; i < n && hits < 200; ++i) {
            void* k = class_fn(image, i);
            if (k == nullptr) continue;
            void* iter = nullptr;
            while (void* f = g_class_get_fields(k, &iter)) {
                const std::string t = type_text(g_field_get_type(f));
                if (t.find(needle) == std::string::npos) continue;
                ++hits;
                LOGI("23.1.3-weapon-attrs: CLASS-SCAN %s.%s : %s +0x%zx", class_nm(k).c_str(),
                     g_field_get_name(f) != nullptr ? g_field_get_name(f) : "?", t.c_str(),
                     g_field_get_offset(f));
            }
        }
        LOGI("23.1.3-weapon-attrs: CLASS-SCAN '%s' done, %zu classes, %d hit(s)", needle.c_str(), n, hits);
        return;
    }
    for (const std::string& name : g_class_info) {
        void* k = il2cpp::find_class("", name.c_str());
        if (k == nullptr) {
            LOGW("23.1.3-weapon-attrs: CLASS %s not found", name.c_str());
            continue;
        }
        std::string line;
        auto flush = [&](bool force) {
            if (!line.empty() && (force || line.size() > 650)) {
                LOGI("23.1.3-weapon-attrs: CLASS %s %s", name.c_str(), line.c_str());
                line.clear();
            }
        };
        void* parent = g_class_get_parent != nullptr ? g_class_get_parent(k) : nullptr;
        LOGI("23.1.3-weapon-attrs: CLASS %s parent=%s", name.c_str(), class_nm(parent).c_str());
        void* iter = nullptr;
        while (void* f = g_class_get_fields(k, &iter)) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "+0x%zx", g_field_get_offset(f));
            const bool st = (g_field_get_flags(f) & kFieldStatic) != 0;
            line += std::string("F ") + (st ? "static " : "") + type_text(g_field_get_type(f)) + " " +
                    (g_field_get_name(f) != nullptr ? g_field_get_name(f) : "?") + buf + "; ";
            flush(false);
        }
        flush(true);
        iter = nullptr;
        while (void* m = il2cpp::class_get_methods(k, &iter)) {
            if (g_method_get_name == nullptr) break;
            void* fn = il2cpp::method_pointer(m);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "/%u@0x%" PRIxPTR,
                          g_method_get_param_count != nullptr ? g_method_get_param_count(m) : 0u,
                          fn != nullptr ? reinterpret_cast<uintptr_t>(fn) - g_base : 0u);
            line += "M " + type_text(g_method_get_return_type(m)) + " " + g_method_get_name(m) + buf + "; ";
            flush(false);
        }
        flush(true);
    }
}

inline pid_t g_main_tid = 0;
inline void drain_rockets();

// (v11.51) Dump a weapon from its prefab, without it being equipped or shown:
// "dump <tag>" now also reads WeaponManager.GetPrefabByTag(tag) at the first
// WeaponSounds.Awake (the lobby's own weapon is enough).
inline void dump_prefabs() {
    if (g_dump.empty()) return;
    void* type = nullptr;
    if (void* k = il2cpp::find_class("", "WeaponSounds")) {
        if (il2cpp::class_get_type != nullptr && il2cpp::type_get_object != nullptr) {
            type = il2cpp::type_get_object(il2cpp::class_get_type(k));
        }
    }
    if (type == nullptr) return;
    for (const std::string& tag : g_dump) {
        if (g_dumped.count(tag) != 0 || tag[0] == '@') continue;  // @name: no item, dumped at Awake
        g_dumped.insert(tag);
        void* prefab = at<void* (*)(void*, void*)>(kPrefabByTagRva)(il2cpp::string_new(tag.c_str()), nullptr);
        void* arr = prefab != nullptr ? at<void* (*)(void*, void*, bool, void*)>(kGoComponentsInChildrenRva)(
                                            prefab, type, true, nullptr)
                                      : nullptr;
        const uintptr_t n = arr != nullptr ? *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 0x18) : 0u;
        if (n == 0u) {
            LOGW("23.1.3-weapon-attrs: DUMP %s: no prefab WeaponSounds (prefab=%p)", tag.c_str(), prefab);
            continue;
        }
        void* ws = reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20)[0];
        index_fields(il2cpp::object_get_class(ws), g_sounds_fields, "WeaponSounds");
        LOGI("23.1.3-weapon-attrs: DUMP %s from its prefab", tag.c_str());
        dump_weapon(ws, tag, *reinterpret_cast<void**>(static_cast<char*>(ws) + kSoundsEffectsOffset));
    }
}

inline void awake_hook(void* self, void* method) {
    if (g_orig_awake != nullptr) g_orig_awake(self, method);
    if (self == nullptr || g_get_record == nullptr) return;
    g_main_tid = gettid();
    load_table();
    drain_rockets();
    probe_balance();
    class_info();
    if (g_rules.empty() && g_dump.empty() && g_anims.empty() && !g_trace_weapons) return;
    patch_records();
    dump_prefabs();
    std::string tag = record_tag(g_get_record(self, nullptr));
    // Weapons without an item record (a gadget's mech gun, ...) are addressed
    // by their GameObject name: "@Weapon123" (the "(Clone)" suffix dropped).
    std::string go_name = obj_name(self);
    const size_t clone = go_name.find("(Clone)");
    if (clone != std::string::npos) go_name.erase(clone);
    if (g_trace_weapons && g_traced_weapons.insert(tag + "|" + go_name).second) {
        LOGI("23.1.3-weapon-attrs: WEAPON tag='%s' object='%s' address=%s", tag.c_str(),
             go_name.c_str(), tag.empty() ? ("@" + go_name).c_str() : tag.c_str());
    }
    if (tag.empty()) tag = "@" + go_name;
    if (tag == "@") return;
    if (g_anims.count(tag) != 0 && g_anims_done.insert(tag).second) dump_anims(self, tag);
    const bool dump = g_dump.count(tag) != 0 && g_dumped.insert(tag).second;
    const auto it = g_rules.find(tag);
    if (!dump && it == g_rules.end()) return;
    if (il2cpp::object_get_class != nullptr) {
        index_fields(il2cpp::object_get_class(self), g_sounds_fields, "WeaponSounds");
    }
    void* sounds_list = *reinterpret_cast<void**>(static_cast<char*>(self) + kSoundsEffectsOffset);
    if (dump) dump_weapon(self, tag, sounds_list);
    if (it == g_rules.end()) return;
    const Rule& rule = it->second;
    if (!rule.rename.empty() || !rule.anims_from.empty()) transplant(self, tag, rule);
    add_parts(self, tag, rule);
    if (apply_icons(sounds_list, rule)) {
        LOGI("23.1.3-weapon-attrs: %s weapon icons -> %s", tag.c_str(),
             list_text(sounds_list).c_str());
    }
    apply_assigns(self, g_sounds_fields, rule.set, tag, "sounds");
    apply_anim_speed(self, tag, rule);
    patch_prefab(tag, rule);
}

// ---------------------------------------------- asset load trace (read-only)
// PGCompany.AssetBundles_v3 loader Load(string) 0x209BA48 and its shared
// generic Load<T>(string) 0x46995C8, plus Resources.Load(string) 0x44412FC and
// Resources.Load(string, Type) 0x4440D60. Each distinct path is logged once.
using Load1Fn = void* (*)(void* path, void* method);
using Load2Fn = void* (*)(void* path, void* type, void* method);
inline Load1Fn g_orig_bundle_load = nullptr;
inline Load1Fn g_orig_bundle_load_t = nullptr;
inline Load1Fn g_orig_res_load = nullptr;
inline Load2Fn g_orig_res_load_t = nullptr;
inline std::unordered_set<std::string> g_loaded_paths;
inline std::mutex g_load_mutex;

// Loads can come from worker threads; the table is only read on the main thread
// by the other hooks, so this one just waits until it has been read.
inline void note_load(void* path, const char* via) {
    if (!g_loaded || !g_trace_loads || path == nullptr) return;
    const std::string s = il2cpp::to_utf8(path, 120u);
    {
        std::lock_guard<std::mutex> lock(g_load_mutex);
        if (g_loaded_paths.size() >= 600 || !g_loaded_paths.insert(s).second) return;
    }
    LOGI("23.1.3-weapon-attrs: LOAD %s %s", via, s.c_str());
}
// ------------------------------------------------- projectile prefabs
// A rocket weapon fires the prefab "Rockets/Rocket_<rocketNum>", loaded through
// the AssetBundles_v3 Load<T> above (on the main thread, seen on device with
// Rocket_755). Behaviour that is not on WeaponSounds (Rocket Hands' pair of
// rockets, Heart of Volcano's chain) lives on that prefab's own components.
//   rocket-dump <num> ...            log every component of the prefab with its
//                                    bool/int/float/string/enum fields (also of
//                                    plain nested objects) and object references
//   rocket-set <num> Comp.field=v    set such a field on the prefab (Comp is the
//                                    component class or any of its base classes;
//                                    Comp.sub.field reaches a nested object)
// The prefab itself is changed, so every later Instantiate inherits the value.
constexpr int kTypeValueType = 0x11;
constexpr int kTypeClass = 0x12;
inline void* g_component_type = nullptr;
inline std::unordered_set<void*> g_rockets_done;
inline std::unordered_set<std::string> g_rocket_nums_dumped;
inline std::vector<std::pair<std::string, void*>> g_rockets_pending;
inline std::mutex g_rocket_mutex;

struct AnyField {
    size_t offset = 0;
    int kind = 0;  // scalar kinds above, kTypeValueType = int enum, kTypeClass = reference
    const void* type = nullptr;
};

// kind of one field, or 0 when it is neither scalar, int enum nor reference
inline int field_kind(void* f) {
    const void* t = g_field_get_type(f);
    const int k = g_type_get_type(t);
    if (k == kTypeBoolean || k == kTypeI4 || k == kTypeR4 || k == kTypeString) return k;
    if (k == kTypeValueType && g_class_from_type != nullptr && g_class_is_enum != nullptr) {
        void* ek = g_class_from_type(t);
        return ek != nullptr && g_class_is_enum(ek) ? kTypeValueType : 0;
    }
    if (k == kTypeClass) return kTypeClass;
    return 0;
}

// Instance field `name` of klass or of one of its game-side base classes.
inline bool find_any_field(void* klass, const std::string& name, AnyField& out) {
    for (void* k = klass; k != nullptr && !is_engine(k);
         k = g_class_get_parent != nullptr ? g_class_get_parent(k) : nullptr) {
        void* iter = nullptr;
        while (void* f = g_class_get_fields(k, &iter)) {
            if ((g_field_get_flags(f) & kFieldStatic) != 0) continue;
            const char* n = g_field_get_name(f);
            if (n == nullptr || name != n) continue;
            out = {g_field_get_offset(f), field_kind(f), g_field_get_type(f)};
            return out.kind != 0;
        }
    }
    return false;
}

inline std::string any_text(void* obj, const AnyField& af) {
    if (af.kind == kTypeValueType) {
        return std::to_string(*reinterpret_cast<const int32_t*>(static_cast<char*>(obj) + af.offset));
    }
    if (af.kind == kTypeClass) {
        void* v = *reinterpret_cast<void**>(static_cast<char*>(obj) + af.offset);
        if (v == nullptr) return "null";
        void* vk = il2cpp::object_get_class(v);
        const std::string ns = class_ns(vk);
        if (ns.rfind("UnityEngine", 0) == 0 && class_nm(vk) != "Material") {
            return "<" + class_nm(vk) + " '" + obj_name(v) + "'>";
        }
        return "<" + type_text(af.type) + ">";
    }
    return field_text(obj, {af.offset, af.kind});
}

inline void dump_object(void* obj, const std::string& prefix, int depth, std::string& line,
                        const std::string& head) {
    auto emit = [&](const std::string& piece) {
        if (line.size() + piece.size() > 700) {
            LOGI("23.1.3-weapon-attrs: %s %s", head.c_str(), line.c_str());
            line.clear();
        }
        line += piece;
    };
    for (void* k = il2cpp::object_get_class(obj); k != nullptr && !is_engine(k);
         k = g_class_get_parent != nullptr ? g_class_get_parent(k) : nullptr) {
        void* iter = nullptr;
        while (void* f = g_class_get_fields(k, &iter)) {
            if ((g_field_get_flags(f) & kFieldStatic) != 0) continue;
            const char* n = g_field_get_name(f);
            const int kind = n != nullptr ? field_kind(f) : 0;
            if (kind == 0) continue;
            const AnyField af{g_field_get_offset(f), kind, g_field_get_type(f)};
            emit(prefix + n + "=" + any_text(obj, af) + " ");
            if (kind != kTypeClass || depth >= 1) continue;
            void* v = *reinterpret_cast<void**>(static_cast<char*>(obj) + af.offset);
            void* vk = v != nullptr ? il2cpp::object_get_class(v) : nullptr;
            if (vk != nullptr && !is_engine(vk) && class_nm(vk).find('[') == std::string::npos) {
                dump_object(v, prefix + n + ".", depth + 1, line, head);
            }
        }
    }
}

inline void* rocket_components(void* go) {
    if (g_component_type == nullptr && il2cpp::class_get_type != nullptr &&
        il2cpp::type_get_object != nullptr) {
        if (void* k = il2cpp::find_class("UnityEngine", "Component")) {
            g_component_type = il2cpp::type_get_object(il2cpp::class_get_type(k));
        }
    }
    if (g_component_type == nullptr) return nullptr;
    return at<void* (*)(void*, void*, bool, void*)>(kGoComponentsInChildrenRva)(
        go, g_component_type, true, nullptr);
}

inline bool class_or_base_named(void* klass, const std::string& name) {
    for (void* k = klass; k != nullptr; k = g_class_get_parent != nullptr ? g_class_get_parent(k) : nullptr) {
        if (class_nm(k) == name) return true;
    }
    return false;
}

inline bool write_any(void* obj, const AnyField& af, const std::string& text) {
    if (af.kind == kTypeValueType) return write_field(obj, {af.offset, kTypeI4}, text);
    if (af.kind == kTypeClass) return false;
    return write_field(obj, {af.offset, af.kind}, text);
}

inline void add_rocket_camera(const std::string& num, void** comps, uintptr_t n) {
    const auto it = g_rocket_camera.find(num);
    if (it == g_rocket_camera.end()) return;
    static void* (*wbarrier_set)(void*, void**, void*) = reinterpret_cast<void* (*)(void*, void**, void*)>(
        dlsym(dlopen("libil2cpp.so", RTLD_NOLOAD | RTLD_NOW), "il2cpp_gc_wbarrier_set_field"));
    static void* go_class = il2cpp::find_class("UnityEngine", "GameObject");
    static void* go_ctor = il2cpp::find_method_info("UnityEngine", "GameObject", ".ctor", 1);
    static void* go_tr = il2cpp::find_method_info("UnityEngine", "GameObject", "get_transform", 0);
    static void* comp_tr = il2cpp::find_method_info("UnityEngine", "Component", "get_transform", 0);
    static void* set_parent = il2cpp::find_method_info("UnityEngine", "Transform", "SetParent", 2);
    static void* set_lpos = il2cpp::find_method_info("UnityEngine", "Transform", "set_localPosition", 1);
    static void* set_lrot = il2cpp::find_method_info("UnityEngine", "Transform", "set_localRotation", 1);
    if (wbarrier_set == nullptr || go_class == nullptr || go_ctor == nullptr || go_tr == nullptr ||
        comp_tr == nullptr || set_parent == nullptr || set_lpos == nullptr || set_lrot == nullptr ||
        il2cpp::object_new == nullptr) {
        LOGW("23.1.3-weapon-attrs: Rocket_%s camera: Unity API missing", num.c_str());
        return;
    }
    for (uintptr_t i = 0; i < n; ++i) {
        void* rs = comps[i];
        if (!class_or_base_named(il2cpp::object_get_class(rs), "RocketSettings")) continue;
        AnyField af;
        if (!find_any_field(il2cpp::object_get_class(rs), "cameraPoint", af)) return;
        void** slot = reinterpret_cast<void**>(static_cast<char*>(rs) + af.offset);
        if (*slot != nullptr) return;
        void* go = il2cpp::object_new(go_class);
        using CtorFn = void (*)(void*, void*, void*);
        reinterpret_cast<CtorFn>(il2cpp::method_pointer(go_ctor))(go, il2cpp::string_new("RocketCamera_Redux"), go_ctor);
        using TrFn = void* (*)(void*, void*);
        void* cam = reinterpret_cast<TrFn>(il2cpp::method_pointer(go_tr))(go, go_tr);
        void* parent = reinterpret_cast<TrFn>(il2cpp::method_pointer(comp_tr))(rs, comp_tr);
        if (cam == nullptr || parent == nullptr) return;
        reinterpret_cast<void (*)(void*, void*, bool, void*)>(il2cpp::method_pointer(set_parent))(
            cam, parent, false, set_parent);
        struct V3 { float x, y, z; };
        struct Q4 { float x, y, z, w; };
        const std::vector<float>& p = it->second;
        reinterpret_cast<void (*)(void*, V3, void*)>(il2cpp::method_pointer(set_lpos))(
            cam, V3{p[0], p[1], p[2]}, set_lpos);
        reinterpret_cast<void (*)(void*, Q4, void*)>(il2cpp::method_pointer(set_lrot))(
            cam, Q4{0.0f, 0.0f, 0.0f, 1.0f}, set_lrot);
        wbarrier_set(rs, slot, cam);
        LOGI("23.1.3-weapon-attrs: Rocket_%s camera point at %g,%g,%g", num.c_str(), p[0], p[1], p[2]);
        return;
    }
}

inline void process_rocket(const std::string& num, void* go) {
    if (!g_rockets_done.insert(go).second) return;
    void* arr = rocket_components(go);
    if (arr == nullptr) {
        LOGW("23.1.3-weapon-attrs: Rocket_%s: no components", num.c_str());
        return;
    }
    const uintptr_t n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 0x18);
    void** comps = reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20);
    if (g_rocket_dump.count(num) != 0 && g_rocket_nums_dumped.insert(num).second) {
        std::string list;
        for (uintptr_t i = 0; i < n && i < 64; ++i) {
            list += class_nm(il2cpp::object_get_class(comps[i])) + "@" + obj_name(comps[i]) + " ";
        }
        LOGI("23.1.3-weapon-attrs: ROCKET %s components: %s", num.c_str(), list.c_str());
        for (uintptr_t i = 0; i < n && i < 64; ++i) {
            void* k = il2cpp::object_get_class(comps[i]);
            if (is_engine(k)) continue;
            const std::string head = "ROCKET " + num + " " + class_nm(k) + "@" + obj_name(comps[i]);
            std::string line;
            dump_object(comps[i], "", 0, line, head);
            LOGI("23.1.3-weapon-attrs: %s %s", head.c_str(), line.empty() ? "<no fields>" : line.c_str());
        }
    }
    add_rocket_camera(num, comps, n);
    const auto it = g_rocket_set.find(num);
    if (it == g_rocket_set.end()) return;
    for (const Assign& a : it->second) {
        const std::vector<std::string> parts = split(a.field, ".");
        if (parts.size() < 2) {
            LOGW("23.1.3-weapon-attrs: Rocket_%s: '%s' needs Comp.field", num.c_str(), a.field.c_str());
            continue;
        }
        int hits = 0;
        for (uintptr_t i = 0; i < n; ++i) {
            void* obj = comps[i];
            if (!class_or_base_named(il2cpp::object_get_class(obj), parts[0])) continue;
            AnyField af;
            bool ok = true;
            for (size_t p = 1; p < parts.size() && ok; ++p) {
                ok = find_any_field(il2cpp::object_get_class(obj), parts[p], af);
                if (ok && p + 1 < parts.size()) {
                    obj = af.kind == kTypeClass
                              ? *reinterpret_cast<void**>(static_cast<char*>(obj) + af.offset) : nullptr;
                    ok = obj != nullptr;
                }
            }
            if (!ok) continue;
            const std::string before = any_text(obj, af);
            if (!write_any(obj, af, a.value)) {
                LOGW("23.1.3-weapon-attrs: Rocket_%s: bad value '%s' for %s", num.c_str(),
                     a.value.c_str(), a.field.c_str());
                hits = -1;
                break;
            }
            ++hits;
            LOGI("23.1.3-weapon-attrs: Rocket_%s %s@%s %s %s -> %s", num.c_str(), parts[0].c_str(),
                 obj_name(comps[i]).c_str(), a.field.c_str(), before.c_str(), any_text(obj, af).c_str());
        }
        if (hits == 0) {
            LOGW("23.1.3-weapon-attrs: Rocket_%s: no component/field for '%s'", num.c_str(),
                 a.field.c_str());
        }
    }
}

inline void drain_rockets() {
    std::vector<std::pair<std::string, void*>> todo;
    {
        std::lock_guard<std::mutex> lock(g_rocket_mutex);
        todo.swap(g_rockets_pending);
    }
    for (const auto& r : todo) process_rocket(r.first, r.second);
}

inline void note_rocket(void* path, void* result) {
    if (!g_loaded || path == nullptr || result == nullptr) return;
    if (g_rocket_dump.empty() && g_rocket_set.empty()) return;
    const std::string s = il2cpp::to_utf8(path, 120u);
    static const std::string kPrefix = "Rockets/Rocket_";
    if (s.rfind(kPrefix, 0) != 0) return;
    const std::string num = s.substr(kPrefix.size());
    if (g_rocket_dump.count(num) == 0 && g_rocket_set.count(num) == 0) return;
    if (class_nm(il2cpp::object_get_class(result)) != "GameObject") return;
    if (gettid() == g_main_tid) {
        drain_rockets();
        process_rocket(num, result);
    } else {
        std::lock_guard<std::mutex> lock(g_rocket_mutex);
        g_rockets_pending.emplace_back(num, result);
    }
}

// Not every projectile goes through the bundle Load<T> above (Heart of
// Volcano's Rocket_797 never did on device), so every RocketSettings that wakes
// up is caught too: its GameObject is "Rocket_<num>" or "Rocket_<num>(Clone)".
// Rules are applied to that instance before the stock method runs.
using RocketAwakeFn = void (*)(void* self, void* method);
inline RocketAwakeFn g_orig_rocket_awake = nullptr;
inline void* (*g_component_go)(void* self, void* method) = nullptr;

inline std::string rocket_num_of(void* go) {
    std::string n = obj_name(go);
    static const std::string kPrefix = "Rocket_";
    if (n.rfind(kPrefix, 0) != 0) return std::string();
    n = n.substr(kPrefix.size());
    size_t end = 0;
    while (end < n.size() && n[end] >= '0' && n[end] <= '9') ++end;
    return n.substr(0, end);
}

inline void rocket_awake_hook(void* self, void* method) {
    if (self != nullptr && g_loaded && g_component_go != nullptr &&
        (!g_rocket_dump.empty() || !g_rocket_set.empty())) {
        void* go = g_component_go(self, nullptr);
        const std::string num = go != nullptr ? rocket_num_of(go) : std::string();
        if (!num.empty() && (g_rocket_dump.count(num) != 0 || g_rocket_set.count(num) != 0)) {
            if (g_rocket_dump.count(num) != 0 && g_rocket_nums_dumped.count(num) == 0) {
                LOGI("23.1.3-weapon-attrs: rocket instance '%s'", obj_name(go).c_str());
            }
            process_rocket(num, go);
        }
    }
    if (g_orig_rocket_awake != nullptr) g_orig_rocket_awake(self, method);
}

inline void install_rocket_hook() {
    void* klass = il2cpp::find_class("", "RocketSettings");
    std::string names;
    if (klass != nullptr && il2cpp::class_get_methods != nullptr) {
        void* iter = nullptr;
        int count = 0;
        while (void* m = il2cpp::class_get_methods(klass, &iter)) {
            const char* n = g_method_get_name != nullptr ? g_method_get_name(m) : nullptr;
            if (n != nullptr && std::strlen(n) < 40 && count++ < 60) names += std::string(n) + " ";
        }
    }
    LOGI("23.1.3-weapon-attrs: RocketSettings class=%p methods: %s", klass, names.c_str());
    void* go_info = il2cpp::find_method_info("UnityEngine", "Component", "get_gameObject", 0);
    g_component_go = go_info != nullptr
                         ? reinterpret_cast<void* (*)(void*, void*)>(il2cpp::method_pointer(go_info))
                         : nullptr;
    for (const char* name : {"Awake", "Start", "OnEnable"}) {
        if (il2cpp::find_method_info("", "RocketSettings", name, 0) == nullptr) continue;
        const bool ok = g_component_go != nullptr &&
                        hook::install({"", "RocketSettings", name, 0},
                                      reinterpret_cast<void*>(&rocket_awake_hook),
                                      reinterpret_cast<void**>(&g_orig_rocket_awake), false);
        LOGI("23.1.3-weapon-attrs: RocketSettings.%s hook %s (get_gameObject=%p)", name,
             ok ? "installed" : "FAILED", reinterpret_cast<void*>(g_component_go));
        return;
    }
    LOGW("23.1.3-weapon-attrs: RocketSettings has no Awake/Start/OnEnable; instance hook off");
}

// Effects (Explosions/*, OnGroundWeaponEffects/*) come from one object pool
// (get-by-path 0x36DA918) that loads through Load(string). Aliasing a made-up
// explosion name here gives a weapon's explosions another effect's prefab, and
// only that weapon's: the pool keeps it under the made-up path. The table is
// read once, before the first match, so the map is constant by then.
inline void* load_alias(void* path, void* method, bool& hit) {
    hit = false;
    if (!g_loaded || g_asset_alias.empty() || path == nullptr) return nullptr;
    const std::string from = il2cpp::to_utf8(path, 120u);
    const auto it = g_asset_alias.find(from);
    if (it == g_asset_alias.end()) return nullptr;
    hit = true;
    void* s = il2cpp::string_new(it->second.to.c_str());
    void* r = s != nullptr ? g_orig_bundle_load(s, method) : nullptr;
    std::string comps;
    if (r != nullptr && gettid() == g_main_tid &&
        class_nm(il2cpp::object_get_class(r)) == "GameObject") {
        if (void* arr = rocket_components(r)) {
            const uintptr_t n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 0x18);
            void** c = reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20);
            for (uintptr_t i = 0; i < n && i < 40; ++i) {
                comps += class_nm(il2cpp::object_get_class(c[i])) + "@" + obj_name(c[i]) + " ";
            }
        }
    }
    LOGI("23.1.3-weapon-attrs: ALIAS %s -> %s: %s %s", from.c_str(), it->second.to.c_str(),
         r != nullptr ? "loaded" : "NOT FOUND", comps.c_str());
    if (r == nullptr && !it->second.fallback.empty()) {
        s = il2cpp::string_new(it->second.fallback.c_str());
        r = s != nullptr ? g_orig_bundle_load(s, method) : nullptr;
    }
    return r;
}

inline void* bundle_load_hook(void* path, void* method) {
    note_load(path, "bundle");
    bool hit = false;
    void* alias = load_alias(path, method, hit);
    if (hit) return alias;
    void* r = g_orig_bundle_load(path, method);
    note_rocket(path, r);
    return r;
}
inline void* bundle_load_t_hook(void* path, void* method) {
    note_load(path, "bundle<T>");
    void* r = g_orig_bundle_load_t(path, method);
    note_rocket(path, r);
    return r;
}
inline void* res_load_hook(void* path, void* method) {
    note_load(path, "resources");
    return g_orig_res_load(path, method);
}
inline void* res_load_t_hook(void* path, void* type, void* method) {
    note_load(path, "resources<T>");
    return g_orig_res_load_t(path, type, method);
}

// Player_move_c builds "OnGroundWeaponEffects/<prefab>_OnGroundEffect" from a
// weapon prefab name in three methods (preload 0x47C74A0, play 0x47EFA0C,
// get 0x4809F88). The mapped prefab name is swapped for the donor's.
using GroundFn = void* (*)(void* self, void* name, void* method);
struct GroundHook {
    const char* method;
    uintptr_t rva;
    GroundFn orig;
};
inline GroundHook g_ground[3] = {
    {"上丐丂丅世业专一丗", 0x47C74A0u, nullptr},
    {"东万丘三世上丕三万", 0x47EFA0Cu, nullptr},
    {"东与丁丝不专丗且丟", 0x4809F88u, nullptr},
};

inline void* remap_prefab(void* name) {
    if (name == nullptr) return name;
    std::string to;
    {
        std::lock_guard<std::mutex> lock(g_prefab_mutex);
        if (g_prefab_remap.empty()) return name;
        const auto it = g_prefab_remap.find(il2cpp::to_utf8(name, 64u));
        if (it == g_prefab_remap.end()) return name;
        to = it->second;
    }
    void* s = il2cpp::string_new(to.c_str());
    return s != nullptr ? s : name;
}

template <int I>
void* ground_hook(void* self, void* name, void* method) {
    return g_ground[I].orig != nullptr ? g_ground[I].orig(self, remap_prefab(name), method)
                                       : nullptr;
}

inline void install_ground(uintptr_t base) {
    void* hooks[3] = {reinterpret_cast<void*>(&ground_hook<0>),
                      reinterpret_cast<void*>(&ground_hook<1>),
                      reinterpret_cast<void*>(&ground_hook<2>)};
    int ok = 0;
    for (int i = 0; i < 3; ++i) {
        void* info = il2cpp::find_method_info("", "Player_move_c", g_ground[i].method, 1);
        void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
        if (ptr != reinterpret_cast<void*>(base + g_ground[i].rva)) {
            LOGE("23.1.3-weapon-attrs: Player_move_c.%s resolved to %p, expected %p",
                 g_ground[i].method, ptr, reinterpret_cast<void*>(base + g_ground[i].rva));
            continue;
        }
        if (hook::install({"", "Player_move_c", g_ground[i].method, 1}, hooks[i],
                          reinterpret_cast<void**>(&g_ground[i].orig), true)) {
            ++ok;
        }
    }
    LOGI("23.1.3-weapon-attrs: on-ground effect hooks %d/3", ok);
}

inline void install_load_trace(uintptr_t base) {
    struct T {
        uintptr_t rva;
        uint32_t prologue;
        void* hook;
        void** orig;
    } targets[] = {
        {0x209BA48u, 0xA9BE53F5u, reinterpret_cast<void*>(&bundle_load_hook),
         reinterpret_cast<void**>(&g_orig_bundle_load)},
        {0x46995C8u, 0xF81D0FF6u, reinterpret_cast<void*>(&bundle_load_t_hook),
         reinterpret_cast<void**>(&g_orig_bundle_load_t)},
        {0x44412FCu, 0u, reinterpret_cast<void*>(&res_load_hook),
         reinterpret_cast<void**>(&g_orig_res_load)},
        {0x4440D60u, 0u, reinterpret_cast<void*>(&res_load_t_hook),
         reinterpret_cast<void**>(&g_orig_res_load_t)},
    };
    int ok = 0;
    for (const T& t : targets) {
        void* addr = reinterpret_cast<void*>(base + t.rva);
        if (t.prologue != 0u && *reinterpret_cast<const uint32_t*>(addr) != t.prologue) continue;
        if (shadowhook_hook_func_addr(addr, t.hook, t.orig) != nullptr) ++ok;
    }
    LOGI("23.1.3-weapon-attrs: asset load trace hooks %d/4 (active only with trace-loads)", ok);
}

// ------------------------------------------------- explosions on the ground
// Rocket's explosion method 0x32CF598(rocket, name) takes "Explosions/<name>"
// from the effect pool (0x36DA918) and puts it where the rocket is (transform at
// Rocket+0x1C8). Paths listed in ground-snap are then dropped onto the floor
// below and turned to the rocket's heading, so on-ground effects used as an
// explosion (asset-alias) do not hang in the air. Damage stays at the rocket.
struct Vec3 { float x, y, z; };
struct Quat { float x, y, z, w; };
constexpr uintptr_t kPoolGetRva = 0x36DA918u;
constexpr uintptr_t kRocketExplodeRva = 0x32CF598u;
constexpr size_t kRocketTransformOffset = 0x1C8u;
constexpr float kGroundSearch = 60.0f;
using PoolGetFn = void* (*)(void* self, void* path, void* method);
using RocketExplodeFn = void (*)(void* self, void* name, void* method);
using Ray5Fn = bool (*)(Vec3, Vec3, void*, float, int32_t, void*);
using Ray6Fn = bool (*)(Vec3, Vec3, void*, float, int32_t, int32_t, void*);
inline PoolGetFn g_orig_pool_get = nullptr;
inline RocketExplodeFn g_orig_rocket_explode = nullptr;
inline Vec3 (*g_tr_get_position)(void*, void*) = nullptr;
inline void (*g_tr_set_position)(void*, Vec3, void*) = nullptr;
inline Vec3 (*g_tr_get_forward)(void*, void*) = nullptr;
inline void (*g_tr_set_rotation)(void*, Quat, void*) = nullptr;
inline Ray5Fn g_ray5 = nullptr;
inline Ray6Fn g_ray6 = nullptr;
inline thread_local bool t_exploding = false;
inline thread_local void* t_snap = nullptr;
inline thread_local GroundSnap t_snap_rule;
inline int g_snap_logs = 0;

inline void* pool_get_hook(void* self, void* path, void* method) {
    void* go = g_orig_pool_get(self, path, method);
    if (t_exploding && go != nullptr && path != nullptr) {
        const auto it = g_ground_snap.find(il2cpp::to_utf8(path, 120u));
        if (it != g_ground_snap.end()) {
            t_snap = go;
            t_snap_rule = it->second;
        }
    }
    return go;
}

// Rocket jump for chain projectiles (v11.23). The stock hit handler (0x32D4B0C)
// calls the explosion alone for typeFly 9 and explosion + self push (0x32D4FDC,
// ending in Player_move_c 0x4838120) for the others. Same arguments as there.
constexpr uintptr_t kRocketPlayerRva = 0x32CB280u;
constexpr uintptr_t kSelfPushRva = 0x4838120u;
inline int g_jump_logs = 0;
inline void chain_rocket_jump(void* self) {
    if (g_rocket_jump.empty() || self == nullptr || !g_loaded || gettid() != g_main_tid ||
        g_component_go == nullptr) return;
    auto* r = static_cast<char*>(self);
    void* settings = *reinterpret_cast<void**>(r + 0x28);
    if (settings == nullptr || r[0x128] == 0) return;  // not the owner's rocket
    if (*reinterpret_cast<int32_t*>(static_cast<char*>(settings) + 0x48) != 9) return;
    void* go = g_component_go(settings, nullptr);
    if (go == nullptr || g_rocket_jump.count(rocket_num_of(go)) == 0) return;
    void* tr = *reinterpret_cast<void**>(r + kRocketTransformOffset);
    void* player = at<void* (*)(void*, void*)>(kRocketPlayerRva)(self, nullptr);
    if (tr == nullptr || player == nullptr) return;
    const Vec3 pos = g_tr_get_position(tr, nullptr);
    const float radius = *reinterpret_cast<float*>(r + 0x94);
    const float force = *reinterpret_cast<float*>(r + 0x98);
    const float force_self = *reinterpret_cast<float*>(r + 0x9c);
    at<void (*)(void*, Vec3, float, float, float, bool, bool, void*)>(kSelfPushRva)(
        player, pos, radius, force, force_self, true, true, nullptr);
    if (g_jump_logs < 6) {
        ++g_jump_logs;
        LOGI("23.1.3-weapon-attrs: chain rocket jump, radius %g force %g", radius, force_self);
    }
}

inline void rocket_explode_hook(void* self, void* name, void* method) {
    chain_rocket_jump(self);
    t_snap = nullptr;
    t_exploding = g_loaded && !g_ground_snap.empty() && gettid() == g_main_tid;
    g_orig_rocket_explode(self, name, method);
    t_exploding = false;
    void* go = t_snap;
    t_snap = nullptr;
    if (go == nullptr || self == nullptr) return;
    void* tr = at<void* (*)(void*, void*)>(kGoTransformRva)(go, nullptr);
    if (tr == nullptr) return;
    const Vec3 pos = g_tr_get_position(tr, nullptr);
    alignas(8) uint8_t hit[64] = {};  // RaycastHit: point first
    const Vec3 down{0.0f, -1.0f, 0.0f};
    const bool ok = g_ray6 != nullptr ? g_ray6(pos, down, hit, kGroundSearch, -5, 1, nullptr)
                                      : g_ray5(pos, down, hit, kGroundSearch, -5, nullptr);
    Vec3 to{pos.x, pos.y - 1000.0f, pos.z};  // no floor below: out of sight
    if (ok) {
        std::memcpy(&to, hit, sizeof(to));
        to.y += t_snap_rule.lift;
    }
    g_tr_set_position(tr, to, nullptr);
    void* rocket_tr = *reinterpret_cast<void**>(static_cast<char*>(self) + kRocketTransformOffset);
    if (rocket_tr != nullptr) {
        const Vec3 f = g_tr_get_forward(rocket_tr, nullptr);
        if (f.x * f.x + f.z * f.z > 1e-4f) {
            const float half = std::atan2(f.x, f.z) * 0.5f;
            // yaw * pitch. The stock game shows on-ground effects pitched 90 degrees
            // (Player_move_c 0x47C74A0: localRotation = Euler(90, 0, 0)).
            const float p = t_snap_rule.pitch * 0.00872664626f;  // half, radians
            const float sy = std::sin(half), cy = std::cos(half), sp = std::sin(p), cp = std::cos(p);
            g_tr_set_rotation(tr, Quat{cy * sp, sy * cp, -sy * sp, cy * cp}, nullptr);
        }
    }
    if (g_snap_logs < 12) {
        ++g_snap_logs;
        LOGI("23.1.3-weapon-attrs: SNAP %s (%.1f %.1f %.1f) floor=%d y=%.2f", obj_name(go).c_str(),
             pos.x, pos.y, pos.z, ok ? 1 : 0, to.y);
    }
}

inline void install_ground_snap(uintptr_t base) {
    auto bind = [](auto& fn, const char* name, int args) {
        void* m = il2cpp::find_method_info("UnityEngine", "Transform", name, args);
        fn = m != nullptr ? reinterpret_cast<std::decay_t<decltype(fn)>>(il2cpp::method_pointer(m))
                          : nullptr;
    };
    bind(g_tr_get_position, "get_position", 0);
    bind(g_tr_set_position, "set_position", 1);
    bind(g_tr_get_forward, "get_forward", 0);
    bind(g_tr_set_rotation, "set_rotation", 1);
    void* physics = il2cpp::find_class("UnityEngine", "Physics");
    void* iter = nullptr;
    while (void* m = physics != nullptr && il2cpp::class_get_methods != nullptr &&
                             g_method_get_name != nullptr && g_method_get_param_count != nullptr &&
                             g_method_get_param != nullptr
                         ? il2cpp::class_get_methods(physics, &iter)
                         : nullptr) {
        const char* n = g_method_get_name(m);
        if (n == nullptr || std::strcmp(n, "Raycast") != 0) continue;
        const uint32_t argc = g_method_get_param_count(m);
        if (argc != 5u && argc != 6u) continue;
        auto is = [&](uint32_t i, const char* t) {
            return type_text(g_method_get_param(m, i)).find(t) != std::string::npos;
        };
        if (!is(0, "UnityEngine.Vector3") || !is(1, "UnityEngine.Vector3") ||
            !is(2, "UnityEngine.RaycastHit") || !is(3, "System.Single") || !is(4, "System.Int32")) {
            continue;
        }
        void* fn = il2cpp::method_pointer(m);
        if (argc == 6u) g_ray6 = reinterpret_cast<Ray6Fn>(fn);
        else g_ray5 = reinterpret_cast<Ray5Fn>(fn);
    }
    void* pool = reinterpret_cast<void*>(base + kPoolGetRva);
    void* explode = reinterpret_cast<void*>(base + kRocketExplodeRva);
    const bool ready = g_tr_get_position != nullptr && g_tr_set_position != nullptr &&
                       g_tr_get_forward != nullptr && g_tr_set_rotation != nullptr &&
                       (g_ray5 != nullptr || g_ray6 != nullptr) &&
                       *reinterpret_cast<const uint32_t*>(pool) == 0x6DB83BEFu &&
                       *reinterpret_cast<const uint32_t*>(explode) == 0xD10283FFu;
    const bool ok = ready &&
                    shadowhook_hook_func_addr(pool, reinterpret_cast<void*>(&pool_get_hook),
                                              reinterpret_cast<void**>(&g_orig_pool_get)) != nullptr &&
                    shadowhook_hook_func_addr(explode, reinterpret_cast<void*>(&rocket_explode_hook),
                                              reinterpret_cast<void**>(&g_orig_rocket_explode)) != nullptr;
    LOGI("23.1.3-weapon-attrs: ground-snap %s (ray5=%d ray6=%d)", ok ? "armed" : "OFF",
         g_ray5 != nullptr ? 1 : 0, g_ray6 != nullptr ? 1 : 0);
}

// -------------------------------------------------- Turret gadget (v11.21)
// Gadget info 丞丏丂下丗丘业丆万: id string +0x68, duration 0x2CFB140, cooldown
// 0x2CFB3C8. TurretController_Minigun casts one ray per shot (0x450475C: from
// shotPoint +0x1D0, spread +0x1E8; returns the hit point) and hits the target
// through TurretController 0x1DF435C. Only the owner's client gets that far.
using GadgetTimeFn = float (*)(void* self, void* method);
using TurretRayFn = Vec3 (*)(void* self, void* method);
using TurretHitFn = void (*)(void* self, void* target, void* method);
inline GadgetTimeFn g_orig_gadget_duration = nullptr, g_orig_gadget_cooldown = nullptr;
inline TurretRayFn g_orig_turret_ray = nullptr;
inline TurretHitFn g_orig_turret_hit = nullptr;
inline void* (*g_overlap_sphere)(Vec3, float, int32_t, void*) = nullptr;
inline thread_local void* t_turret = nullptr;
inline thread_local void* t_turret_target = nullptr;
inline int g_turret_logs = 0;

inline GadgetStat* gadget_stat(void* info) {
    if (!g_loaded || g_gadget_stat.empty() || info == nullptr) return nullptr;
    void* id = *reinterpret_cast<void**>(static_cast<char*>(info) + 0x68);
    if (id == nullptr) return nullptr;
    const auto it = g_gadget_stat.find(il2cpp::to_utf8(id, 64u));
    return it != g_gadget_stat.end() ? &it->second : nullptr;
}
inline float gadget_duration_hook(void* self, void* method) {
    const float v = g_orig_gadget_duration(self, method);
    GadgetStat* g = gadget_stat(self);
    if (g == nullptr || g->duration < 0.0f) return v;
    if (!g->seen_a) {
        g->seen_a = true;
        LOGI("23.1.3-weapon-attrs: GADGET duration %g -> %g", v, g->duration);
    }
    return g->duration;
}
inline float gadget_cooldown_hook(void* self, void* method) {
    const float v = g_orig_gadget_cooldown(self, method);
    GadgetStat* g = gadget_stat(self);
    if (g == nullptr || g->cooldown < 0.0f) return v;
    if (!g->seen_b) {
        g->seen_b = true;
        LOGI("23.1.3-weapon-attrs: GADGET cooldown %g -> %g", v, g->cooldown);
    }
    return g->cooldown;
}

// The turret whose shot is being applied (gadget_buffs: own turrets spare each other).
inline void* g_turret_shooter = nullptr;
inline void turret_hit_hook(void* self, void* target, void* method) {
    if (t_turret == self) t_turret_target = target;
    void* before = g_turret_shooter;
    g_turret_shooter = self;
    g_orig_turret_hit(self, target, method);
    g_turret_shooter = before;
}

// Extra victims (splash, piercing) must be living enemies of the turret's owner.
inline bool turret_enemy(void* target, void* owner) {
    if (target == nullptr || owner == nullptr) return false;
    void* k = il2cpp::object_get_class(target);
    void* enemy = il2cpp::class_get_method_from_name(k, "IsEnemyTo", 1);
    void* dead = il2cpp::class_get_method_from_name(k, "IsDead", 0);
    if (enemy == nullptr || dead == nullptr) return false;
    return !reinterpret_cast<bool (*)(void*, void*)>(il2cpp::method_pointer(dead))(target, dead) &&
           reinterpret_cast<bool (*)(void*, void*, void*)>(il2cpp::method_pointer(enemy))(target, owner, enemy);
}

inline Vec3 turret_ray_hook(void* self, void* method) {
    if (!g_loaded || !g_turret_shot.on || self == nullptr) return g_orig_turret_ray(self, method);
    const TurretShot cfg = g_turret_shot;
    char* me = static_cast<char*>(self);
    float& spread = *reinterpret_cast<float*>(me + 0x1E8);
    const float spread0 = spread;
    Vec3 result{};
    int hits = 0, pierced = 0, splashed = 0;
    for (int i = 0; i < cfg.pellets; ++i) {
        if (i > 0) spread = spread0 * cfg.spread;
        t_turret = self;
        t_turret_target = nullptr;
        const Vec3 p = g_orig_turret_ray(self, method);
        t_turret = nullptr;
        spread = spread0;
        if (i == 0) result = p;
        void* first = t_turret_target;
        if (first == nullptr) continue;
        ++hits;
        void* owner = *reinterpret_cast<void**>(me + 0xE8);
        void* muzzle = *reinterpret_cast<void**>(me + 0x1D0);
        const int32_t mask = at<int32_t (*)(void*)>(0x3F9ABB4u)(nullptr);
        std::vector<void*> done{first};
        auto strike = [&](void* collider) -> bool {  // false: not an enemy (a wall)
            void* t = collider != nullptr ? at<void* (*)(void*, void*)>(0x30B31D4u)(collider, nullptr) : nullptr;
            if (t == nullptr) return false;
            if (t == self) return true;
            for (void* d : done) {
                if (d == t) return true;
            }
            if (!turret_enemy(t, owner)) return true;
            done.push_back(t);
            g_orig_turret_hit(self, t, nullptr);
            return true;
        };
        if (cfg.pierce > 0 && muzzle != nullptr) {
            const Vec3 o = g_tr_get_position(muzzle, nullptr);
            Vec3 d{p.x - o.x, p.y - o.y, p.z - o.z};
            const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (len > 0.01f) {
                d = {d.x / len, d.y / len, d.z / len};
                Vec3 from{p.x + d.x * 0.05f, p.y + d.y * 0.05f, p.z + d.z * 0.05f};
                // a body may have several colliders, so allow more steps than victims
                for (int step = 0; step < cfg.pierce * 3 && pierced < cfg.pierce * cfg.pellets; ++step) {
                    struct { Vec3 o, d; } ray{from, d};
                    alignas(8) uint8_t hit[64] = {};
                    if (!at<bool (*)(void*, void*, float, int32_t, void*)>(0x45A9258u)(&ray, hit, 60.0f, mask, nullptr)) break;
                    Vec3 h;
                    std::memcpy(&h, hit, sizeof(h));
                    const size_t before = done.size();
                    if (!strike(at<void* (*)(void*, void*)>(0x45AB17Cu)(hit, nullptr))) break;
                    pierced += static_cast<int>(done.size() - before);
                    if (done.size() > static_cast<size_t>(cfg.pierce)) break;
                    from = {h.x + d.x * 0.1f, h.y + d.y * 0.1f, h.z + d.z * 0.1f};
                }
            }
        }
        if (cfg.area > 0.0f && splashed == 0 && g_overlap_sphere != nullptr) {
            void* arr = g_overlap_sphere(p, cfg.area, mask, nullptr);
            const uintptr_t n = arr != nullptr ? *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 0x18) : 0u;
            const size_t before = done.size();
            for (uintptr_t c = 0; c < n && c < 128u; ++c) {
                strike(reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20)[c]);
            }
            splashed += static_cast<int>(done.size() - before);
        }
    }
    if (hits > 0 && (g_turret_logs < 4 || ((pierced > 0 || splashed > 0) && g_turret_logs < 14))) {
        ++g_turret_logs;
        LOGI("23.1.3-weapon-attrs: TURRET shot: %d/%d rays hit, %d pierced, %d splashed", hits, cfg.pellets,
             pierced, splashed);
    }
    return result;
}

inline void install_turret(uintptr_t base) {
    void* physics = il2cpp::find_class("UnityEngine", "Physics");
    void* iter = nullptr;
    while (void* m = physics != nullptr && il2cpp::class_get_methods != nullptr && g_method_get_name != nullptr &&
                             g_method_get_param_count != nullptr && g_method_get_param != nullptr
                         ? il2cpp::class_get_methods(physics, &iter)
                         : nullptr) {
        const char* n = g_method_get_name(m);
        if (n == nullptr || std::strcmp(n, "OverlapSphere") != 0 || g_method_get_param_count(m) != 3u) continue;
        if (type_text(g_method_get_param(m, 2)) != "System.Int32") continue;
        g_overlap_sphere = reinterpret_cast<decltype(g_overlap_sphere)>(il2cpp::method_pointer(m));
    }
    struct { uintptr_t rva; uint32_t op; void* hook; void** orig; } hooks[] = {
        {0x2CFB140u, 0xA9BD5BF7u, reinterpret_cast<void*>(&gadget_duration_hook), reinterpret_cast<void**>(&g_orig_gadget_duration)},
        {0x2CFB3C8u, 0xA9BD5BF7u, reinterpret_cast<void*>(&gadget_cooldown_hook), reinterpret_cast<void**>(&g_orig_gadget_cooldown)},
        {0x1DF435Cu, 0x6DBB2BEBu, reinterpret_cast<void*>(&turret_hit_hook), reinterpret_cast<void**>(&g_orig_turret_hit)},
        {0x450475Cu, 0xD103C3FFu, reinterpret_cast<void*>(&turret_ray_hook), reinterpret_cast<void**>(&g_orig_turret_ray)},
    };
    int n = 0;
    for (const auto& h : hooks) {
        void* p = reinterpret_cast<void*>(base + h.rva);
        if (h.rva == 0x450475Cu && (g_orig_turret_hit == nullptr || g_tr_get_position == nullptr)) continue;
        if (*reinterpret_cast<const uint32_t*>(p) == h.op && shadowhook_hook_func_addr(p, h.hook, h.orig) != nullptr) ++n;
    }
    LOGI("23.1.3-weapon-attrs: turret/gadget hooks %d/4 (splash %d)", n, g_overlap_sphere != nullptr ? 1 : 0);
}

inline bool verify(const char* klass, const char* method, uintptr_t base, uintptr_t rva) {
    void* info = il2cpp::find_method_info("", klass, method, 0);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    if (ptr != reinterpret_cast<void*>(base + rva)) {
        LOGE("23.1.3-weapon-attrs: %s::%s resolved to %p, expected %p", klass, method, ptr,
             reinterpret_cast<void*>(base + rva));
        return false;
    }
    return true;
}

inline bool install(uintptr_t base) {
    if (base == 0u) return false;
    if (!resolve_extras()) {
        LOGE("23.1.3-weapon-attrs: IL2CPP field/array exports missing; not armed");
        return false;
    }
    g_get_record = reinterpret_cast<GetRecordFn>(base + kGetRecordRva);
    g_base = base;
    void* by_tag = il2cpp::find_method_info("", "丆丛专丙丄不丌且丈", "丅东丕丟丞丕丏丅丘", 1);
    if (by_tag != nullptr &&
        il2cpp::method_pointer(by_tag) == reinterpret_cast<void*>(base + kRecordByTagRva)) {
        g_record_by_tag = reinterpret_cast<RecordByTagFn>(base + kRecordByTagRva);
    } else {
        LOGW("23.1.3-weapon-attrs: ItemRecord-by-tag lookup not verified; shop icons only"
             " follow loaded weapons");
    }
    int armed = 0;
    if (verify("WeaponSounds", "Awake", base, kAwakeRva) &&
        hook::install({"", "WeaponSounds", "Awake", 0}, reinterpret_cast<void*>(&awake_hook),
                      reinterpret_cast<void**>(&g_orig_awake), true)) {
        ++armed;
    }
    if (verify("ItemRecord", "get_InShopEffects", base, kRecordEffectsRva) &&
        hook::install({"", "ItemRecord", "get_InShopEffects", 0},
                      reinterpret_cast<void*>(&effects_hook),
                      reinterpret_cast<void**>(&g_orig_effects), true)) {
        ++armed;
    }
    install_load_trace(base);
    install_rocket_hook();
    install_ground(base);
    install_ground_snap(base);
    install_turret(base);
    void* hooks[4] = {reinterpret_cast<void*>(&balance_hook<0>),
                      reinterpret_cast<void*>(&balance_hook<1>),
                      reinterpret_cast<void*>(&balance_hook<2>),
                      reinterpret_cast<void*>(&balance_hook<3>)};
    int balance = 0;
    for (int i = 0; i < 4; ++i) {
        void* info = il2cpp::find_method_info("", "BalanceController", g_balance[i].name, 1);
        void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
        if (ptr != reinterpret_cast<void*>(base + g_balance[i].rva)) {
            LOGE("23.1.3-weapon-attrs: BalanceController.%s resolved to %p, expected %p",
                 g_balance[i].name, ptr, reinterpret_cast<void*>(base + g_balance[i].rva));
            continue;
        }
        if (hook::install({"", "BalanceController", g_balance[i].name, 1}, hooks[i],
                          reinterpret_cast<void**>(&g_balance[i].orig), true)) {
            ++balance;
        }
    }
    struct MobilityHook {
        const char* name;
        uintptr_t rva;
        void* hook;
        void** orig;
    } mob[] = {
        {"万丆下丞上丆与丄丕", 0x4719D70u,
         reinterpret_cast<void*>(&mobility_num_hook), reinterpret_cast<void**>(&g_orig_mobility_num)},
        {"丘丛丂丂三丏丝丌丛", 0x4719CB8u,
         reinterpret_cast<void*>(&mobility_speed_hook), reinterpret_cast<void**>(&g_orig_mobility_speed)},
        {"一丞丗上与丂丑丐丕", 0x4719908u,
         reinterpret_cast<void*>(&damage_coef_hook), reinterpret_cast<void**>(&g_orig_damage_coef)},
        {"丁上丂丏丁丄丙下业", 0x4719C0Cu,
         reinterpret_cast<void*>(&firerate_num_hook), reinterpret_cast<void**>(&g_orig_firerate_num)},
    };
    int mobility = 0;
    for (const MobilityHook& h : mob) {
        void* info = il2cpp::find_method_info("", "BalanceController", h.name, 1);
        void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
        if (ptr != reinterpret_cast<void*>(base + h.rva)) {
            LOGE("23.1.3-weapon-attrs: BalanceController mobility getter resolved to %p, expected %p",
                 ptr, reinterpret_cast<void*>(base + h.rva));
            continue;
        }
        if (hook::install({"", "BalanceController", h.name, 1}, h.hook, h.orig, true)) ++mobility;
    }
    LOGI("23.1.3-weapon-attrs: mobility/damage/fire rate hooks %d/4", mobility);
    LOGI("23.1.3-weapon-attrs: armed %d/2 + balance %d/4 (table %s, built-in default if absent)",
         armed, balance, kTablePath);
    return armed > 0;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace weapon_attrs_2313
