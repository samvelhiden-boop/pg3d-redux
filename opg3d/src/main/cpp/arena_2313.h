#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- Arena repairs (v11.32). Everything here acts in Arena only.
//
//   Wave coin   ZombieCreator.WaveEnd (0x4DDCE78) asks Initializer (0x2ED6B94) for
//               the coin, which refuses unless the game is logged in to the server
//               socket (0x3DCB4D0). Redux has none, so the check answers yes while
//               the wave's reward is being made.
//   Ammo        A picked up weapon the player owns only gets its own ammo
//               (0x1436060). Redux players own everything, so it was nearly always
//               a weapon in no slot. The equipped weapon of the same category gets
//               its clip too, by the same stock method (so never above the maximum).
//   Map edge    CharacterController.Move may push the player out of an overlapping
//               mob, up or through a wall, and Arena maps have no floor of death below. A
//               move that ends behind solid scenery is undone; a player with nothing
//               underneath is put back on the last ground stood on.
// -----------------------------------------------------------------------------

#include <cmath>
#include <cstdint>
#include <unordered_map>

#include "gadget_buffs_2313.h"
#include "physics_trace_2313.h"

namespace arena_2313 {
namespace detail {

using gadget_buffs_2313::detail::at;
using gadget_buffs_2313::detail::in_arena;
using gadget_buffs_2313::detail::ptr_at;
using physics_trace_2313::detail::Vec3;
using physics_trace_2313::detail::now_ms;
namespace g = gallery_almanach_2313::detail;

// ------------------------------------------------------------------- Wave coin
// The main thread's WaveEnd is running. Not a counter: an exception skips the reset.
inline bool g_wave = false;
// arena_plus_2313
inline void (*g_wave_done)(void* creator) = nullptr;
inline void (*g_plus_frame)(void* control) = nullptr;
inline void (*o_wave)(void*, const void*) = nullptr;
inline void h_wave(void* s, const void* m) {
    g_wave = in_arena();
    o_wave(s, m);
    g_wave = false;
    if (g_wave_done != nullptr) g_wave_done(s);
}
inline bool (*o_logged)(const void*, const void*) = nullptr;
// Set by game_modes_2313.h while the button that enters a match is updated.
inline bool g_enter_button = false;
inline bool h_logged(const void* a, const void* b) {
    if (g_enter_button) return true;
    return o_logged(a, b) || g_wave;
}

// ------------------------------------------------------------------------ Ammo
inline bool g_pickup = false;
inline void (*o_pickup)(void*, void*, bool, int32_t, int32_t, const void*) = nullptr;
inline void h_pickup(void* s, void* rec, bool b, int32_t x, int32_t y, const void* m) {
    g_pickup = in_arena();
    o_pickup(s, rec, b, x, y, m);
    g_pickup = false;
}
inline int32_t list_count(void* list) {
    return list != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(list) + 0x18) : 0;
}
inline void* list_at(void* list, int32_t i) { return g::array_at(ptr_at(list, 0x10), i); }
inline int32_t category(void* weapon) {
    void* rec = weapon != nullptr ? ptr_at(weapon, 0x20) : nullptr;
    return rec != nullptr ? at<int32_t (*)(void*, const void*)>(0x21F38E0u)(rec, nullptr) : -1;
}
inline int32_t reserve(void* w) { return at<int32_t (*)(void*, const void*)>(0x16ABF84u)(w, nullptr); }

inline bool (*o_ammo)(void*, int32_t, const void*) = nullptr;
inline bool h_ammo(void* s, int32_t i, const void* m) {
    const bool r = o_ammo(s, i, m);
    if (!g_pickup || s == nullptr) return r;
    void* equipped = ptr_at(s, 0x78);
    void* all = ptr_at(s, 0x80);
    if (equipped == nullptr || all == nullptr || i < 0 || i >= list_count(all)) return r;
    void* found = list_at(all, i);
    const int32_t want = category(found);
    void* mate = nullptr;
    for (int32_t k = 0; k < list_count(equipped); ++k) {
        void* w = list_at(equipped, k);
        if (w == found) return r;  // in a slot: stock did the job
        if (w != nullptr && want >= 0 && category(w) == want) mate = w;
    }
    for (int32_t k = 0; mate != nullptr && k < list_count(all); ++k) {
        if (list_at(all, k) != mate) continue;
        const int32_t was = reserve(mate);
        const bool given = o_ammo(s, k, m);
        LOGI("23.1.3-arena: ammo for the slot's weapon %d -> %d", was, reserve(mate));
        return r || given;
    }
    return r;
}

// -------------------------------------------------------------------- Map edge
struct Bot {
    int64_t seen;
    Vec3 at;
};
inline std::unordered_map<void*, Bot> g_bots;  // by root transform
inline void (*o_bot)(void*, const void*) = nullptr;
inline void* root_of(void* component) {
    void* t = at<void* (*)(void*, const void*)>(0x4436F18u)(component, nullptr);
    return t != nullptr ? at<void* (*)(void*, const void*)>(0x4444370u)(t, nullptr) : nullptr;
}
inline void h_bot(void* s, const void* m) {
    if (s != nullptr && in_arena()) {
        if (g_bots.size() > 400) g_bots.clear();
        void* root = root_of(s);
        g_bots[root] = Bot{now_ms(), physics_trace_2313::detail::pos_of(
            at<void* (*)(void*, const void*)>(0x4436F18u)(s, nullptr))};
    }
    o_bot(s, m);
}

// Scenery: solid, no rigid body, not a mob.
inline bool scenery_between(Vec3 a, Vec3 b) {
    const float d = physics_trace_2313::detail::dist(a, b);
    if (d < 0.005f) return false;
    const Vec3 dir{(b.x - a.x) / d, (b.y - a.y) / d, (b.z - a.z) / d};
    alignas(8) char hit[64] = {};
    if (!at<bool (*)(Vec3, Vec3, void*, float, int32_t, int32_t, const void*)>(0x45A89D8u)(
            a, dir, hit, d, -1, 1, nullptr)) {
        return false;
    }
    void* c = at<void* (*)(void*, const void*)>(0x45AB17Cu)(hit, nullptr);
    if (!g::alive(c) || g::alive(at<void* (*)(void*, const void*)>(0x45AB4FCu)(c, nullptr))) return false;
    const char* kind = il2cpp::class_get_name(il2cpp::object_get_class(c));
    if (kind != nullptr && std::string(kind) == "CharacterController") return false;
    const auto bot = g_bots.find(root_of(c));
    if (bot != g_bots.end() && now_ms() - bot->second.seen < 5000) return false;
    return true;
}
inline bool ground_below(Vec3 p) {
    return at<bool (*)(Vec3, Vec3, float, int32_t, int32_t, const void*)>(0x45A8590u)(
        Vec3{p.x, p.y, p.z}, Vec3{0, -1, 0}, 300.0f, -1, 1, nullptr);
}
inline void place(void* t, Vec3 p) { at<void (*)(void*, Vec3, const void*)>(0x4442AF8u)(t, p, nullptr); }

inline bool mob_near(Vec3 p) {
    const int64_t now = now_ms();
    for (const auto& b : g_bots) {
        if (now - b.second.seen < 500 && physics_trace_2313::detail::dist(b.second.at, p) < 6.0f) return true;
    }
    return false;
}

// After CharacterController.Move of our own player, d being what was asked. A mob
// overlapping the player makes Move throw the player out of it: a metre a call, up or
// through a wall. The throw is kept, but to a step the walls can hold.
constexpr float kSide = 0.2f, kUp = 0.1f, kStep = 0.6f;
inline bool after_move(void* t, Vec3 was, Vec3 d, Vec3 is) {
    if (!in_arena()) return false;
    const Vec3 moved = is;
    const float asked = std::sqrt(d.x * d.x + d.z * d.z);
    if (mob_near(was)) {
        const float x = is.x - was.x, z = is.z - was.z, side = std::sqrt(x * x + z * z);
        if (side > asked + kSide) {
            is.x = was.x + x * (asked + kSide) / side;
            is.z = was.z + z * (asked + kSide) / side;
        }
        const float up = std::fmax(d.y, 0.0f) + (asked > 0.01f ? kStep : kUp);
        if (is.y - was.y > up) is.y = was.y + up;
    }
    const bool thrown = is.x != moved.x || is.y != moved.y || is.z != moved.z;
    const bool through = scenery_between(was, is);
    if (through) is = was;
    if (!thrown && !through) return false;
    if (physics_trace_2313::detail::may_log(now_ms()))
        LOGW("23.1.3-arena: thrown (%.2f %.2f %.2f) -> (%.2f %.2f %.2f), now (%.2f %.2f %.2f)", was.x,
         was.y, was.z, moved.x, moved.y, moved.z, is.x, is.y, is.z);
    place(t, is);
    return true;
}

inline void* g_owner = nullptr;
inline Vec3 g_safe{};
inline bool g_have_safe = false;
inline int64_t g_void_ms = 0, g_check_ms = 0;
// Every frame of our own player's FirstPersonControlSharp.
inline void frame(void* control, void* t, Vec3 p) {
    g_wave = g_pickup = false;
    if (g_plus_frame != nullptr) g_plus_frame(control);
    if (!in_arena()) {
        g_owner = nullptr;
        return;
    }
    if (control != g_owner) {
        g_owner = control;
        g_have_safe = false;
        g_void_ms = 0;
    }
    const int64_t now = now_ms();
    if (now - g_check_ms < 200) return;
    g_check_ms = now;
    if (ground_below(p)) {
        g_void_ms = 0;
        void* cc = ptr_at(control, 0xE8);
        if (cc != nullptr && at<bool (*)(void*, const void*)>(0x45ACA28u)(cc, nullptr)) {
            g_safe = p;
            g_have_safe = true;
        }
        return;
    }
    if (g_void_ms == 0) g_void_ms = now;
    if (!g_have_safe || now - g_void_ms < 600) return;
    void* player = ptr_at(control, 0xC0);
    void* impact = at<void* (*)(void*, const void*)>(0x47BC06Cu)(player, nullptr);
    if (impact != nullptr) *reinterpret_cast<Vec3*>(static_cast<char*>(impact) + 0x30) = Vec3{};
    *reinterpret_cast<float*>(static_cast<char*>(control) + 0x3B4) = 0.0f;  // vertical speed
    place(t, Vec3{g_safe.x, g_safe.y + 0.3f, g_safe.z});
    g_void_ms = 0;
    LOGW("23.1.3-arena: off the map at (%.1f %.1f %.1f), back to (%.1f %.1f %.1f)", p.x, p.y, p.z,
         g_safe.x, g_safe.y, g_safe.z);
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    struct { uintptr_t rva; void* hook; void** orig; } hooks[] = {
        {0x4DDCE78u, (void*)&h_wave, (void**)&o_wave},
        {0x3DCB4D0u, (void*)&h_logged, (void**)&o_logged},
        {0x47D51F4u, (void*)&h_pickup, (void**)&o_pickup},
        {0x1436060u, (void*)&h_ammo, (void**)&o_ammo},
        {0x13A6580u, (void*)&h_bot, (void**)&o_bot},
    };
    int n = 0;
    for (const auto& h : hooks) {
        if (shadowhook_hook_func_addr(reinterpret_cast<void*>(base + h.rva), h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-arena: hook %lx failed", static_cast<unsigned long>(h.rva));
            continue;
        }
        ++n;
    }
    physics_trace_2313::detail::g_after_move = &after_move;
    physics_trace_2313::detail::g_frame = &frame;
    LOGI("23.1.3-arena: hooks %d/5", n);
    return n == 5;
}

}  // namespace arena_2313
