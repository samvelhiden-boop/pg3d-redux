#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- read-only trace of player movement (v11.26 diagnostics).
//
// Logs every push (ImpactReceiver.AddImpact) and every sudden move of the
// controlled player. Changes nothing.
//
// AddImpact (0x27F8F28) adds direction * force / mass to the receiver's impact
// vector (+0x30); in the ordinary modes it is not capped and Update moves the
// CharacterController by it each frame. +0x60 is the FirstPersonControlSharp,
// whose vertical speed is at +0x3B4.
// -----------------------------------------------------------------------------

#include <time.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "gadget_buffs_2313.h"
#include "gallery_almanach_2313.h"
#include "il2cpp.h"
#include "log.h"
#include "shadowhook.h"

namespace physics_trace_2313 {
namespace detail {

struct Vec3 { float x, y, z; };

inline uintptr_t g_base = 0;
inline void* g_self = nullptr;
inline Vec3 g_last{};
inline int64_t g_beat_ms = 0;
inline int64_t g_window_ms = 0;
inline int g_window_logs = 0;

inline int64_t now_ms() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

// At most 40 lines a second, so a stuck push cannot flood the log.
inline bool may_log(int64_t now) {
    if (now - g_window_ms >= 1000) {
        g_window_ms = now;
        g_window_logs = 0;
    }
    return ++g_window_logs <= 40;
}

using ImpactFn = void (*)(void*, Vec3, float, float, float, int32_t, void*, void*, const void*);
inline ImpactFn o_impact = nullptr;
inline void h_impact(void* self, Vec3 dir, float force, float a, float b, int32_t type,
                     void* p, void* q, const void* m) {
    const uintptr_t from = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_base;
    auto* imp = self != nullptr ? reinterpret_cast<Vec3*>(static_cast<char*>(self) + 0x30) : nullptr;
    const Vec3 before = imp != nullptr ? *imp : Vec3{};
    if (o_impact != nullptr) o_impact(self, dir, force, a, b, type, p, q, m);
    if (imp == nullptr || !may_log(now_ms())) return;
    void* control = *reinterpret_cast<void**>(static_cast<char*>(self) + 0x60);
    LOGI("23.1.3-physics: PUSH %s from=%lx type=%d dir=(%.2f %.2f %.2f) force=%.1f decay=%.2f "
         "impact (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)",
         control == g_self ? "me" : "other", static_cast<unsigned long>(from), type, dir.x, dir.y,
         dir.z, force, a, before.x, before.y, before.z, imp->x, imp->y, imp->z);
}

// v11.27: only our own player. FirstPersonControlSharp: +0xC0 Player_move_c, +0xE8
// CharacterController. Catches whatever moves the player far in one step:
//   SETPOS  code wrote the position (caller address)
//   MOVE    CharacterController.Move ended further away than it was asked to
//   FRAME   neither of these: moved between two frames
inline void* g_tr = nullptr;
inline void* g_cc = nullptr;
inline char g_hit[96] = "-";
inline int64_t g_hit_ms = 0;
inline int g_dumps = 0;
// arena_2313: told of every Move and frame of our own player.
inline bool (*g_after_move)(void* transform, Vec3 was, Vec3 asked, Vec3 is) = nullptr;
inline void (*g_frame)(void* control, void* transform, Vec3 at) = nullptr;

struct Bounds { Vec3 c, e; };
inline Vec3 pos_of(void* t) {
    return reinterpret_cast<Vec3 (*)(void*, const void*)>(g_base + 0x4442A58u)(t, nullptr);
}

// Colliders around the place the player was thrown from.
inline void dump_around(Vec3 at) {
    namespace g = gallery_almanach_2313::detail;
    if (g_dumps >= 12) return;
    ++g_dumps;
    LOGW("23.1.3-physics: last touched '%s' %lld ms ago", g_hit,
         static_cast<long long>(now_ms() - g_hit_ms));
    void* arr = reinterpret_cast<void* (*)(Vec3, float, int32_t, int32_t, const void*)>(
        g_base + 0x45AA704u)(at, 3.0f, -1, 2, nullptr);  // triggers too
    const int32_t n = g::array_length(arr);
    for (int32_t i = 0; i < n && i < 30; ++i) {
        void* c = g::array_at(arr, i);
        if (!g::alive(c)) continue;
        const Bounds b = reinterpret_cast<Bounds (*)(void*, const void*)>(g_base + 0x45AC7A0u)(c, nullptr);
        const bool trigger = reinterpret_cast<bool (*)(void*, const void*)>(g_base + 0x45AC664u)(c, nullptr);
        LOGW("23.1.3-physics:   near %s '%s'%s center (%.1f %.1f %.1f) half (%.1f %.1f %.1f)",
             il2cpp::class_get_name(il2cpp::object_get_class(c)), g::object_name(c).c_str(),
             trigger ? " trigger" : "", b.c.x, b.c.y, b.c.z, b.e.x, b.e.y, b.e.z);
    }
}

inline float dist(Vec3 a, Vec3 b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

using SetPosFn = void (*)(void*, Vec3, const void*);
inline SetPosFn o_setpos = nullptr;
inline void h_setpos(void* t, Vec3 p, const void* m) {
    if (t != nullptr && t == g_tr) {
        const Vec3 was = pos_of(t);
        if (dist(was, p) > 1.5f) {
            LOGW("23.1.3-physics: SETPOS from=%lx (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)",
                 static_cast<unsigned long>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_base),
                 was.x, was.y, was.z, p.x, p.y, p.z);
            o_setpos(t, p, m);
            g_last = p;
            return;
        }
    }
    o_setpos(t, p, m);
}

using MoveFn = int32_t (*)(void*, Vec3, const void*);
inline MoveFn o_move = nullptr;
inline int32_t h_move(void* cc, Vec3 d, const void* m) {
    if (cc == nullptr || cc != g_cc || g_tr == nullptr) return o_move(cc, d, m);
    const uintptr_t from = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_base;
    const Vec3 was = pos_of(g_tr);
    const int32_t flags = o_move(cc, d, m);
    if (g_after_move != nullptr && g_after_move(g_tr, was, d, pos_of(g_tr))) return flags;
    const Vec3 is = pos_of(g_tr);
    const Vec3 want{was.x + d.x, was.y + d.y, was.z + d.z};
    const float asked = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (asked > 1.5f || dist(was, is) > asked + 1.0f) {
        LOGW("23.1.3-physics: MOVE from=%lx flags=%d asked (%.2f %.2f %.2f) (%.1f %.1f %.1f) -> "
             "(%.1f %.1f %.1f), %.1f m off",
             static_cast<unsigned long>(from), flags, d.x, d.y, d.z, was.x, was.y, was.z, is.x, is.y,
             is.z, dist(is, want));
        if (dist(was, is) > asked + 1.0f) dump_around(was);
        g_last = is;
    }
    return flags;
}

using HitFn = void (*)(void*, void*, const void*);
inline HitFn o_hit = nullptr;
inline void h_hit(void* self, void* hit, const void* m) {
    namespace g = gallery_almanach_2313::detail;
    // SkinName of every player gets here; ours is the one whose transform is g_tr.
    if (self != nullptr && hit != nullptr && now_ms() - g_hit_ms > 50 &&
        reinterpret_cast<void* (*)(void*, const void*)>(g_base + 0x4436F18u)(self, nullptr) == g_tr) {
        void* go = reinterpret_cast<void* (*)(void*, const void*)>(g_base + 0x45AD734u)(hit, nullptr);
        if (g::alive(go)) {
            std::snprintf(g_hit, sizeof(g_hit), "%s", g::object_name(go).c_str());
            g_hit_ms = now_ms();
        }
    }
    o_hit(self, hit, m);
}

using UpdateFn = void (*)(void*, const void*);
inline UpdateFn o_update = nullptr;
inline void h_update(void* self, const void* m) {
    void* player = self != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(self) + 0xC0) : nullptr;
    // Single-player Arena has no PhotonView, so "is mine" is false for the only player.
    if (player == nullptr || (!gadget_buffs_2313::detail::in_arena() &&
        !reinterpret_cast<bool (*)(void*, const void*)>(g_base + 0x47B3204u)(player, nullptr))) {
        o_update(self, m);
        return;
    }
    void* t = reinterpret_cast<void* (*)(void*, const void*)>(g_base + 0x4436F18u)(self, nullptr);
    if (t == nullptr) {
        o_update(self, m);
        return;
    }
    const Vec3 p = pos_of(t);
    if (self != g_self) {
        g_self = self;
        g_dumps = 0;
        LOGI("23.1.3-physics: player %p at (%.1f %.1f %.1f)", self, p.x, p.y, p.z);
    } else if (dist(p, g_last) > 1.5f) {
        LOGW("23.1.3-physics: FRAME (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)", g_last.x, g_last.y,
             g_last.z, p.x, p.y, p.z);
        dump_around(g_last);
    }
    g_tr = t;
    g_cc = *reinterpret_cast<void**>(static_cast<char*>(self) + 0xE8);
    g_last = p;
    o_update(self, m);
    if (g_frame != nullptr) g_frame(self, t, pos_of(t));
    const Vec3 q = pos_of(t);
    if (dist(q, g_last) > 1.5f) {
        LOGW("23.1.3-physics: UPDATE (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)", g_last.x, g_last.y,
             g_last.z, q.x, q.y, q.z);
        dump_around(g_last);
    }
    g_last = q;
    const int64_t now = now_ms();
    if (now - g_beat_ms >= 250) {
        g_beat_ms = now;
        LOGI("23.1.3-physics: at (%.1f %.1f %.1f) vy=%.1f touch='%s'", q.x, q.y, q.z,
             *reinterpret_cast<float*>(static_cast<char*>(self) + 0x3B4), g_hit);
    }
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    g_base = base;
    struct { uintptr_t rva; uint32_t op; void* hook; void** orig; } hooks[] = {
        {0x27F8F28u, 0xD102C3FFu, (void*)&h_impact, (void**)&o_impact},
        {0x17ECE68u, 0x6DB63BEFu, (void*)&h_update, (void**)&o_update},
        {0x4442AF8u, 0xD100C3FFu, (void*)&h_setpos, (void**)&o_setpos},
        {0x45AC8F0u, 0xD100C3FFu, (void*)&h_move, (void**)&o_move},
        {0x4CD17D4u, 0xFC190FEEu, (void*)&h_hit, (void**)&o_hit},
    };
    int n = 0;
    for (const auto& h : hooks) {
        void* p = reinterpret_cast<void*>(base + h.rva);
        if (*reinterpret_cast<const uint32_t*>(p) != h.op ||
            shadowhook_hook_func_addr(p, h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-physics: hook %lx failed", static_cast<unsigned long>(h.rva));
            continue;
        }
        ++n;
    }
    LOGI("23.1.3-physics: trace hooks %d/5", n);
    return n > 0;
}

}  // namespace physics_trace_2313
