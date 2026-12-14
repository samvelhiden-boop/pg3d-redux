#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- wear buffs: Black Dragon and Halloween sets, armor skins.
//
// The game's EffectsController (丒下丐与丙上专丄丌, static) compares the worn item ids
// with literals and returns one bonus per function. Each hook calls the original
// and adds ours. An armor skin is worn over an armor (335C830 maps the armor to
// its skin id); in stock it gives nothing.
//
//   black dragon armor   armor x1.5, regeneration
//   hat_black_dragon     ammo, ignores headshots; its double jump moves to the boots
//   mask_black_dragon    damage (blinding immunity is stock)
//   hat_halloween*       ammo, damage
//   mask_halloween*      damage, blinding immunity
//   boots of both        stealth, jump height, double jump, speed
//   skin Armor_Halloween     armor x2, regeneration, ammo, damage
//   skin cyber_santa_armor   armor x2, stronger regeneration, ignores headshots
//   Ultimate Defense: armor  armor x2, armor regeneration
//                     cape   speed, jump height, double jump, damage
//                     mask   health regeneration, damage, no blinding, bleeding, poison, burning
//                     boots  speed, regeneration
//   Exo Pilot: armor (skin exoskeleton_pilot_avatar_armor) armor x2, armor regeneration;
//              hat ammo, ignores headshots; mask damage, no blinding; boots speed, jumps
//   Exoskeletons + Exo Pilot sets: one collection, two bonuses at once (as in 2019).
//              exoskeletons       reflection, no burning/poison/bleeding (gadget_buffs), regeneration
//              exoskeletons_set2  damage, ammo, speed
//   Military Supply Set      (weapons, all equipped) armor +100%, regeneration, ammo, damage
//   Dark Woods Spirit Set    the vampire: health regeneration here, the rest in gadget_buffs
// -----------------------------------------------------------------------------

#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

#include "gallery_almanach_2313.h"
#include "il2cpp.h"
#include "log.h"
#include "shadowhook.h"
#include "weapon_attrs_2313.h"

namespace wear_buffs_2313 {
namespace detail {

constexpr float kDamage = 0.30f;          // additive, per item
constexpr float kAmmo = 1.0f;             // additive to 1.0, per item
constexpr float kJump = 1.4f;
constexpr float kSpeed = 1.35f;
constexpr float kJumpTremendous = 1.6f;
constexpr float kSpeedCape = 1.2f;
constexpr float kSpeedTremendous = 1.5f;
constexpr float kDamageCape = 0.15f;
constexpr float kMaxSpeed = 2.0f;         // the game's own cap
constexpr float kIgnoreHeadshot = 0.75f;
constexpr float kRegenStrong = 2.5f;      // points per second
constexpr float kRegenTremendous = 4.0f;
constexpr float kRegenVampire = 8.0f;     // health only

inline uintptr_t g_base = 0;
template <typename Fn>
Fn at(uintptr_t rva) {
    return reinterpret_cast<Fn>(g_base + rva);
}

struct Worn {
    bool bd_armor, bd_hat, bd_mask, hw_hat, hw_mask, boots, skin_hw, skin_xmas, military, vampire;
    bool ud_armor, ud_cape, ud_mask, ud_boots;
    bool exo_armor, exo_hat, exo_mask, exo_boots, exo_set, pilot_set;
};
inline Worn g_worn{};
inline int64_t g_worn_ms = -100000;
inline std::string g_worn_text;

using StrFn = void* (*)(const void*);
inline StrFn o_hat = nullptr;
inline bool g_hide_hat = false;

inline std::string str(void* s) { return s != nullptr ? il2cpp::to_utf8(s, 64) : std::string(); }

inline int64_t now_ms() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

// All callers are on Unity's main thread.
inline const Worn& worn() {
    const int64_t now = now_ms();
    if (now - g_worn_ms < 300) return g_worn;
    g_worn_ms = now;
    const std::string boots = str(at<StrFn>(0x45C4860u)(nullptr));
    const std::string mask = str(at<StrFn>(0x45C4A08u)(nullptr));
    const std::string hat = str(o_hat(nullptr));
    const std::string cape = str(at<StrFn>(0x45C4934u)(nullptr));
    void* armor_s = at<StrFn>(0x45C4BB0u)(nullptr);
    const std::string armor = str(armor_s);
    std::string skin;
    if (!armor.empty()) skin = str(at<void* (*)(void*, const void*)>(0x335C830u)(armor_s, nullptr));
    auto starts = [](const std::string& s, const char* p) { return s.rfind(p, 0) == 0; };
    g_worn.bd_armor = armor == "armor_black_dragon";
    g_worn.exo_armor = skin == "exoskeleton_pilot_avatar_armor";
    g_worn.exo_hat = starts(hat, "hat_exoskeleton_pilot_avatar");
    g_worn.exo_mask = starts(mask, "mask_exoskeleton_pilot_avatar");
    g_worn.exo_boots = starts(boots, "boots_exoskeleton_pilot_avatar");
    g_worn.ud_armor = armor == "armor_ultimate_defense";
    g_worn.ud_cape = cape == "cape_ultimate_defense";
    g_worn.ud_mask = mask == "mask_ultimate_defense";
    g_worn.ud_boots = boots == "boots_ultimate_defense";
    g_worn.bd_hat = hat == "hat_black_dragon";
    g_worn.bd_mask = mask == "mask_black_dragon";
    g_worn.hw_hat = starts(hat, "hat_halloween");
    g_worn.hw_mask = starts(mask, "mask_halloween");
    g_worn.boots = boots == "boots_black_dragon" || starts(boots, "boots_halloween");
    g_worn.skin_hw = skin == "Armor_Halloween";
    g_worn.skin_xmas = skin == "cyber_santa_armor";
    // The game's own "is this craft set equipped" (0x2F800F0, the Sets tab uses it);
    // only once the item records are there (first weapon loaded).
    static void* ids[4] = {nullptr, nullptr, nullptr, nullptr};
    if (ids[0] == nullptr && weapon_attrs_2313::detail::g_loaded) {
        static auto keep = reinterpret_cast<uint32_t (*)(void*, bool)>(
            dlsym(dlopen("libil2cpp.so", RTLD_NOLOAD | RTLD_NOW), "il2cpp_gchandle_new"));
        if (keep != nullptr) {
            void* military = il2cpp::string_new("military_supply_set");
            keep(military, false);
            void* vampire = il2cpp::string_new("dark_wood_spirit_set");
            keep(vampire, false);
            void* exo = il2cpp::string_new("exoskeletons");
            keep(exo, false);
            void* pilot = il2cpp::string_new("exoskeletons_set2");
            keep(pilot, false);
            ids[0] = military;
            ids[1] = vampire;
            ids[2] = exo;
            ids[3] = pilot;
        }
    }
    auto has_set = [](void* id) {
        return id != nullptr && at<bool (*)(void*, const void*)>(0x2F800F0u)(id, nullptr);
    };
    g_worn.military = has_set(ids[0]);
    g_worn.vampire = has_set(ids[1]);
    g_worn.exo_set = has_set(ids[2]);
    g_worn.pilot_set = has_set(ids[3]);
    const std::string text = (g_worn.military ? "[military_supply_set] " : "") +
                             std::string(g_worn.vampire ? "[dark_wood_spirit_set] " : "") +
                             (g_worn.exo_set ? "[exoskeletons] " : "") + (g_worn.pilot_set ? "[exoskeletons_set2] " : "") + armor + " skin=" + skin + " " + hat + " " + mask + " " + boots + " " + cape;
    if (text != g_worn_text) {
        g_worn_text = text;
        LOGI("23.1.3-wear-buffs: worn %s", text.c_str());
    }
    return g_worn;
}

// Modes where wear gives nothing (stock checks).
inline bool no_bonus() { return at<bool (*)(const void*)>(0x14DBD2Cu)(nullptr); }

inline void* h_hat(const void* m) {
    if (g_hide_hat) {  // must not be null: the game calls Equals on it
        void* other = at<StrFn>(0x45C4860u)(nullptr);
        return other != nullptr ? other : il2cpp::string_new("");
    }
    return o_hat(m);
}

using BoolFn = bool (*)(const void*);
using FloatFn = float (*)(const void*);
inline BoolFn o_blind = nullptr, o_stealth = nullptr, o_djump = nullptr;
inline FloatFn o_jump = nullptr, o_heal = nullptr, o_armor_regen = nullptr;
using FloatIntFn = float (*)(int32_t, const void*);
inline FloatIntFn o_ammo = nullptr, o_damage = nullptr;
using SpeedFn = float (*)(uintptr_t, const void*);
inline SpeedFn o_speed = nullptr;
using HeadFn = float (*)(int32_t, void*, void*, void*, const void*);
inline HeadFn o_head = nullptr;
using SetWearFn = void (*)(void*, void*, void*, void*, const void*);
inline SetWearFn o_wear_changed = nullptr;
using IntFn = int32_t (*)(const void*);
inline IntFn o_max_armor = nullptr;
using SelfFn = void (*)(void*, const void*);
inline SelfFn o_reset_armor = nullptr;

inline bool h_blind(const void* m) {
    return o_blind(m) || (!no_bonus() && (worn().hw_mask || worn().ud_mask || worn().exo_mask));
}
inline bool h_stealth(const void* m) {
    return o_stealth(m) || (!no_bonus() && worn().boots);
}
inline bool h_djump(const void* m) {
    g_hide_hat = worn().bd_hat;
    const bool r = o_djump(m);
    g_hide_hat = false;
    if (r) return true;
    return (worn().boots || worn().ud_cape || worn().exo_boots) && !no_bonus() && !at<BoolFn>(0x14DCD34u)(nullptr);
}
inline float h_jump(const void* m) {
    const float r = o_jump(m);
    if (no_bonus()) return r;
    return r * (worn().boots || worn().exo_boots ? kJump : 1.0f) * (worn().ud_cape ? kJumpTremendous : 1.0f);
}
inline float (*g_extra_speed)() = nullptr;  // Arena+
inline float h_speed(uintptr_t a, const void* m) {
    float r = o_speed(a, m);
    if (g_extra_speed != nullptr) r = std::max(r, std::min(r * g_extra_speed(), kMaxSpeed));
    if (no_bonus()) return r;
    const Worn& w = worn();
    const float f = (w.boots || w.exo_boots ? kSpeed : 1.0f) * (w.pilot_set ? kSpeedCape : 1.0f) * (w.ud_cape ? kSpeedCape : 1.0f) *
                    (w.ud_boots ? kSpeedTremendous : 1.0f);
    return std::max(r, std::min(r * f, kMaxSpeed));
}
inline float h_ammo(int32_t cat, const void* m) {
    float r = o_ammo(cat, m);
    if (no_bonus()) return r;
    const Worn& w = worn();
    if (w.bd_hat || w.hw_hat) r += kAmmo;
    if (w.skin_hw) r += kAmmo;
    if (w.military) r += kAmmo;
    if (w.exo_hat) r += kAmmo;
    if (w.pilot_set) r += kAmmo;
    return r;
}
inline float (*g_extra_damage)() = nullptr;  // gadgets
inline float h_damage(int32_t cat, const void* m) {
    float r = o_damage(cat, m);
    if (g_extra_damage != nullptr) r += g_extra_damage();
    if (cat < 0 || no_bonus()) return r;
    const Worn& w = worn();
    if (w.bd_mask || w.hw_mask) r += kDamage;
    if (w.hw_hat) r += kDamage;
    if (w.skin_hw) r += kDamage;
    if (w.military) r += kDamage;
    if (w.exo_mask) r += kDamage;
    if (w.pilot_set) r += kDamage;
    if (w.ud_mask) r += kDamage;
    if (w.ud_cape) r += kDamageCape;
    return r;
}

// The game heals one point per this many seconds (0 = no regeneration).
inline float with_regen(float interval, bool health) {
    if (no_bonus()) return interval;
    const Worn& w = worn();
    float rate = interval > 0.0f ? 1.0f / interval : 0.0f;
    const float before = rate;
    if (w.bd_armor) rate += kRegenStrong;
    if (w.skin_hw) rate += kRegenStrong;
    if (w.military) rate += kRegenStrong;
    if (w.exo_set) rate += kRegenStrong;
    if (w.exo_armor && !health) rate += kRegenStrong;
    if (w.ud_boots) rate += kRegenTremendous;
    if (w.ud_mask && health) rate += kRegenStrong;
    if (w.ud_armor && !health) rate += kRegenTremendous;
    if (w.skin_xmas) rate += kRegenTremendous;
    return rate > before ? 1.0f / rate : interval;
}
inline float h_heal(const void* m) {
    const float r = with_regen(o_heal(m), true);
    if (no_bonus() || !worn().vampire) return r;
    return 1.0f / ((r > 0.0f ? 1.0f / r : 0.0f) + kRegenVampire);
}
inline float h_armor_regen(const void* m) { return with_regen(o_armor_regen(m), false); }

// Chance that another player's headshot victim ignores it: the shooter's client
// asks with the victim's worn items.
inline float h_head(int32_t cat, void* a, void* b, void* c, const void* m) {
    float r = o_head(cat, a, b, c, m);
    if (no_bonus()) return r;
    for (void* s : {a, b, c}) {
        const std::string id = str(s);
        if (id == "hat_black_dragon" || id.rfind("hat_exoskeleton_pilot_avatar", 0) == 0) return std::max(r, kIgnoreHeadshot);
    }
    return r;
}
// Our own player: bots are run by this client and read the same field.
inline void h_wear_changed(void* self, void* a, void* b, void* c, const void* m) {
    o_wear_changed(self, a, b, c, m);
    if (self == nullptr || !at<bool (*)(void*, const void*)>(0x47B3204u)(self, nullptr)) return;
    const Worn& w = worn();
    float& chance = *reinterpret_cast<float*>(static_cast<char*>(self) + 0x750);
    chance = !no_bonus() && (w.bd_hat || w.skin_xmas || w.exo_hat) ? kIgnoreHeadshot : 0.0f;
}

inline float armor_factor() {
    // battle royale / fixed-armor modes keep their own numbers
    if (no_bonus() || at<BoolFn>(0x14CBFE8u)(nullptr) || at<BoolFn>(0x14DC4F8u)(nullptr)) return 1.0f;
    const Worn& w = worn();
    float f = 1.0f;
    if (w.bd_armor) f += 0.5f;
    if (w.skin_hw || w.skin_xmas) f += 1.0f;
    if (w.military) f += 1.0f;
    if (w.exo_armor) f += 1.0f;
    if (w.ud_armor) f += 1.0f;
    return f;
}
inline int32_t h_max_armor(const void* m) {
    return static_cast<int32_t>(static_cast<float>(o_max_armor(m)) * armor_factor());
}
inline void h_reset_armor(void* self, const void* m) {
    o_reset_armor(self, m);
    const float f = armor_factor();
    if (self == nullptr || f <= 1.0f) return;
    const float armor = at<float (*)(void*, const void*)>(0x3C6559Cu)(self, nullptr);
    const float cap = static_cast<float>(h_max_armor(nullptr));
    if (armor <= 0.0f || armor >= cap) return;
    const float full = std::min(armor * f, cap);
    at<void (*)(void*, float, const void*)>(0x3C65668u)(self, full, nullptr);
    // points of armor -> displayed percent
    const float shown = *reinterpret_cast<float*>(static_cast<char*>(self) + 0x88);
    *reinterpret_cast<float*>(static_cast<char*>(self) + 0x10) = shown / full;
    LOGI("23.1.3-wear-buffs: armor %.0f -> %.0f", armor, full);
}

// Armory cards. Hats, masks and boots: Wear.description(tag), 16AEBCC. Armor: its
// card method (3363650) localizes the description itself.
inline const char* card_text(const std::string& tag) {
    auto starts = [&](const char* p) { return tag.rfind(p, 0) == 0; };
    if (tag == "armor_black_dragon")
        return "Greatly increases character's armor. Very strong regeneration of Health and Armor";
    if (starts("hat_exoskeleton_pilot_avatar"))
        return "Diminishes damage of your own explosions. Tremendously increases cartridge capacity for all weapons. "
               "Huge chance to ignore a headshot";
    if (starts("mask_exoskeleton_pilot_avatar"))
        return "Increases headshot damage. Tremendously increases damage from all weapons. "
               "Allows you to ignore the applied blinding effect";
    if (starts("boots_exoskeleton_pilot_avatar"))
        return "Allows to double jump. Tremendously increases the jump height, hugely accelerates movement speed";
    if (tag == "armor_ultimate_defense")
        return "Tremendously increases character's armor. Tremendous regeneration of Armor";
    if (tag == "cape_ultimate_defense")
        return "Increases movement speed and weapon damage. Tremendously increases the jump height. Allows to double jump";
    if (tag == "mask_ultimate_defense")
        return "Very strong regeneration of Health. Tremendously increases damage from all weapons. "
               "Allows you to ignore blinding, Bleeding, Poison and Burning";
    if (tag == "boots_ultimate_defense")
        return "Tremendously increases movement speed. Tremendous regeneration of Health and Armor";
    if (tag == "hat_black_dragon")
        return "Tremendously increases cartridge capacity for all weapons. Huge chance to ignore a headshot";
    if (starts("hat_halloween"))
        return "Tremendously increases cartridge capacity for all weapons. Tremendously increases damage from all weapons";
    if (tag == "mask_black_dragon" || starts("mask_halloween"))
        return "Tremendously increases damage from all weapons. Allows you to ignore the applied blinding effect";
    if (tag == "boots_black_dragon" || starts("boots_halloween"))
        return "Stealth. Tremendously increases the jump height. Allows to double jump, hugely accelerates movement speed";
    return nullptr;
}

using TextFn = void* (*)(void*, const void*);
inline TextFn o_text = nullptr, o_description = nullptr;
using ArmorCardFn = void (*)(void*, void*, void*, uintptr_t, uintptr_t, const void*);
inline ArmorCardFn o_armor_card = nullptr;
inline const char* g_card = nullptr;
inline pid_t g_card_tid = 0;

inline void* h_description(void* tag, const void* m) {
    const std::string id = str(tag);
    const char* t = card_text(id);
    if (t != nullptr && id.find("exoskeleton_pilot") != std::string::npos) {
        LOGI("23.1.3-wear-buffs: stock text of %s: %s", id.c_str(),
             il2cpp::to_utf8(o_description(tag, m), 256u).c_str());
    }
    return t != nullptr ? il2cpp::string_new(t) : o_description(tag, m);
}
inline void h_armor_card(void* tag, void* a, void* b, uintptr_t c, uintptr_t d, const void* m) {
    g_card_tid = gettid();
    g_card = card_text(str(tag));
    o_armor_card(tag, a, b, c, d, m);
    g_card = nullptr;
}
inline void* h_text(void* key, const void* m) {
    void* r = o_text(key, m);
    if (r != nullptr && g_card == nullptr) {
        // "Full Set Effect" cards: Military Supply Set, Dark Woods Spirit Set
        struct Card { const char* stock; const char* text; };
        static const Card cards[] = {
            {"Restores ammo periodically. Decreases gadget cooldown",
             "Restores ammo periodically. Decreases gadget cooldown. Tremendously increases character's armor. "
             "Very strong regeneration of Health and Armor. Tremendously increases cartridge capacity for all "
             "weapons. Tremendously increases damage from all weapons"},
            {"Invisibility while reloading a weapon from the set. Great health and armor regeneration",
             "Invisibility while reloading a weapon from the set. Tremendous health and great armor regeneration. "
             "All weapons have lifesteal. Immunity to bleeding: it heals you instead. Bleeding enemies "
             "constantly restore your health"},
            {"Nuclear explosion at the character's place of death. Can be equipped with Exo Pilot Set",
             "Nuclear explosion at the character's place of death. Tremendously increases damage from all weapons and "
             "cartridge capacity. Increases movement speed. Works together with Exoskeletons Set"},
            {"Damage is partially reflected to the enemy. Can be equipped with Exo Pilot Set",
             "Damage is strongly reflected to the enemy. Immunity to Burning, Poison and Bleeding. Very strong "
             "regeneration of Health and Armor. Works together with Exo Pilot Set"},
        };
        const int32_t len = *reinterpret_cast<int32_t*>(static_cast<char*>(r) + 0x10);
        for (const Card& c : cards) {
            const int32_t stock = static_cast<int32_t>(std::strlen(c.stock));
            if (len < stock - 3 || len > stock + 3 ||  // stray spaces
                il2cpp::to_utf8(r, 160u).compare(0, 40, c.stock, 40) != 0) continue;
            static std::string logged;
            const std::string id = il2cpp::to_utf8(key, 64u);
            if (id != logged) LOGI("23.1.3-wear-buffs: set text key %s", id.c_str());
            logged = id;
            return il2cpp::string_new(c.text);
        }
    }
    if (g_card == nullptr || r == nullptr || gettid() != g_card_tid) return r;
    return il2cpp::to_utf8(r).find("increases character's armor") != std::string::npos
               ? il2cpp::string_new(g_card) : r;
}

// Armor skin window (WeaponSkinsShopUI): the stock one has no description. A copy of
// the skin name's label is put at the bottom right, in the empty place beside Equip.
inline const char* skin_text(const std::string& skin) {
    if (skin == "Armor_Halloween")
        return "Tremendously increases character's armor. Very strong regeneration of Health and Armor. "
               "Tremendously increases cartridge capacity for all weapons. "
               "Tremendously increases damage from all weapons";
    if (skin == "exoskeleton_pilot_avatar_armor")
        return "Tremendously increases character's armor. Very strong regeneration of Armor";
    if (skin == "cyber_santa_armor")
        return "Tremendously increases character's armor. Tremendously increases character's "
               "regeneration of Health and Armor. Huge chance to ignore a headshot";
    return "";
}

constexpr const char* kSkinLabel = "SkinBuffs_Redux";
using SelectFn = void (*)(void*, void*, const void*);
inline SelectFn o_select_skin = nullptr;

inline void* ptr_at(void* o, uintptr_t off) {
    return o != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
}

inline std::string selected_armor_skin(void* ui) {
    namespace g = gallery_almanach_2313::detail;
    void* view = ptr_at(ui, 0x60);
    if (!g::alive(view)) return {};
    void* item = ptr_at(view, 0xB8);
    if (item == nullptr || std::strcmp(il2cpp::class_get_name(il2cpp::object_get_class(item)),
                                       "丑上丗世丂丗专丄不") != 0) {
        return {};  // a weapon skin
    }
    return g::object_name(at<void* (*)(void*, const void*)>(0x304A3D0u)(item, nullptr));
}

inline void show_skin_text(void* ui) {
    namespace g = gallery_almanach_2313::detail;
    static g::Call get_pos = g::resolve_call("UnityEngine", "Transform", "get_position", 0);
    static g::Call set_pos = g::resolve_call("UnityEngine", "Transform", "set_position", 1);
    static g::Call scale = g::resolve_call("UnityEngine", "Transform", "get_lossyScale", 0);
    if (!g::g_unity.ok() || g::g_label_type == nullptr || !get_pos.ok() || !set_pos.ok() || !scale.ok()) return;
    const std::string skin = selected_armor_skin(ui);
    const char* text = skin_text(skin);
    void* names = ptr_at(ui, 0x78);  // List<UILabel> skinNameLabels
    if (names == nullptr || *reinterpret_cast<int32_t*>(static_cast<char*>(names) + 0x18) < 1) return;
    void* name = ptr_at(ptr_at(names, 0x10), 0x20);
    if (!g::alive(name)) return;
    void* name_t = g::call_obj(g::g_unity.comp_transform, name);
    void* parent = g::call_obj(g::g_unity.parent, name_t);
    if (!g::alive(parent)) return;
    auto find = [&]() -> void* {
        void* all = g::components_in_children(parent, g::g_label_type);
        for (int32_t i = 0; i < g::array_length(all); ++i) {
            void* l = g::array_at(all, i);
            if (g::object_name(l) == kSkinLabel) return l;
        }
        return nullptr;
    };
    void* label = find();
    if (label == nullptr) {
        if (*text == 0) return;
        void* clone = at<void* (*)(void*, void*, bool, uint64_t, void*)>(g::kInstantiateRva)(
            g::call_obj(g::g_unity.comp_go, name), parent, true, 0u, nullptr);
        if (!g::alive(clone)) return;
        reinterpret_cast<g::SetObjFn>(g::g_unity.set_name.ptr)(clone, il2cpp::string_new(kSkinLabel),
                                                               g::g_unity.set_name.info);
        label = find();
        if (label == nullptr) return;
        void* t = g::call_obj(g::g_unity.comp_transform, label);
        g::relabel(t, "");
        at<void (*)(void*, void*, const void*)>(0x14B7A2Cu)(label, nullptr, nullptr);  // SetAnchor(null)
        using VecFn = g::Vec3 (*)(void*, void*);
        g::Vec3 p = reinterpret_cast<VecFn>(get_pos.ptr)(name_t, get_pos.info);
        const g::Vec3 k = reinterpret_cast<VecFn>(scale.ptr)(name_t, scale.info);
        // The UI camera sees 2 world units over the screen height (1080 px here).
        const float px = 2.0f / 1080.0f;
        p.x += 160.0f * px;
        p.y -= 803.0f * px;
        reinterpret_cast<void (*)(void*, g::Vec3, void*)>(set_pos.ptr)(t, p, set_pos.info);
        at<void (*)(void*, int32_t, const void*)>(0x4E4FF00u)(label, 0, nullptr);   // shrink to fit
        at<void (*)(void*, int32_t, const void*)>(0x4E50024u)(label, 0, nullptr);   // any line count
        if (k.x > 0.0f) {
            at<void (*)(void*, int32_t, int32_t, const void*)>(0x14B8DC8u)(
                label, static_cast<int32_t>(630.0f * px / k.x), static_cast<int32_t>(165.0f * px / k.x), nullptr);
            at<void (*)(void*, int32_t, const void*)>(0x4E4F9DCu)(
                label, static_cast<int32_t>(30.0f * px / k.x), nullptr);
        }
        LOGI("23.1.3-wear-buffs: skin label added (scale %.5f, at %.3f %.3f)", k.x, p.x, p.y);
    }
    reinterpret_cast<g::SetObjFn>(g::g_unity.label_set_text.ptr)(label, il2cpp::string_new(text),
                                                                 g::g_unity.label_set_text.info);
}

inline void h_select_skin(void* self, void* view, const void* m) {
    o_select_skin(self, view, m);
    if (self != nullptr) show_skin_text(self);
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    g_base = base;
    struct { uintptr_t rva; uint32_t op; void* hook; void** orig; } hooks[] = {
        {0x45C4ADCu, 0xF81E0FF4u, (void*)&h_hat, (void**)&o_hat},
        {0x45C581Cu, 0xF81E0FF4u, (void*)&h_blind, (void**)&o_blind},
        {0x45C6B2Cu, 0xF81E0FF4u, (void*)&h_stealth, (void**)&o_stealth},
        {0x45C5890u, 0xF81D0FF6u, (void*)&h_djump, (void**)&o_djump},
        {0x45C4E60u, 0xD10243FFu, (void*)&h_jump, (void**)&o_jump},
        {0x45C884Cu, 0xD10343FFu, (void*)&h_speed, (void**)&o_speed},
        {0x45C7938u, 0xFC1C0FEAu, (void*)&h_ammo, (void**)&o_ammo},
        {0x45C7DDCu, 0xFC1C0FEAu, (void*)&h_damage, (void**)&o_damage},
        {0x45C6D8Cu, 0xFC1E0FE8u, (void*)&h_heal, (void**)&o_heal},
        {0x45C7190u, 0xFC1C0FE8u, (void*)&h_armor_regen, (void**)&o_armor_regen},
        {0x45CAEF8u, 0xFC1B0FE8u, (void*)&h_head, (void**)&o_head},
        {0x47DBE5Cu, 0xFC1C0FE8u, (void*)&h_wear_changed, (void**)&o_wear_changed},
        {0x3C65738u, 0xF81C0FF8u, (void*)&h_max_armor, (void**)&o_max_armor},
        {0x3C65CE8u, 0xFC1B0FE8u, (void*)&h_reset_armor, (void**)&o_reset_armor},
        {0x16AEBCCu, 0u, (void*)&h_description, (void**)&o_description},
        {0x3363650u, 0xD102C3FFu, (void*)&h_armor_card, (void**)&o_armor_card},
        {0x2139678u, 0u, (void*)&h_select_skin, (void**)&o_select_skin},
        {0x1A12ED8u, 0u, (void*)&h_text, (void**)&o_text},
    };
    int n = 0;
    for (const auto& h : hooks) {
        void* p = reinterpret_cast<void*>(base + h.rva);
        if ((h.op != 0u && *reinterpret_cast<const uint32_t*>(p) != h.op) ||
            shadowhook_hook_func_addr(p, h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-wear-buffs: hook %lx failed", static_cast<unsigned long>(h.rva));
            if (h.rva == 0x45C4ADCu) return false;  // the others read the hat through it
            continue;
        }
        ++n;
    }
    LOGI("23.1.3-wear-buffs: hooks %d/18", n);
    return n > 0;
}

}  // namespace wear_buffs_2313
