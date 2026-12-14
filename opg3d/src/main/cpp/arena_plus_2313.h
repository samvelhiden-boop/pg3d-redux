#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- Arena+ (v11.33): rewards and buffs of the ordinary Arena.
//
//   Reward   the game's own coin in the middle of the arena after a wave, worth 5 coins,
//            and its gem beside it every fifth; the player picks them up.
//   Buffs    levels last to the end of the run. They are paid from the wallet, but
//            no more than the run has earned: the balance outside must not buy all.
//   Trader   a van in a far corner, the model of the City map (arena_van_2313.h), or one
//            of boxes if that cannot be made; a tap on it from nearby opens the cards.
// -----------------------------------------------------------------------------

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <vector>
#include <string>

#include "arena_2313.h"
#include "arena_van_2313.h"
#include "progression_2313.h"
#include "wear_buffs_2313.h"

namespace arena_plus_2313 {
namespace detail {

using gadget_buffs_2313::detail::at;
using gadget_buffs_2313::detail::in_arena;
using gadget_buffs_2313::detail::ptr_at;
using gadget_buffs_2313::detail::timer_get;
using gadget_buffs_2313::detail::timer_set;
using physics_trace_2313::detail::now_ms;
namespace g = gallery_almanach_2313::detail;
namespace pr = progression_2313::detail;

constexpr int32_t kCoins = 5, kGems = 1, kGemEvery = 5;

enum Buff { kDamage, kArmor, kSpeed, kRegen, kAmmo, kBuffs };
struct Spec {
    const char* name;
    int price, step, max;  // price of the first level, added for each next, levels
    float value;           // of one level
};
constexpr Spec kSpecs[kBuffs] = {
    {"Damage", 10, 5, 5, 0.10f},
    {"Defense", 10, 5, 5, 0.08f},
    {"Speed", 5, 5, 3, 0.06f},
    {"Regen", 15, 10, 3, 0.5f},  // health a second
    {"Ammo", 5, 0, 99, 0.0f},    // a refill
};

inline bool active() { return in_arena(); }

struct Run {
    int32_t paid_wave = 0, budget = 0;
    int level[kBuffs] = {};
};
inline Run g_run;

// As the stock CoinBonus pays: reason 39, shown. CoinsMessage makes the counter at the top
// right of the match blink (CoinsAddIndic), yellow for coins and blue for gems.
inline void pay(const std::string& key, int32_t n) {
    void* service = pr::service_instance();
    void* k = service != nullptr && !key.empty() ? il2cpp::string_new(key.c_str()) : nullptr;
    if (k == nullptr) return;
    reinterpret_cast<pr::AddCurrencyFn>(pr::g_add_currency.ptr)(service, k, n, 39, true, false, pr::g_add_currency.info);
    at<void (*)(void*, int32_t, const void*)>(0x32B2EF8u)(k, 1, nullptr);
}

// Every frame and after ZombieCreator.WaveEnd, which may throw past its hook. A run is a
// creator: "Again" loads a new one without leaving Arena. +0x78: waves finished.
inline gadget_buffs_2313::detail::Weak g_creator;
using physics_trace_2313::detail::Vec3;
inline bool wallet_ready() {
    return pr::wallet_instance() != nullptr && pr::service_instance() != nullptr &&
           ((!pr::g_coin_key.empty() && !pr::g_gem_key.empty()) || pr::capture_keys());
}
inline int32_t coins_now() { return reinterpret_cast<pr::InstanceIntFn>(pr::g_coins.ptr)(pr::wallet_instance(), pr::g_coins.info); }
inline int32_t gems_now() { return reinterpret_cast<pr::InstanceIntFn>(pr::g_gems.ptr)(pr::wallet_instance(), pr::g_gems.info); }
inline void drop_gem() {
    arena_2313::detail::g_wave = true;  // passes the login gate of Initializer
    void* go = at<void* (*)(int32_t, Vec3, const void*)>(0x2ED6B94u)(2, Vec3{0.7f, 1.0f, 0}, nullptr);
    arena_2313::detail::g_wave = false;
    void* bonus = g::alive(go) ? at<void* (*)(void*, void*, const void*)>(0x44082A4u)(go, g::type_object("", "CoinBonus"), nullptr) : nullptr;
    if (bonus != nullptr) {
        at<void (*)(void*, const void*)>(0x14F93FCu)(bonus, nullptr);
    } else if (wallet_ready()) {
        pay(pr::g_gem_key, kGems);
    }
    LOGI("23.1.3-arena+: gem %s", bonus != nullptr ? "dropped" : "not made, paid at once");
}
inline void wave_done(void* creator) {
    if (!active() || !g::alive(creator)) return;
    const int32_t waves = *reinterpret_cast<int32_t*>(static_cast<char*>(creator) + 0x78);
    if (creator != g_creator.get()) {
        g_creator.set(creator);
        g_run = Run{};
        LOGI("23.1.3-arena+: run started, waves %d", waves);
    }
    if (waves <= g_run.paid_wave) return;
    const int32_t wave = ++g_run.paid_wave;
    LOGI("23.1.3-arena+: wave %d over", wave);
    if (wave % kGemEvery == 0) drop_gem();
}

// CoinBonus.Update: +0x18 the player's object, +0x30 the kind, 1 coin or 2 gem. The stock
// code picks up from 1.5 m, pays by the player's level and keeps a list of found gems.
inline gadget_buffs_2313::detail::Weak g_taken;
inline void (*o_coin)(void*, const void*) = nullptr;
inline void h_coin(void* s, const void* m) {
    const int32_t kind = s != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(s) + 0x30) : 0;
    void* player = s != nullptr ? ptr_at(s, 0x18) : nullptr;
    if (!active() || (kind != 1 && kind != 2) || !g::alive(player)) return o_coin(s, m);
    if (g_taken.get() == s) return;  // paid, on its way out
    const Vec3 a = physics_trace_2313::detail::pos_of(at<void* (*)(void*, const void*)>(0x4436F18u)(s, nullptr));
    const Vec3 b = physics_trace_2313::detail::pos_of(at<void* (*)(void*, const void*)>(0x4408260u)(player, nullptr));
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    if (x * x + y * y + z * z > 2.25f || !wallet_ready()) return;
    g_taken.set(s);
    at<void (*)(void*, const void*)>(0x4422D94u)(g::call_obj(g::g_unity.comp_go, s), nullptr);  // at the frame's end
    void* clip = ptr_at(s, 0x20);
    if (g::alive(clip) && at<bool (*)(const void*)>(0x2B74C08u)(nullptr)) at<void (*)(void*, const void*)>(0x4B0615Cu)(clip, nullptr);
    const int32_t c = coins_now(), d = gems_now();
    if (kind == 1) {
        g_run.budget += kCoins;
        pay(pr::g_coin_key, kCoins);
    } else {
        pay(pr::g_gem_key, kGems);
    }
    LOGI("23.1.3-arena+: picked up %s, coins %d -> %d, gems %d -> %d, budget %d", kind == 1 ? "coin" : "gem", c, coins_now(), d, gems_now(), g_run.budget);
}
inline void* creator_now() {
    void* k = il2cpp::find_class("", "ZombieCreator");
    void* statics = k != nullptr ? ptr_at(k, 0xB8) : nullptr;
    return statics != nullptr ? ptr_at(statics, 0x0) : nullptr;
}

inline int price(int b) { return kSpecs[b].price + kSpecs[b].step * g_run.level[b]; }

inline void refill() {
    void* statics = ptr_at(il2cpp::find_class("", "WeaponManager"), 0xB8);
    void* wm = statics != nullptr ? ptr_at(statics, 0x230) : nullptr;
    if (wm == nullptr) return;
    void *equipped = ptr_at(wm, 0x78), *all = ptr_at(wm, 0x80);
    for (int32_t i = 0; i < arena_2313::detail::list_count(all); ++i) {
        for (int32_t k = 0; k < arena_2313::detail::list_count(equipped); ++k) {
            if (arena_2313::detail::list_at(all, i) != arena_2313::detail::list_at(equipped, k)) continue;
            for (int n = 0; n < 20; ++n) arena_2313::detail::o_ammo(wm, i, nullptr);
        }
    }
}

// 0: bought, 1: at its maximum, 2: not enough, 3: failed.
inline int buy(int b) {
    if (!active() || b < 0 || b >= kBuffs) return 3;
    if (g_run.level[b] >= kSpecs[b].max) return 1;
    const int cost = price(b);
    if (g_run.budget < cost) return 2;
    void* service = pr::service_instance();
    void* key = pr::g_coin_key.empty() ? nullptr : il2cpp::string_new(pr::g_coin_key.c_str());
    if (service == nullptr || key == nullptr || !pr::g_spend_currency) return 3;
    using SpendFn = bool (*)(void*, void*, int32_t, int32_t, void*);
    if (!reinterpret_cast<SpendFn>(pr::g_spend_currency.ptr)(service, key, cost, 0, pr::g_spend_currency.info)) return 3;
    g_run.budget -= cost;
    if (b == kAmmo) refill();
    else ++g_run.level[b];
    LOGI("23.1.3-arena+: bought %s for %d, level %d, budget %d", kSpecs[b].name, cost, g_run.level[b], g_run.budget);
    return 0;
}

// ---------------------------------------------------------------------- Effects
inline float bonus(int b) { return active() ? kSpecs[b].value * g_run.level[b] : 0.0f; }
inline float (*g_prev_damage)() = nullptr;
inline float extra_damage() { return (g_prev_damage != nullptr ? g_prev_damage() : 0.0f) + bonus(kDamage); }
inline float speed_bonus() { return 1.0f + bonus(kSpeed); }

inline void (*o_hurt)(void*, void*, float, const void*) = nullptr;
inline void h_hurt(void* bot, void* target, float damage, const void* m) {
    o_hurt(bot, target, damage * (1.0f - bonus(kArmor)), m);
}

inline void trader(void* control);
inline int64_t g_regen_ms = 0, g_enter_ms = 0;
inline bool g_was_in = false;
// Every frame of our own player, in any mode.
inline void frame(void* control) {
    const int64_t now = now_ms();
    if (!in_arena()) {
        g_was_in = false;
        return;
    }
    if (!g_was_in) {
        g_was_in = true;
        g_enter_ms = now;
    }
    if (g::g_unity.ok()) wave_done(creator_now());
    if (now - g_enter_ms > 3000) trader(control);
    if (now - g_regen_ms < 1000) return;
    g_regen_ms = now;
    const float heal = bonus(kRegen);
    void* player = ptr_at(control, 0xC0);
    void* hp = player != nullptr ? ptr_at(player, 0xE00) : nullptr;
    if (heal <= 0.0f || hp == nullptr) return;
    const float have = timer_get(hp), max = at<float (*)(void*, const void*)>(0x47D21B4u)(player, nullptr);
    if (have > 0.0f && have < max) timer_set(hp, std::min(max, have + heal));
}

// ---------------------------------------------------------------------- Buttons
// Copies of the game's own buttons, told apart by name.
using gadget_buffs_2313::detail::Weak;
inline void* find_button(const char* name, const char* parent) {
    static auto find = g::resolve_call("UnityEngine", "Resources", "FindObjectsOfTypeAll", 1);
    void* type = g::type_object("", "UIButton");
    if (!find.ok() || type == nullptr) return nullptr;
    void* all = reinterpret_cast<void* (*)(void*, void*)>(find.ptr)(type, find.info);
    for (int32_t i = 0; i < g::array_length(all); ++i) {
        void* b = g::array_at(all, i);
        if (!g::alive(b) || g::object_name(b) != name) continue;
        if (!at<bool (*)(void*, const void*)>(0x4421A90u)(g::call_obj(g::g_unity.comp_go, b), nullptr)) continue;
        if (g::object_name(g::call_obj(g::g_unity.parent, g::call_obj(g::g_unity.comp_transform, b))) == parent) return b;
    }
    return nullptr;
}
inline void* go_transform(void* go) { return at<void* (*)(void*, const void*)>(0x4408260u)(go, nullptr); }
inline void show(void* go, bool on) {
    if (go != nullptr) at<void (*)(void*, bool, const void*)>(0x4421A10u)(go, on, nullptr);
}
using physics_trace_2313::detail::Vec3;
inline void* component_go(void* c) { return g::call_obj(g::g_unity.comp_go, c); }
inline void* add(void* go, const char* ns, const char* type) {
    return at<void* (*)(void*, void*, const void*)>(0x44218CCu)(go, g::type_object(ns, type), nullptr);
}
inline void* new_go(const char* name, void* parent, int32_t layer) {
    void* go = il2cpp::object_new(il2cpp::find_class("UnityEngine", "GameObject"));
    at<void (*)(void*, void*, const void*)>(0x4421E2Cu)(go, il2cpp::string_new(name), nullptr);
    at<void (*)(void*, int32_t, const void*)>(0x442194Cu)(go, layer, nullptr);
    if (parent != nullptr) at<void (*)(void*, void*, bool, const void*)>(0x4443520u)(go_transform(go), parent, false, nullptr);
    return go;
}
template <typename T>
void* managed_array(const char* ns, const char* type, const std::vector<T>& v) {
    static auto make = reinterpret_cast<void* (*)(void*, uintptr_t)>(elfsym::find_symbol("libil2cpp.so", "il2cpp_array_new"));
    void* k = il2cpp::find_class(ns, type);
    if (make == nullptr || k == nullptr) return nullptr;
    void* a = make(k, v.size());
    std::memcpy(static_cast<char*>(a) + 0x20, v.data(), v.size() * sizeof(T));
    return a;
}
inline uint32_t rgb(uint32_t h, float k = 1.0f) {
    auto c = [&](int s) { return static_cast<uint32_t>(std::min(255.0f, ((h >> s) & 255) * k)); };
    return c(16) | c(8) << 8 | c(0) << 16 | 0xFF000000u;
}
inline void* texture(int w, int h, const std::vector<uint32_t>& px) {
    void* a = managed_array("UnityEngine", "Color32", px);
    if (a == nullptr) return nullptr;
    void* t = il2cpp::object_new(il2cpp::find_class("UnityEngine", "Texture2D"));
    at<void (*)(void*, int32_t, int32_t, const void*)>(0x440FE7Cu)(t, w, h, nullptr);
    at<void (*)(void*, int32_t, const void*)>(0x440E810u)(t, 0, nullptr);  // point
    at<void (*)(void*, int32_t, const void*)>(0x440E790u)(t, 1, nullptr);  // clamp
    at<void (*)(void*, void*, int32_t, const void*)>(0x4410468u)(t, a, 0, nullptr);
    at<void (*)(void*, const void*)>(0x441023Cu)(t, nullptr);
    return t;
}

// ---------------------------------------------------------------------- The van
struct Box { float x0, y0, z0, x1, y1, z1; int color; };
// Side with the counter looks along +x; metres.
constexpr uint32_t kPalette[] = {0x2E9E8F, 0xF2E8D0, 0xD8443C, 0x26262E, 0x6FD0EE, 0xFFE08A, 0x7A4A2A, 0xF0C090, 0x5A2E86, 0xFFA63C, 0xB9B4AC, 0x55555F, 0x1F7368};
constexpr int kColors = sizeof(kPalette) / sizeof(kPalette[0]);
constexpr Box kVan[] = {
    {-1.05f, 0.50f, -2.40f, 1.05f, 1.30f, 1.40f, 0},
    {-1.07f, 1.22f, -2.42f, 1.07f, 1.32f, 1.42f, 12},
    {-1.05f, 1.30f, -2.40f, -0.75f, 2.75f, 1.40f, 1},
    {-0.75f, 1.30f, -2.40f, 1.05f, 2.75f, -2.00f, 1},
    {-0.75f, 1.30f, 0.90f, 1.05f, 2.75f, 1.40f, 1},
    {-0.75f, 2.35f, -2.00f, 1.05f, 2.75f, 0.90f, 1},
    {-1.10f, 2.75f, -2.45f, 1.10f, 2.87f, 1.45f, 12},
    {-0.74f, 1.30f, -1.99f, -0.68f, 2.35f, 0.89f, 9},
    {-0.70f, 1.50f, -1.80f, -0.50f, 1.75f, -1.40f, 2},
    {-0.70f, 1.50f, -1.15f, -0.50f, 1.87f, -0.75f, 5},
    {-0.70f, 1.50f, -0.50f, -0.50f, 1.75f, -0.10f, 4},
    {-0.70f, 1.50f, 0.15f, -0.50f, 1.87f, 0.55f, 8},
    {-0.70f, 1.42f, -1.95f, -0.40f, 1.50f, 0.85f, 6},
    {0.95f, 1.20f, -2.00f, 1.50f, 1.32f, 0.90f, 6},
    {1.00f, 2.40f, -2.10f, 1.45f, 2.50f, -1.65f, 2},
    {1.40f, 2.28f, -2.10f, 1.75f, 2.40f, -1.65f, 2},
    {1.70f, 2.10f, -2.10f, 1.78f, 2.30f, -1.65f, 2},
    {1.00f, 2.40f, -1.65f, 1.45f, 2.50f, -1.20f, 1},
    {1.40f, 2.28f, -1.65f, 1.75f, 2.40f, -1.20f, 1},
    {1.70f, 2.10f, -1.65f, 1.78f, 2.30f, -1.20f, 1},
    {1.00f, 2.40f, -1.20f, 1.45f, 2.50f, -0.75f, 2},
    {1.40f, 2.28f, -1.20f, 1.75f, 2.40f, -0.75f, 2},
    {1.70f, 2.10f, -1.20f, 1.78f, 2.30f, -0.75f, 2},
    {1.00f, 2.40f, -0.75f, 1.45f, 2.50f, -0.30f, 1},
    {1.40f, 2.28f, -0.75f, 1.75f, 2.40f, -0.30f, 1},
    {1.70f, 2.10f, -0.75f, 1.78f, 2.30f, -0.30f, 1},
    {1.00f, 2.40f, -0.30f, 1.45f, 2.50f, 0.15f, 2},
    {1.40f, 2.28f, -0.30f, 1.75f, 2.40f, 0.15f, 2},
    {1.70f, 2.10f, -0.30f, 1.78f, 2.30f, 0.15f, 2},
    {1.00f, 2.40f, 0.15f, 1.45f, 2.50f, 0.60f, 1},
    {1.40f, 2.28f, 0.15f, 1.75f, 2.40f, 0.60f, 1},
    {1.70f, 2.10f, 0.15f, 1.78f, 2.30f, 0.60f, 1},
    {1.00f, 2.40f, 0.60f, 1.45f, 2.50f, 1.05f, 2},
    {1.40f, 2.28f, 0.60f, 1.75f, 2.40f, 1.05f, 2},
    {1.70f, 2.10f, 0.60f, 1.78f, 2.30f, 1.05f, 2},
    {-1.03f, 1.30f, 1.40f, 1.03f, 1.58f, 2.45f, 1},
    {-1.03f, 1.58f, 1.40f, 1.03f, 1.86f, 2.33f, 1},
    {-0.88f, 1.58f, 2.33f, -0.10f, 1.86f, 2.36f, 4},
    {0.10f, 1.58f, 2.33f, 0.88f, 1.86f, 2.36f, 4},
    {-1.06f, 1.58f, 1.60f, -1.03f, 1.86f, 2.15f, 4},
    {1.03f, 1.58f, 1.60f, 1.06f, 1.86f, 2.15f, 4},
    {-1.03f, 1.86f, 1.40f, 1.03f, 2.14f, 2.21f, 1},
    {-0.88f, 1.86f, 2.21f, -0.10f, 2.14f, 2.24f, 4},
    {0.10f, 1.86f, 2.21f, 0.88f, 2.14f, 2.24f, 4},
    {-1.06f, 1.86f, 1.60f, -1.03f, 2.14f, 2.15f, 4},
    {1.03f, 1.86f, 1.60f, 1.06f, 2.14f, 2.15f, 4},
    {-1.03f, 2.14f, 1.40f, 1.03f, 2.42f, 2.09f, 1},
    {-0.88f, 2.14f, 2.09f, -0.10f, 2.42f, 2.12f, 4},
    {0.10f, 2.14f, 2.09f, 0.88f, 2.42f, 2.12f, 4},
    {-1.06f, 2.14f, 1.60f, -1.03f, 2.42f, 2.15f, 4},
    {1.03f, 2.14f, 1.60f, 1.06f, 2.42f, 2.15f, 4},
    {-1.03f, 2.42f, 1.40f, 1.03f, 2.70f, 1.97f, 1},
    {-1.03f, 0.50f, 1.40f, 1.03f, 1.30f, 2.50f, 0},
    {-1.12f, 0.38f, 2.40f, 1.12f, 0.68f, 2.72f, 10},
    {-1.12f, 0.38f, -2.60f, 1.12f, 0.62f, -2.40f, 10},
    {-0.90f, 0.82f, 2.50f, -0.55f, 1.12f, 2.57f, 3},
    {-0.84f, 0.88f, 2.57f, -0.61f, 1.06f, 2.60f, 5},
    {0.55f, 0.82f, 2.50f, 0.90f, 1.12f, 2.57f, 3},
    {0.61f, 0.88f, 2.57f, 0.84f, 1.06f, 2.60f, 5},
    {-0.42f, 0.80f, 2.50f, 0.42f, 0.87f, 2.56f, 10},
    {-0.42f, 0.93f, 2.50f, 0.42f, 1.00f, 2.56f, 10},
    {-0.42f, 1.06f, 2.50f, 0.42f, 1.13f, 2.56f, 10},
    {-1.25f, 0.00f, -1.85f, -0.80f, 0.90f, -1.25f, 3},
    {-1.25f, 0.15f, -2.00f, -0.80f, 0.75f, -1.10f, 3},
    {-1.28f, 0.28f, -1.72f, -1.22f, 0.62f, -1.38f, 11},
    {-1.25f, 0.92f, -2.05f, -0.80f, 1.05f, -1.05f, 1},
    {0.80f, 0.00f, -1.85f, 1.25f, 0.90f, -1.25f, 3},
    {0.80f, 0.15f, -2.00f, 1.25f, 0.75f, -1.10f, 3},
    {1.22f, 0.28f, -1.72f, 1.28f, 0.62f, -1.38f, 11},
    {0.80f, 0.92f, -2.05f, 1.25f, 1.05f, -1.05f, 1},
    {-1.25f, 0.00f, 1.30f, -0.80f, 0.90f, 1.90f, 3},
    {-1.25f, 0.15f, 1.15f, -0.80f, 0.75f, 2.05f, 3},
    {-1.28f, 0.28f, 1.43f, -1.22f, 0.62f, 1.77f, 11},
    {-1.25f, 0.92f, 1.10f, -0.80f, 1.05f, 2.10f, 1},
    {0.80f, 0.00f, 1.30f, 1.25f, 0.90f, 1.90f, 3},
    {0.80f, 0.15f, 1.15f, 1.25f, 0.75f, 2.05f, 3},
    {1.22f, 0.28f, 1.43f, 1.28f, 0.62f, 1.77f, 11},
    {0.80f, 0.92f, 1.10f, 1.25f, 1.05f, 2.10f, 1},
    {0.05f, 1.30f, -0.85f, 0.50f, 1.75f, -0.15f, 8},
    {0.05f, 1.75f, -0.72f, 0.45f, 2.15f, -0.28f, 7},
    {0.00f, 2.10f, -0.80f, 0.50f, 2.20f, -0.20f, 2},
    {0.45f, 1.95f, -0.62f, 0.47f, 2.02f, -0.55f, 3},
    {0.45f, 1.95f, -0.45f, 0.47f, 2.02f, -0.38f, 3},
    {-0.35f, 2.87f, -1.10f, 0.35f, 3.02f, -0.10f, 6},
    {-0.12f, 3.02f, -0.95f, 0.12f, 3.60f, -0.25f, 5},
    {-0.14f, 3.12f, -0.75f, 0.14f, 3.50f, -0.45f, 9},
};
inline Weak g_van;
inline Vec3 g_van_at{};

inline void* van_material(void* tex) {
    void* shader = nullptr;
    for (const char* n : {"Unlit/Texture", "Mobile/Diffuse", "Legacy Shaders/Diffuse", "Mobile/Unlit (Supports Lightmap)", "Unlit/Transparent Colored"}) {
        shader = at<void* (*)(void*, const void*)>(0x4416450u)(il2cpp::string_new(n), nullptr);
        if (g::alive(shader)) { LOGI("23.1.3-arena+: shader %s", n); break; }
    }
    if (!g::alive(shader) || tex == nullptr) return nullptr;
    void* m = il2cpp::object_new(il2cpp::find_class("UnityEngine", "Material"));
    at<void (*)(void*, void*, const void*)>(0x441680Cu)(m, shader, nullptr);
    at<void (*)(void*, void*, const void*)>(0x4416DC8u)(m, tex, nullptr);
    return m;
}
inline void* box_texture() {
    std::vector<uint32_t> px(16 * 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 16; ++x) px[y * 16 + x] = rgb(kPalette[x % kColors], 1.0f - 0.15f * y);
    return texture(16, 4, px);
}
inline void* native_texture() {
    namespace n = arena_van_2313;
    std::vector<uint32_t> px;
    for (unsigned char c : n::kPixels) px.push_back(rgb(n::kColors[c]));
    return texture(n::kSide, n::kSide, px);
}
struct V2 { float u, v; };
inline void* make_mesh(const std::vector<Vec3>& v, const std::vector<V2>& uv, const std::vector<int32_t>& tri);
inline void* native_mesh() {
    std::vector<Vec3> v;
    std::vector<V2> uv;
    std::vector<int32_t> tri;
    for (const auto& p : arena_van_2313::kVerts) {
        v.push_back(Vec3{p[0], p[1], p[2]});
        uv.push_back(V2{p[3], p[4]});
    }
    for (uint16_t i : arena_van_2313::kTris) tri.push_back(i);
    return make_mesh(v, uv, tri);
}
inline void* box_mesh() {
    std::vector<Vec3> v;
    std::vector<V2> uv;
    std::vector<int32_t> tri;
    for (const Box& b : kVan) {
        const float lo[3] = {b.x0, b.y0, b.z0}, hi[3] = {b.x1, b.y1, b.z1};
        for (int axis = 0; axis < 3; ++axis) {
            for (int side = 0; side < 2; ++side) {
                const int p = (axis + 1) % 3, q = (axis + 2) % 3, n = static_cast<int>(v.size());
                const int shade = axis == 1 ? (side ? 0 : 3) : axis == 0 ? 1 : 2;
                for (int k = 0; k < 4; ++k) {
                    float c[3];
                    c[axis] = side ? hi[axis] : lo[axis];
                    c[p] = k == 1 || k == 2 ? hi[p] : lo[p];
                    c[q] = k >= 2 ? hi[q] : lo[q];
                    v.push_back(Vec3{c[0], c[1], c[2]});
                    uv.push_back(V2{(b.color + 0.5f) / 16.0f, (shade + 0.5f) / 4.0f});
                }
                for (int k : side ? std::initializer_list<int>{0, 1, 2, 0, 2, 3} : std::initializer_list<int>{0, 2, 1, 0, 3, 2}) tri.push_back(n + k);
            }
        }
    }
    return make_mesh(v, uv, tri);
}
inline void* make_mesh(const std::vector<Vec3>& v, const std::vector<V2>& uv, const std::vector<int32_t>& tri) {
    void *av = managed_array("UnityEngine", "Vector3", v), *au = managed_array("UnityEngine", "Vector2", uv),
         *ai = managed_array("System", "Int32", tri);
    if (av == nullptr || au == nullptr || ai == nullptr) return nullptr;
    void* m = il2cpp::object_new(il2cpp::find_class("UnityEngine", "Mesh"));
    at<void (*)(void*, const void*)>(0x440BA8Cu)(m, nullptr);
    at<void (*)(void*, void*, const void*)>(0x440C850u)(m, av, nullptr);
    at<void (*)(void*, void*, const void*)>(0x440CA54u)(m, au, nullptr);
    at<void (*)(void*, void*, const void*)>(0x440D644u)(m, ai, nullptr);
    at<void (*)(void*, const void*)>(0x440E150u)(m, nullptr);
    at<void (*)(void*, const void*)>(0x440E058u)(m, nullptr);
    return m;
}
inline bool cast(Vec3 from, Vec3 dir, float len, Vec3* hit_at) {
    alignas(8) char hit[64] = {};
    if (!at<bool (*)(Vec3, Vec3, void*, float, int32_t, int32_t, const void*)>(0x45A89D8u)(from, dir, hit, len, -1, 1, nullptr)) return false;
    *hit_at = *reinterpret_cast<Vec3*>(hit);
    return true;
}
// The far end of the longest clear line from the player, on ground of the same height.
inline bool van_place(Vec3 p, Vec3* out, Vec3* face) {
    float best = 8.0f;
    for (int i = 0; i < 16; ++i) {
        const float a = i * 0.3927f;
        const Vec3 d{std::cos(a), 0, std::sin(a)};
        Vec3 wall, ground;
        if (!cast(Vec3{p.x + d.x, p.y + 0.6f, p.z + d.z}, d, 60.0f, &wall)) continue;
        const float len = std::hypot(wall.x - p.x, wall.z - p.z) - 3.2f;
        if (len <= best) continue;
        const Vec3 c{p.x + d.x * len, p.y + 0.6f, p.z + d.z * len};
        if (!cast(c, Vec3{0, -1, 0}, 4.0f, &ground) || std::fabs(ground.y - (p.y - 1.0f)) > 1.2f) continue;
        best = len;
        *out = ground;
        *face = Vec3{-d.x, 0, -d.z};
    }
    return best > 8.0f;
}
inline void make_van(void* control) {
    void* t = at<void* (*)(void*, const void*)>(0x4436F18u)(control, nullptr);
    Vec3 pos, face;
    if (!van_place(physics_trace_2313::detail::pos_of(t), &pos, &face)) return;
    void *material = van_material(native_texture()), *mesh = native_mesh();
    const bool native = material != nullptr && mesh != nullptr;
    if (!native) {
        material = van_material(box_texture());
        mesh = box_mesh();
    }
    if (material == nullptr || mesh == nullptr) {
        LOGE("23.1.3-arena+: no van, material %p mesh %p", material, mesh);
        return;
    }
    void* go = new_go("ArenaPlusVan", nullptr, 0);
    at<void (*)(void*, void*, const void*)>(0x44092C8u)(add(go, "UnityEngine", "MeshFilter"), mesh, nullptr);
    at<void (*)(void*, void*, const void*)>(0x440AE10u)(add(go, "UnityEngine", "MeshRenderer"), material, nullptr);
    void* box = add(go, "UnityEngine", "BoxCollider");
    at<void (*)(void*, Vec3, const void*)>(0x45AC1ECu)(box, native ? Vec3{0, 1.55f, 0} : Vec3{0, 1.3f, 0.1f}, nullptr);
    at<void (*)(void*, Vec3, const void*)>(0x45AC324u)(box, native ? Vec3{arena_van_2313::kSize[0], 3.1f, arena_van_2313::kSize[2]} : Vec3{2.2f, 2.6f, 4.6f}, nullptr);
    struct Quat { float x, y, z, w; };
    const float yaw = std::atan2(-face.z, face.x) * 0.5f;  // +x to face
    at<void (*)(void*, Vec3, const void*)>(0x4442AF8u)(go_transform(go), pos, nullptr);
    at<void (*)(void*, Quat, const void*)>(0x4442D74u)(go_transform(go), Quat{0, std::sin(yaw), 0, std::cos(yaw)}, nullptr);
    g_van.set(go);
    g_van_at = pos;
    LOGI("23.1.3-arena+: %s van at (%.1f %.1f %.1f)", native ? "native" : "box", pos.x, pos.y, pos.z);
}

// ---------------------------------------------------------------------- The shop
constexpr float kCardW = 220, kCardH = 330, kCardStep = 236, kCardY = 45;
inline Weak g_window, g_text[kBuffs], g_price[kBuffs], g_head, g_hint;
inline bool g_open = false;
constexpr const char* kAbout[kBuffs] = {"+10% damage", "-8% damage taken", "+6% speed", "+0.5 HP/sec", "Refill all ammo"};
constexpr uint32_t kIconColor[kBuffs] = {0xF04838, 0x58A8F8, 0xF8D848, 0x58E060, 0xE8A040};
// 8x8, top row first.
constexpr uint8_t kIcon[kBuffs][8] = {
    {0x03, 0x07, 0x0E, 0x1C, 0xB8, 0x70, 0x60, 0x90}, {0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x7E, 0x3C, 0x18},
    {0x1C, 0x38, 0x70, 0xFE, 0x1C, 0x38, 0x60, 0x80}, {0x66, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C, 0x18, 0x00},
    {0x24, 0x7E, 0x7E, 0x7E, 0x7E, 0x7E, 0x00, 0x7E}};

inline void* card_texture(int b) {
    constexpr int W = 44, H = 66;
    std::vector<uint32_t> px(W * H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const int top = H - 1 - y;
            uint32_t c = top % 2 ? 0x1E96E8 : 0x2AA4F4;
            if (top < 14) c = 0x1826B8;
            if (top > 50) c = 0x141E90;
            if (x == 0 || y == 0 || x == W - 1 || y == H - 1) c = 0xF8E040;
            const int ix = (x - 10) / 3, iy = (top - 18) / 3;
            if (x >= 10 && x < 34 && top >= 18 && top < 42 && (kIcon[b][iy] >> (7 - ix) & 1)) c = kIconColor[b];
            px[y * W + x] = rgb(c);
        }
    }
    return texture(W, H, px);
}
inline void widget(void* w, int32_t width, int32_t height, int32_t depth) {
    at<void (*)(void*, void*, const void*)>(0x14B7A2Cu)(w, nullptr, nullptr);  // SetAnchor(null)
    if (width > 0) at<void (*)(void*, int32_t, int32_t, const void*)>(0x14B8DC8u)(w, width, height, nullptr);
    at<void (*)(void*, int32_t, const void*)>(0x14B963Cu)(w, depth, nullptr);
}
inline void* copy_go(void* go, void* parent, const char* name, float x, float y) {
    void* c = at<void* (*)(void*, void*, bool, uint64_t, void*)>(g::kInstantiateRva)(go, parent, true, 0u, nullptr);
    if (!g::alive(c)) return nullptr;
    reinterpret_cast<g::SetObjFn>(g::g_unity.set_name.ptr)(c, il2cpp::string_new(name), g::g_unity.set_name.info);
    g::set_local_position(go_transform(c), g::Vec3{x, y, 0});
    return c;
}
inline void scale(void* go, float k) {
    at<void (*)(void*, Vec3, const void*)>(0x4443278u)(go_transform(go), Vec3{k, k, 1}, nullptr);
}
// A click also reaches what is not a widget: the stock button's own action.
inline void strip(void* go) {
    void* parts = g::components_in_children(go_transform(go), g::g_behaviour_type);
    for (int32_t i = 0; i < g::array_length(parts); ++i) {
        void* c = g::array_at(parts, i);
        if (!g::alive(c)) continue;
        const char* k = il2cpp::class_get_name(il2cpp::object_get_class(c));
        const std::string kind = k != nullptr ? k : "";
        const bool keep = kind.rfind("UI", 0) == 0 && kind != "UIButtonMessage" && kind != "UIEventListener" &&
                          kind != "UIEventTrigger" && kind != "UIForwardEvents";
        if (!keep) at<void (*)(void*, const void*)>(0x4422D94u)(c, nullptr);
    }
}
inline void* make_label(void* stock, void* parent, float x, float y, int w, int h, int size) {
    void* labels = g::components_in_children(g::call_obj(g::g_unity.comp_transform, stock), g::g_label_type);
    if (g::array_length(labels) == 0) return nullptr;
    void* go = copy_go(component_go(g::array_at(labels, 0)), parent, "ArenaPlusLabel", x, y);
    if (go == nullptr) return nullptr;
    strip(go);
    scale(go, 1.0f);
    void* l = at<void* (*)(void*, void*, const void*)>(0x44082A4u)(go, g::g_label_type, nullptr);
    widget(l, w, h, 420);
    at<void (*)(void*, int32_t, const void*)>(0x4E4FF00u)(l, 0, nullptr);  // shrink to fit
    at<void (*)(void*, int32_t, const void*)>(0x4E50024u)(l, 0, nullptr);  // any line count
    at<void (*)(void*, int32_t, const void*)>(0x4E4F9DCu)(l, size, nullptr);
    struct Color { float r, g, b, a; };
    at<void (*)(void*, Color, const void*)>(0x14B9214u)(l, Color{1, 1, 1, 1}, nullptr);
    return go;
}
inline void* make_button(void* stock, void* parent, const char* name, float x, float y, float k) {
    void* go = copy_go(component_go(stock), parent, name, x + 56.0f * k, y - 28.0f * k)  /* the stock button is off its own origin */;
    if (go == nullptr) return nullptr;
    strip(go);
    scale(go, k);
    void* widgets = g::components_in_children(go_transform(go), g::type_object("", "UIWidget"));
    for (int32_t i = 0; i < g::array_length(widgets); ++i) {
        void* w = g::array_at(widgets, i);
        const int32_t d = at<int32_t (*)(void*, const void*)>(0x14B9634u)(w, nullptr);
        at<void (*)(void*, int32_t, const void*)>(0x14B963Cu)(w, d + 400, nullptr);
    }
    return go;
}
inline void set_text(void* go, const char* text) {
    if (go != nullptr) g::relabel(go_transform(go), text);
}
inline void make_shop() {
    void *stock = find_button("ShopButton", "ObjectForCenter"), *pause = find_button("Pause Button", "TopLeftAnchor");
    if (stock == nullptr || pause == nullptr) return;
    void* root = g::call_obj(g::g_unity.parent, g::call_obj(g::g_unity.parent, g::call_obj(g::g_unity.comp_transform, pause)));
    const int32_t layer = at<int32_t (*)(void*, const void*)>(0x4421910u)(component_go(stock), nullptr);
    void* window = new_go("ArenaPlusWindow", root, layer);
    void* t = go_transform(window);
    g_window.set(window);
    for (int b = 0; b < kBuffs; ++b) {
        const float x = (b - 2) * kCardStep;
        void* card = new_go("ArenaPlusCard", t, layer);
        g::set_local_position(go_transform(card), g::Vec3{x, kCardY, 0});
        void* pic = add(card, "", "UITexture");
        at<void (*)(void*, void*, const void*)>(0x4FF1DCCu)(pic, card_texture(b), nullptr);
        widget(pic, static_cast<int32_t>(kCardW), static_cast<int32_t>(kCardH), 400);
        set_text(make_label(stock, t, x, kCardY + 130, 200, 50, 36), kSpecs[b].name);
        g_text[b].set(make_label(stock, t, x, kCardY - 68, 200, 50, 24));
        g_price[b].set(make_button(stock, t, ("ArenaPlusBuff" + std::to_string(b)).c_str(), x, kCardY - 128, 1.5f));
    }
    g_head.set(make_label(stock, t, 0, 260, 700, 60, 48));
    set_text(make_button(stock, t, "ArenaPlusClose", 2 * kCardStep, 265, 1.1f), "Close");
    g_hint.set(make_label(stock, root, 0, -90, 500, 50, 34));
    set_text(g_hint.get(), "Tap the van");
    show(g_hint.get(), false);
    g_open = false;
    LOGI("23.1.3-arena+: shop made");
}
inline void refresh() {
    char text[64];
    show(g_window.get(), g_open);
    if (!g_open) return;
    std::snprintf(text, sizeof text, "Trader: %d coins to spend", g_run.budget);
    set_text(g_head.get(), text);
    for (int b = 0; b < kBuffs; ++b) {
        const bool full = b != kAmmo && g_run.level[b] >= kSpecs[b].max;
        if (b == kAmmo) std::snprintf(text, sizeof text, "%s", kAbout[b]);
        else std::snprintf(text, sizeof text, "%s\n%d/%d", kAbout[b], g_run.level[b], kSpecs[b].max);
        set_text(g_text[b].get(), text);
        std::snprintf(text, sizeof text, "%d coins", price(b));
        set_text(g_price[b].get(), full ? "MAX" : text);
    }
}

constexpr float kNear = 6.0f;
inline int64_t g_make_ms = 0;
inline int g_budget_shown = -1;
// A short tap in the middle of the screen, where there are no joystick and buttons,
// whichever hand they are set for; a drag of the camera is not a tap.
inline bool tapped(Vec3* where) {
    static auto up = g::resolve_call("UnityEngine", "Input", "GetMouseButtonUp", 1);
    static auto width = g::resolve_call("UnityEngine", "Screen", "get_width", 0);
    static auto height = g::resolve_call("UnityEngine", "Screen", "get_height", 0);
    static Vec3 from{};
    static int64_t down_ms = 0;
    if (!up.ok() || !width.ok() || !height.ok()) return false;
    const Vec3 m = at<Vec3 (*)(const void*)>(0x2FEB690u)(nullptr);
    const int64_t now = now_ms();
    if (at<bool (*)(int32_t, const void*)>(0x2FEB370u)(0, nullptr)) {
        from = m;
        down_ms = now;
    }
    if (down_ms == 0 || !reinterpret_cast<bool (*)(int32_t, void*)>(up.ptr)(0, up.info)) return false;
    const bool quick = now - down_ms < 350;
    down_ms = 0;
    const float w = reinterpret_cast<int32_t (*)(void*)>(width.ptr)(width.info);
    const float h = reinterpret_cast<int32_t (*)(void*)>(height.ptr)(height.info);
    *where = from;
    return quick && std::hypot(m.x - from.x, m.y - from.y) < 0.04f * h && from.x > 0.27f * w &&
           from.x < 0.73f * w && from.y > 0.2f * h && from.y < 0.92f * h;
}
inline bool tapped_van() {
    Vec3 m;
    if (!tapped(&m)) return false;
    void* camera = at<void* (*)(const void*)>(0x441C34Cu)(nullptr);
    if (!g::alive(camera)) return false;
    struct Ray { Vec3 o, d; };
    const Ray r = at<Ray (*)(void*, Vec3, const void*)>(0x441C300u)(camera, m, nullptr);
    const Vec3 c{g_van_at.x - r.o.x, g_van_at.y + 1.3f - r.o.y, g_van_at.z - r.o.z};
    const float along = c.x * r.d.x + c.y * r.d.y + c.z * r.d.z;
    const float off = c.x * c.x + c.y * c.y + c.z * c.z - along * along;
    return along > 0 && off < 2.3f * 2.3f;
}
inline void trader(void* control) {
    const int64_t now = now_ms();
    if ((g_van.get() == nullptr || g_window.get() == nullptr) && now - g_make_ms > 1000) {
        g_make_ms = now;
        if (g_van.get() == nullptr) make_van(control);
        if (g_window.get() == nullptr) {
            make_shop();
            refresh();
        }
    }
    if (g_van.get() == nullptr || g_window.get() == nullptr) return;
    const Vec3 p = physics_trace_2313::detail::pos_of(at<void* (*)(void*, const void*)>(0x4436F18u)(control, nullptr));
    const bool near = std::hypot(p.x - g_van_at.x, p.z - g_van_at.z) < kNear;
    const bool was = g_open;
    if (!near) g_open = false;
    else if (!g_open && tapped_van()) g_open = true;
    static bool hint = false;
    if (hint != (near && !g_open)) show(g_hint.get(), hint = near && !g_open);
    if (was != g_open || (g_open && g_budget_shown != g_run.budget)) {
        if (was != g_open) LOGI("23.1.3-arena+: shop %s", g_open ? "opened" : "closed");
        g_budget_shown = g_run.budget;
        refresh();
    }
}

inline void (*o_click)(void*, const void*) = nullptr;
inline void h_click(void* button, const void* m) {
    const std::string name = g::g_unity.ok() ? g::object_name(button) : std::string();
    if (name.rfind("ArenaPlus", 0) != 0) return o_click(button, m);
    if (name == "ArenaPlusClose") g_open = false;
    else LOGI("23.1.3-arena+: buy %s -> %d", name.c_str(), buy(name.back() - '0'));
    refresh();
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    struct { uintptr_t rva; void* hook; void** orig; } hooks[] = {
        {0x1E49DF4u, (void*)&h_hurt, (void**)&o_hurt},
        {0x4E6FC24u, (void*)&h_click, (void**)&o_click},
        {0x14F948Cu, (void*)&h_coin, (void**)&o_coin},
    };
    int n = 0;
    for (const auto& h : hooks) {
        if (shadowhook_hook_func_addr(reinterpret_cast<void*>(base + h.rva), h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-arena+: hook %lx failed", static_cast<unsigned long>(h.rva));
            continue;
        }
        ++n;
    }
    g_prev_damage = wear_buffs_2313::detail::g_extra_damage;
    wear_buffs_2313::detail::g_extra_damage = &extra_damage;
    wear_buffs_2313::detail::g_extra_speed = &speed_bonus;
    arena_2313::detail::g_wave_done = &wave_done;
    arena_2313::detail::g_plus_frame = &frame;
    LOGI("23.1.3-arena+: hooks %d/3", n);
    return n == 3;
}

}  // namespace arena_plus_2313
