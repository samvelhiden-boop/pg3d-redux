#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- gadget buffs.
//
//   Fire Mushroom  we burn too (health only, never the last point); +100% damage, Rage
//   Pet Booster    pet x10 damage and x10 tougher (stock x2 / x0.5), Rage; its
//                  endless duration is in the weapon table
//   Guardian       three drones
//   Turret         up to three at a time in Arena, one (stock) everywhere else
//   Siege Minigun  no damage while reloading
//   Dark Woods Spirit Set  the vampire (see below)
//   Dispenser      (Armor Generator) heals health too, even with full armor
// -----------------------------------------------------------------------------

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "elf_sym.h"
#include "gallery_almanach_2313.h"
#include "il2cpp.h"
#include "log.h"
#include "shadowhook.h"
#include "weapon_attrs_2313.h"
#include "wear_buffs_2313.h"

namespace gadget_buffs_2313 {
namespace detail {

using wear_buffs_2313::detail::at;
using wear_buffs_2313::detail::now_ms;
using wear_buffs_2313::detail::ptr_at;
using wear_buffs_2313::detail::str;
namespace g = gallery_almanach_2313::detail;

constexpr float kMushroomDamage = 1.0f;
constexpr float kBurnShare = 0.04f;  // of max health, every 2 s
constexpr float kRagePerKill = 0.2f;
constexpr int kRageMax = 5;
constexpr int kPetEffect = 7;

// Weak handles: a dead object reads as null.
inline uint32_t (*g_weak_new)(void*, bool) = nullptr;
inline void* (*g_target)(uint32_t) = nullptr;
inline void (*g_free)(uint32_t) = nullptr;

struct Weak {
    uint32_t h = 0;
    void set(void* o) {
        if (h != 0) g_free(h);
        h = o != nullptr ? g_weak_new(o, false) : 0;
    }
    void* get() const {
        void* o = h != 0 ? g_target(h) : nullptr;
        return g::g_unity.ok() && g::alive(o) ? o : nullptr;
    }
};

inline float timer_get(void* t) { return t ? at<float (*)(void*, const void*)>(0x2E7B9C0u)(t, nullptr) : 0.0f; }
inline void timer_set(void* t, float v) {
    if (t) at<void (*)(void*, float, const void*)>(0x2E7BA8Cu)(t, v, nullptr);
}
inline bool is_mine(void* player) {
    return player != nullptr && at<bool (*)(void*, const void*)>(0x47B3204u)(player, nullptr);
}
inline bool effect_on(void* player, int32_t e) {
    return ptr_at(player, 0xC20) != nullptr &&
           at<bool (*)(void*, int32_t, const void*)>(0x47E3520u)(player, e, nullptr);
}
inline std::string gadget_id(void* gadget) {
    char* k = *reinterpret_cast<char**>(gadget);
    auto fn = *reinterpret_cast<void* (**)(void*, const void*)>(k + 0x1C8);
    void* info = fn(gadget, *reinterpret_cast<const void**>(k + 0x1D0));
    return str(ptr_at(info, 0x68));
}

// ------------------------------------------------- damage: Fire Mushroom, Rage
inline int64_t g_mushroom_ms = -100000;
inline int g_kills = 0;
inline bool g_was_on = false;

inline bool mushroom_on() { return now_ms() - g_mushroom_ms < 400; }

inline void* local_player() {
    static void* klass = il2cpp::find_class("", "WeaponManager");
    return klass != nullptr ? ptr_at(ptr_at(ptr_at(klass, 0xB8), 0x230), 0x48) : nullptr;
}
inline bool pet_on() {
    void* p = local_player();
    return g::g_unity.ok() && g::alive(p) && effect_on(p, kPetEffect);
}
inline bool rage_on() {
    const bool on = mushroom_on() || pet_on();
    if (on != g_was_on) {
        g_was_on = on;
        g_kills = 0;
        LOGI("23.1.3-gadget-buffs: rage %s", on ? "on" : "off");
    }
    return on;
}
inline float sword_bonus();
inline float damage_bonus() {
    float r = (mushroom_on() ? kMushroomDamage : 0.0f) + sword_bonus();
    if (rage_on()) r += kRagePerKill * static_cast<float>(std::min(g_kills, kRageMax));
    return r;
}

inline void (*o_kill)(void*, void*, void*, const void*) = nullptr;
inline void h_kill(void* self, void* weapon, void* killer, const void* m) {
    o_kill(self, weapon, killer, m);
    if (is_mine(killer) && rage_on()) {
        ++g_kills;
        LOGI("23.1.3-gadget-buffs: rage kills %d", g_kills);
    }
}

inline void (*o_mush_update)(void*, const void*) = nullptr;
inline void h_mush_update(void* self, const void* m) {
    if (self != nullptr && timer_get(ptr_at(self, 0x18)) > 0.0f) g_mushroom_ms = now_ms();
    o_mush_update(self, m);
}
inline void (*o_mush_tick)(void*, void*, const void*) = nullptr;
inline void h_mush_tick(void* player, void* info, const void* m) {
    o_mush_tick(player, info, m);
    if (!is_mine(player)) return;
    void* hp = ptr_at(player, 0xE00);
    const float health = timer_get(hp);
    const float hit = at<float (*)(void*, const void*)>(0x47D21B4u)(player, nullptr) * kBurnShare;
    if (health <= 1.0f || hit <= 0.0f) return;
    timer_set(hp, std::max(1.0f, health - hit));
    LOGI("23.1.3-gadget-buffs: mushroom burn %.1f -> %.1f", health, timer_get(hp));
}

// ----------------------------------------------------------------- Pet Booster
inline float (*o_pet_attack)(void*, const void*) = nullptr;
inline float h_pet_attack(void* self, const void* m) {
    const float r = o_pet_attack(self, m);
    return self != nullptr && effect_on(ptr_at(self, 0x100), kPetEffect) ? r * 5.0f : r;
}
inline void (*o_pet_hit)(void*, float, int32_t, const void*) = nullptr;
inline void h_pet_hit(void* self, float dmg, int32_t id, const void* m) {
    if (self != nullptr && effect_on(ptr_at(self, 0x100), kPetEffect)) dmg *= 0.2f;
    o_pet_hit(self, dmg, id, m);
}

// -------------------------------------------------------------------- Guardian
inline Weak g_drone[3];

inline void set_obj(void* o, uintptr_t off, void* v) {
    void** slot = reinterpret_cast<void**>(static_cast<char*>(o) + off);
    *slot = v;
    at<void (*)(void*, void*)>(0x1291E78u)(slot, v);  // GC write barrier
}

inline void (*o_drone_spawn)(void*, void*, const void*) = nullptr;
inline void h_drone_spawn(void* player, void* info, const void* m) {
    for (Weak& d : g_drone) {
        set_obj(player, 0xDE0, nullptr);
        o_drone_spawn(player, info, m);
        d.set(ptr_at(player, 0xDE0));
    }
    LOGI("23.1.3-gadget-buffs: guardians %d %d %d", g_drone[0].get() != nullptr,
         g_drone[1].get() != nullptr, g_drone[2].get() != nullptr);
}
inline void (*o_drone_remove)(void*, const void*) = nullptr;
inline void h_drone_remove(void* player, const void* m) {
    if (is_mine(player)) {
        for (Weak& d : g_drone) {
            void* go = d.get();
            d.set(nullptr);
            if (go == nullptr) continue;
            set_obj(player, 0xDE0, go);
            o_drone_remove(player, m);
        }
    }
    o_drone_remove(player, m);
}
inline void (*o_drone_late)(void*, const void*) = nullptr;
inline void h_drone_late(void* self, const void* m) {
    o_drone_late(self, m);
    if (!g::g_unity.ok() || !g::alive(self)) return;
    void* go = g::call_obj(g::g_unity.comp_go, self);
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        if (g_drone[i].h != 0 && g_target(g_drone[i].h) == go) n = i;
    }
    void* owner = ptr_at(self, 0x48);
    if (n == 0 || !g::alive(owner) || !g::alive(ptr_at(owner, 0x398))) return;
    struct Quat { float x, y, z, w; };
    const Quat q = at<Quat (*)(void*, const void*)>(0x4442CF0u)(ptr_at(owner, 0x398), nullptr);
    // beside the first one: a little behind, left or right of the player
    const float k = n == 1 ? 1.6f : -1.6f;
    void* t = g::call_obj(g::g_unity.comp_transform, self);
    g::Vec3 p = at<g::Vec3 (*)(void*, const void*)>(0x4442A58u)(t, nullptr);
    p.x += k * (1.0f - 2.0f * (q.y * q.y + q.z * q.z));
    p.y += 0.3f;
    p.z += k * 2.0f * (q.x * q.z - q.w * q.y);
    at<void (*)(void*, g::Vec3, const void*)>(0x4442AF8u)(t, p, nullptr);
}

// ---------------------------------------------------------------------- Turret
inline Weak g_turret[3];  // the Turret; the Christmas Tree has its own three
inline Weak g_trees[3];

// GameConnect's current mode: Arena = 12, ClassicArena = 25.
inline bool in_arena() {
    static void* field = []() -> void* {
        void* k = il2cpp::find_class("", "GameConnect");
        return k != nullptr && il2cpp::class_get_field_from_name != nullptr
                   ? il2cpp::class_get_field_from_name(k, "万丘丌丝一不丒万一")
                   : nullptr;
    }();
    if (field == nullptr || il2cpp::field_static_get_value == nullptr) return false;
    int32_t mode = -1;
    il2cpp::field_static_get_value(field, &mode);
    return mode == 12 || mode == 25;
}

inline void (*o_turret_placed)(void*, void*, const void*) = nullptr;
inline void h_turret_placed(void* gadget, void* turret, const void* m) {
    o_turret_placed(gadget, turret, m);
    if (gadget == nullptr || turret == nullptr) return;
    const std::string id = gadget_id(gadget);
    if (id != "gadget_turret" && id != "gadget_christmastreeturret") return;
    Weak (&g_turret)[3] = id == "gadget_turret" ? detail::g_turret : g_trees;
    if (!in_arena()) {
        LOGI("23.1.3-gadget-buffs: turret placed, one allowed here");
        return;
    }
    Weak* slot = nullptr;
    int count = 0;
    for (Weak& t : g_turret) {
        void* o = t.get();
        if (o == turret) slot = &t;
    }
    for (Weak& t : g_turret) {
        if (slot == nullptr && t.get() == nullptr) slot = &t;
    }
    if (slot == nullptr) slot = &g_turret[0];
    slot->set(turret);
    for (Weak& t : g_turret) count += t.get() != nullptr;
    // The gadget destroys the turret it remembers when the next one is taken out.
    set_obj(gadget, 0x48, nullptr);
    if (count < 3) {
        timer_set(ptr_at(gadget, 0x18), 0.0f);
        set_obj(gadget, 0x28, nullptr);
    }
    LOGI("23.1.3-gadget-buffs: turrets %d", count);
}

// Player_move_c.Update counts turrets of the same name and, from three on, treats
// the player as a cheater: it starts this coroutine (its only use), which drops the
// player 49-98 m straight down every 21-39 s until the match ends. Arena allows our
// three turrets, so there it ends at once for our own player.
inline bool (*o_turret_penalty)(void*, const void*) = nullptr;
inline bool h_turret_penalty(void* self, const void* m) {
    if (self != nullptr && in_arena() && is_mine(ptr_at(self, 0x20))) {
        LOGI("23.1.3-gadget-buffs: turret count penalty stopped");
        return false;
    }
    return o_turret_penalty(self, m);
}

// ------------------------------------------------------ Dispenser (Armor Generator)
// TurretController_ArmorRegeneration tick 0x21E6AD0: every timeRegenerate (+0x18C) s
// the local player within regenerateRadius (+0x188) gets +0x194 armor points. We
// give as many health points on the same clock (Player 0x480B7A4, the MedStation's
// heal), also when the armor is already full.
inline std::unordered_map<void*, float> g_dispenser_next;
inline void (*o_dispenser)(void*, const void*) = nullptr;
inline void h_dispenser(void* self, const void* m) {
    o_dispenser(self, m);
    void* player = local_player();
    if (self == nullptr || !g::g_unity.ok() || !g::alive(self) || !g::alive(player)) return;
    const float now = at<float (*)(const void*)>(0x441F840u)(nullptr);
    float& next = g_dispenser_next[self];
    if (now < next) return;
    char* t = static_cast<char*>(self);
    const float radius = *reinterpret_cast<float*>(t + 0x188);
    const float every = *reinterpret_cast<float*>(t + 0x18C);
    const float amount = *reinterpret_cast<float*>(t + 0x194);
    void* tr = at<void* (*)(void*, const void*)>(0x1DEF7D4u)(self, nullptr);
    void* ptr = ptr_at(player, 0x398);
    if (tr == nullptr || !g::alive(ptr) || amount <= 0.0f) return;
    using PosFn = g::Vec3 (*)(void*, const void*);
    const g::Vec3 a = at<PosFn>(0x4442A58u)(tr, nullptr);
    const g::Vec3 b = at<PosFn>(0x4442A58u)(ptr, nullptr);
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    if (dx * dx + dy * dy + dz * dz > radius * radius) return;
    next = now + std::max(every, 0.25f);
    const bool ok = at<bool (*)(void*, float, int32_t, int32_t, const void*)>(0x480B7A4u)(player, amount, 3, 0, nullptr);
    static int logged = 0;
    if (logged++ < 5) LOGI("23.1.3-gadget-buffs: dispenser heals %.1f (%s)", amount, ok ? "ok" : "full");
}

// ------------------------------------------- weapons that need code (v11.51)
// Current weapon: Player 0x47B98C4 -> WeaponSounds; its tag through the record.
inline std::string weapon_tag(void* player) {
    namespace w = weapon_attrs_2313::detail;
    void* ws = player != nullptr ? at<void* (*)(void*, const void*)>(0x47B98C4u)(player, nullptr) : nullptr;
    return ws != nullptr && w::g_get_record != nullptr ? w::record_tag(w::g_get_record(ws, nullptr)) : std::string();
}

// Sword of Shadows: one-shot (x10) and sure crits only at full charge. The charge
// (0..1) is Player +0xFE4, updated by 0x4823328 while charging; the hit lands
// right after the release, so "full" is kept for a moment.
inline int64_t g_sword_full_ms = -100000;
inline void (*o_charge)(void*, const void*) = nullptr;
inline void h_charge(void* player, const void* m) {
    o_charge(player, m);
    if (!is_mine(player) || weapon_tag(player) != "sword_of_shadows") return;
    void* ws = at<void* (*)(void*, const void*)>(0x47B98C4u)(player, nullptr);
    const float charge = *reinterpret_cast<float*>(static_cast<char*>(player) + 0xFE4);
    const bool full = charge >= 0.999f;
    if (full) g_sword_full_ms = now_ms();
    const bool keep = now_ms() - g_sword_full_ms < 700;
    if (ws != nullptr) *reinterpret_cast<int32_t*>(static_cast<char*>(ws) + 0x434) = keep ? 100 : 0;  // criticalHitChance
}
inline float sword_bonus() {
    if (now_ms() - g_sword_full_ms >= 700) return 0.0f;
    return weapon_tag(local_player()) == "sword_of_shadows" ? 9.0f : 0.0f;
}

// Ritual Revolvers, Poison Darts: a weapon carries one damage-over-time kind, so
// every second shot (shot info filled by 0x4835ED0: +0x140 on, +0x144 kind,
// +0x148 multiplier, +0x14C time) carries bleeding instead of its own.
inline uint32_t g_dot_shots = 0;
inline void (*o_shot_info)(void*, void*, const void*) = nullptr;
inline void h_shot_info(void* player, void* info, const void* m) {
    o_shot_info(player, info, m);
    if (info == nullptr || !is_mine(player)) return;
    const std::string tag = weapon_tag(player);
    if (tag != "RitualRevolvers" && tag != "poison_darts") return;
    char* i = static_cast<char*>(info);
    if (i[0x140] == 0 || (++g_dot_shots & 1u) == 0u) return;
    *reinterpret_cast<int32_t*>(i + 0x144) = 3;  // bleeding
    *reinterpret_cast<float*>(i + 0x148) = 0.08f;
    *reinterpret_cast<float*>(i + 0x14C) = 1.5f;
}

// Rage everywhere (Arena too): the stock kill counter (Player +0x830, by weapon
// name, through 0x481F9DC) only sees player kills. A monster's death
// (BaseBot.PrepareDeath 0x1E463EC) is counted for the local player's weapon.
inline void (*o_mob_death)(void*, uintptr_t, const void*) = nullptr;
inline void h_mob_death(void* bot, uintptr_t arg, const void* m) {
    o_mob_death(bot, arg, m);
    void* player = local_player();
    if (!g::g_unity.ok() || !g::alive(player) || o_kill == nullptr) return;
    void* ws = at<void* (*)(void*, const void*)>(0x47B98C4u)(player, nullptr);
    if (ws == nullptr) return;
    void* name = at<void* (*)(void*, const void*)>(0x1B0B698u)(ws, nullptr);
    if (name == nullptr) return;
    h_kill(player, name, player, nullptr);
    static int logged = 0;
    if (logged++ < 5) LOGI("23.1.3-gadget-buffs: monster kill counted for %s", str(name).c_str());
}

// Time Machine (class 丅一丂丂丄丐丘丗丘, activate 0x2CE7638): three rewinds in a row,
// then the cooldown. Activation starts the cooldown (timer +0x10, max +0x20) at once;
// after the 1st and 2nd use it is cleared.
inline int g_timewatch_uses = 0;
inline void (*o_timewatch)(void*, const void*) = nullptr;
inline void h_timewatch(void* gadget, const void* m) {
    o_timewatch(gadget, m);
    if (gadget == nullptr) return;
    g_timewatch_uses = (g_timewatch_uses + 1) % 3;
    if (g_timewatch_uses != 0) {
        timer_set(ptr_at(gadget, 0x10), 0.0f);
        set_obj(gadget, 0x20, nullptr);
    }
    LOGI("23.1.3-gadget-buffs: time machine use, %d more before cooldown", g_timewatch_uses == 0 ? 0 : 3 - g_timewatch_uses);
}

// One-Punch Gauntlet: the super punch is a WeaponUltimateAbility (+0x500, flag
// +0x508) charged by hits; "is it ready" (Player 0x47BBEBC) is always yes.
inline bool (*o_ultimate_ready)(void*, void*, const void*) = nullptr;
inline bool h_ultimate_ready(void* player, void* ws, const void* m) {
    namespace w = weapon_attrs_2313::detail;
    const bool ready = o_ultimate_ready(player, ws, m);
    if (ready || ws == nullptr || ptr_at(ws, 0x500) == nullptr || w::g_get_record == nullptr ||
        static_cast<char*>(ws)[0x508] == 0) return ready;
    return w::record_tag(w::g_get_record(ws, nullptr)) == "one_punch_glove";
}

// Triple Musket: a fan of three shots. A shotgun's pellets (Player 0x48302F0 and
// 0x4831DBC) are rays through random screen points (Camera.ScreenPointToRay
// 0x441C300); every third pellet goes left, straight, right.
struct Ray { g::Vec3 origin, direction; };
constexpr float kFanShare = 0.2f;  // of the screen width
inline bool g_fan = false;
inline int g_fan_pellet = 0;
inline Ray (*o_screen_ray)(void*, g::Vec3, const void*) = nullptr;
inline Ray h_screen_ray(void* camera, g::Vec3 pos, const void* m) {
    if (g_fan) {
        pos.x += static_cast<float>(g_fan_pellet++ % 3 - 1) * kFanShare *
                 static_cast<float>(at<int32_t (*)(const void*)>(0x44161CCu)(nullptr));
    }
    return o_screen_ray(camera, pos, m);
}
using PelletsFn = void (*)(void*, void*, const void*);
inline PelletsFn o_pellets_a = nullptr, o_pellets_b = nullptr;
inline void fan_pellets(PelletsFn orig, void* player, void* ws, const void* m) {
    g_fan = is_mine(player) && weapon_tag(player) == "triple_musket";
    g_fan_pellet = 0;
    orig(player, ws, m);
    if (g_fan) {
        static int logged = 0;
        if (logged++ < 3) LOGI("23.1.3-gadget-buffs: musket fan, %d pellets", g_fan_pellet);
    }
    g_fan = false;
}
inline void h_pellets_a(void* p, void* ws, const void* m) { fan_pellets(o_pellets_a, p, ws, m); }
inline void h_pellets_b(void* p, void* ws, const void* m) { fan_pellets(o_pellets_b, p, ws, m); }

// ------------------------------------------------- Dark Woods Spirit Set: vampire
// Every weapon in hand steals life (WeaponSounds isDamageHeal +0x1E9, multiplier
// +0x1EC). Bleeding is ticked by the attacker's client with damage kind 17:
//   on us        PlayerDamageable.ApplyDamage 0x4769128 -> heals instead
//   on enemies   Player's list of running DOTs, entry.setCount 0x20CE4D4 once a
//                tick (kind +0x20, ticks left +0x18) -> heals us
constexpr int32_t kBleedDamage = 17;
inline int32_t view_id(void* pv) {
    return pv != nullptr ? at<int32_t (*)(void*, const void*)>(0x4471EA8u)(pv, nullptr) : -1;
}
constexpr float kVampireSteal = 0.15f;
constexpr float kExoReflect = 0.25f;
constexpr float kBleedSelfShare = 0.04f;   // of max health, at least
constexpr float kBleedEnemyShare = 0.04f;  // of max health per tick per enemy

inline bool vampire() {
    return wear_buffs_2313::detail::worn().vampire && !wear_buffs_2313::detail::no_bonus();
}
inline float max_health(void* player) {
    return at<float (*)(void*, const void*)>(0x47D21B4u)(player, nullptr);
}
inline bool give_health(void* player, float amount) {
    return at<bool (*)(void*, float, int32_t, int32_t, const void*)>(0x480B7A4u)(player, amount, 1, 1, nullptr);
}

struct Stolen { Weak ws; uint8_t flag; float mult; };
inline std::vector<Stolen> g_vampire_weapons;
inline int64_t g_vampire_tick = 0;
inline void (*o_dots)(void*, const void*) = nullptr;  // Player, every frame: its running DOTs
inline void h_dots(void* player, const void* m) {
    o_dots(player, m);
    const int64_t now = now_ms();
    if (now - g_vampire_tick < 250 || !is_mine(player) || !g::g_unity.ok()) return;
    g_vampire_tick = now;
    auto steal = [](void* ws) -> uint8_t& { return *reinterpret_cast<uint8_t*>(static_cast<char*>(ws) + 0x1E9); };
    auto mult = [](void* ws) -> float& { return *reinterpret_cast<float*>(static_cast<char*>(ws) + 0x1EC); };
    if (!vampire()) {
        for (Stolen& s : g_vampire_weapons) {
            if (void* ws = s.ws.get()) {
                steal(ws) = s.flag;
                mult(ws) = s.mult;
            }
            s.ws.set(nullptr);
        }
        g_vampire_weapons.clear();
        return;
    }
    void* ws = at<void* (*)(void*, const void*)>(0x47B98C4u)(player, nullptr);
    if (!g::alive(ws) || (steal(ws) != 0 && mult(ws) >= kVampireSteal)) return;
    Stolen s{{}, steal(ws), mult(ws)};
    s.ws.set(ws);
    g_vampire_weapons.push_back(s);
    LOGI("23.1.3-gadget-buffs: vampire: lifesteal on %s (was %d x%.2f)", weapon_tag(player).c_str(), s.flag, s.mult);
    mult(ws) = s.flag != 0 ? std::max(s.mult, kVampireSteal) : kVampireSteal;
    steal(ws) = 1;
}

using ApplyDamageFn = void (*)(void*, float, g::Vec3, void*, void*, int32_t, int32_t, void*, int32_t, const void*);
inline ApplyDamageFn o_player_damage = nullptr;
inline void h_player_damage(void* self, float dmg, g::Vec3 pos, void* from, void* b, int32_t kind, int32_t dead,
                            void* weapon, int32_t view, const void* m) {
    void* player = kind == kBleedDamage ? ptr_at(self, 0x18) : nullptr;
    if (player != nullptr && is_mine(player) && vampire()) {
        const float heal = std::max(dmg, max_health(player) * kBleedSelfShare);
        const bool ok = give_health(player, heal);
        static int logged = 0;
        if (logged++ < 10) LOGI("23.1.3-gadget-buffs: vampire: bleeding heals %.1f (%s)", heal, ok ? "ok" : "full");
        return;
    }
    // Ultimate Defense mask: poison (12), burning (14) and bleeding (17) ticks do nothing.
    if ((kind == 12 || kind == 14 || kind == kBleedDamage) && is_mine(ptr_at(self, 0x18)) &&
        (wear_buffs_2313::detail::worn().ud_mask || wear_buffs_2313::detail::worn().exo_set) && !wear_buffs_2313::detail::no_bonus()) {
        static int logged = 0;
        if (logged++ < 10) LOGI("23.1.3-gadget-buffs: protection: ignored damage kind %d (%.1f)", kind, dmg);
        return;
    }
    o_player_damage(self, dmg, pos, from, b, kind, dead, weapon, view, m);
    void* attacker = from != nullptr && from != self &&
                             std::strcmp(il2cpp::class_get_name(il2cpp::object_get_class(from)), "PlayerDamageable") == 0
                         ? from : nullptr;
    if (attacker == nullptr || dmg <= 0.0f) return;
    // Exoskeletons Set: a quarter of the damage goes back to the attacker.
    static bool reflecting = false;
    if (!reflecting && is_mine(ptr_at(self, 0x18)) && wear_buffs_2313::detail::worn().exo_set &&
        !wear_buffs_2313::detail::no_bonus()) {
        reflecting = true;
        o_player_damage(attacker, dmg * kExoReflect, pos, self, nullptr, 0, 0, weapon, view_id(ptr_at(ptr_at(self, 0x18), 0x3D0)), m);
        reflecting = false;
        static int logged = 0;
        if (logged++ < 10) LOGI("23.1.3-gadget-buffs: exo reflects %.1f of %.1f", dmg * kExoReflect, dmg);
    }
    // What our shots deal (balance: how many hits a kill takes).
    if (is_mine(ptr_at(attacker, 0x18))) {
        static int logged = 0;
        void* victim = ptr_at(self, 0x18);
        if (logged++ < 40 && victim != nullptr) {
            LOGI("23.1.3-gadget-buffs: our hit %.1f kind %d with %s, victim max health %.0f", dmg, kind,
                 str(weapon).c_str(), max_health(victim));
        }
    }
}

inline void (*o_dot_count)(void*, int32_t, const void*) = nullptr;
inline void h_dot_count(void* entry, int32_t count, const void* m) {
    const int32_t before = *reinterpret_cast<int32_t*>(static_cast<char*>(entry) + 0x18);
    o_dot_count(entry, count, m);
    if (count != before - 1 || *reinterpret_cast<int32_t*>(static_cast<char*>(entry) + 0x20) != 3 || !vampire()) return;
    void* player = local_player();
    if (!g::g_unity.ok() || !g::alive(player)) return;
    const float heal = max_health(player) * kBleedEnemyShare;
    const bool ok = give_health(player, heal);
    static int logged = 0;
    if (logged++ < 10) LOGI("23.1.3-gadget-buffs: vampire: enemy bleeds, +%.1f (%s)", heal, ok ? "ok" : "full");
}

// ------------------------------------------------------- Judge (diagnostics)
// Player 0x47D45E8(player, rocket) takes a ControlledByJoystick rocket (camera to
// RocketSettings.cameraPoint); 0x47E1D84(player, rocket, delay) gives it back.
inline void (*o_take_rocket)(void*, void*, const void*) = nullptr;
inline void h_take_rocket(void* player, void* rocket, const void* m) {
    void* local = local_player();
    LOGI("23.1.3-gadget-buffs: judge take rocket=%p mine=%d multi=%d", rocket, player == local,
         local != nullptr ? *(static_cast<char*>(local) + 0x5A0) : -1);
    o_take_rocket(player, rocket, m);
    LOGI("23.1.3-gadget-buffs: judge controlled=%p", ptr_at(player, 0x690));
}
inline void (*o_give_rocket)(void*, void*, float, const void*) = nullptr;
inline void h_give_rocket(void* player, void* rocket, float delay, const void* m) {
    LOGI("23.1.3-gadget-buffs: judge release rocket=%p delay=%.2f", rocket, delay);
    o_give_rocket(player, rocket, delay, m);
}

// Own turrets do not hurt each other. TurretController.MinusLive/3 0x1DF4F24
// (turret, damage, ?, attacker id): the id is a PhotonView viewID (0x4471EA8). The
// turret's owner is +0xE8 (Player, its view +0x3D0); a turret's own view is +0xF0.
inline void (*o_turret_minus)(void*, float, int32_t, int32_t, const void*) = nullptr;
inline void h_turret_minus(void* turret, float dmg, int32_t a, int32_t attacker, const void* m) {
    // Hit by a turret's shot (TurretController 0x1DF435C, see weapon_attrs): spare it
    // when both turrets have the same owner (+0xE8).
    void* shooter = weapon_attrs_2313::detail::g_turret_shooter;
    if (shooter != nullptr && shooter != turret && ptr_at(shooter, 0xE8) != nullptr &&
        ptr_at(shooter, 0xE8) == ptr_at(turret, 0xE8)) {
        static int logged = 0;
        if (logged++ < 5) LOGI("23.1.3-gadget-buffs: own turret hit ignored (%.1f)", dmg);
        return;
    }
    o_turret_minus(turret, dmg, a, attacker, m);
}

// --------------------------------------------------------------- Siege Minigun
inline void (*o_reload_damage)(void*, const void*) = nullptr;
inline void h_reload_damage(void* self, const void* m) {
    namespace w = weapon_attrs_2313::detail;
    void* sounds = ptr_at(self, 0x18);
    if (sounds != nullptr && w::g_get_record != nullptr &&
        w::record_tag(w::g_get_record(sounds, nullptr)) == "siege_minigun") {
        return;
    }
    o_reload_damage(self, m);
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    wear_buffs_2313::detail::g_base = base;
    g_weak_new = reinterpret_cast<uint32_t (*)(void*, bool)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_new_weakref"));
    g_target = reinterpret_cast<void* (*)(uint32_t)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_get_target"));
    g_free = reinterpret_cast<void (*)(uint32_t)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_free"));
    if (g_weak_new == nullptr || g_target == nullptr || g_free == nullptr) {
        LOGE("23.1.3-gadget-buffs: no gchandle api");
        return false;
    }
    struct { uintptr_t rva; void* hook; void** orig; } hooks[] = {
        {0x481F9DCu, (void*)&h_kill, (void**)&o_kill},
        {0x2CE78F8u, (void*)&h_mush_update, (void**)&o_mush_update},
        {0x48059D0u, (void*)&h_mush_tick, (void**)&o_mush_tick},
        {0x3E00E5Cu, (void*)&h_pet_attack, (void**)&o_pet_attack},
        {0x3DFC73Cu, (void*)&h_pet_hit, (void**)&o_pet_hit},
        {0x4808E44u, (void*)&h_drone_spawn, (void**)&o_drone_spawn},
        {0x48090F8u, (void*)&h_drone_remove, (void**)&o_drone_remove},
        {0x20EA1B8u, (void*)&h_drone_late, (void**)&o_drone_late},
        {0x2CE70E8u, (void*)&h_turret_placed, (void**)&o_turret_placed},
        {0x1FEF2C4u, (void*)&h_turret_penalty, (void**)&o_turret_penalty},
        {0x16A95CCu, (void*)&h_reload_damage, (void**)&o_reload_damage},
        {0x21E6AD0u, (void*)&h_dispenser, (void**)&o_dispenser},
        {0x4823328u, (void*)&h_charge, (void**)&o_charge},
        {0x1E463ECu, (void*)&h_mob_death, (void**)&o_mob_death},
        {0x2CE7638u, (void*)&h_timewatch, (void**)&o_timewatch},
        {0x47BBEBCu, (void*)&h_ultimate_ready, (void**)&o_ultimate_ready},
        {0x47FA9F0u, (void*)&h_dots, (void**)&o_dots},
        {0x4769128u, (void*)&h_player_damage, (void**)&o_player_damage},
        {0x20CE4D4u, (void*)&h_dot_count, (void**)&o_dot_count},
        {0x441C300u, (void*)&h_screen_ray, (void**)&o_screen_ray},
        {0x48302F0u, (void*)&h_pellets_a, (void**)&o_pellets_a},
        {0x4831DBCu, (void*)&h_pellets_b, (void**)&o_pellets_b},
        {0x1DF4F24u, (void*)&h_turret_minus, (void**)&o_turret_minus},
        {0x4835ED0u, (void*)&h_shot_info, (void**)&o_shot_info},
        {0x47D45E8u, (void*)&h_take_rocket, (void**)&o_take_rocket},
        {0x47E1D84u, (void*)&h_give_rocket, (void**)&o_give_rocket},
    };
    int n = 0;
    for (const auto& h : hooks) {
        if (shadowhook_hook_func_addr(reinterpret_cast<void*>(base + h.rva), h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-gadget-buffs: hook %lx failed", static_cast<unsigned long>(h.rva));
            continue;
        }
        ++n;
    }
    wear_buffs_2313::detail::g_extra_damage = &damage_bonus;
    LOGI("23.1.3-gadget-buffs: hooks %d/%d", n, static_cast<int>(sizeof(hooks) / sizeof(hooks[0])));
    return n > 0;
}

}  // namespace gadget_buffs_2313
