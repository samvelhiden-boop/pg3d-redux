#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) equip button diagnostics (Redux v8.8, read-only)
//
// Reported: selecting a wear item that is owned but not worn shows no "Equip"
// button. Static analysis found where the armory lays the item buttons out
// (ShopNGUIController 0x38FF544) but not where it hides them, so this module
// observes it at runtime instead.
//
// It hooks UnityEngine.GameObject.SetActive(bool) (RVA 0x4421A10) and, for
// objects whose name contains "quip" (Equip / Unequip / equipped labels),
// logs the new state and the caller's RVA. The original is always called with
// the original argument; nothing is changed. Name lookups only happen for the
// first kMaxChecks calls after a 60 s startup quiet period, then the hook is a plain
// pass-through.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace equip_diag_2313 {
namespace detail {

constexpr uintptr_t kSetActiveRva = 0x4421A10u;
constexpr uintptr_t kGetNameRva = 0x4409188u;  // UnityEngine.Object.get_name
constexpr uint64_t kMaxChecks = 200000u;
constexpr uint64_t kQuietUs = 60000000u;  // skip the startup scene loads
constexpr int kMaxLogs = 300;

using SetActiveFn = void (*)(void* self, bool value, void* method);
using GetNameFn = void* (*)(void* self, void* method);

inline SetActiveFn g_orig = nullptr;
inline GetNameFn g_get_name = nullptr;
inline uintptr_t g_base = 0u;
inline uint64_t g_checks = 0u;
inline int g_logs = 0;
inline uint64_t g_armed_us = 0u;

inline uint64_t now_us() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000u +
           static_cast<uint64_t>(ts.tv_nsec) / 1000u;
}

inline void set_active_hook(void* self, bool value, void* method) {
    void* ret = __builtin_return_address(0);
    if (g_orig != nullptr) g_orig(self, value, method);
    if (self == nullptr || g_get_name == nullptr || g_logs >= kMaxLogs ||
        g_checks >= kMaxChecks || now_us() - g_armed_us < kQuietUs) {
        return;
    }
    ++g_checks;
    const std::string name = il2cpp::to_utf8(g_get_name(self, nullptr), 48u);
    if (name.find("quip") == std::string::npos) return;
    ++g_logs;
    const uintptr_t r = reinterpret_cast<uintptr_t>(ret);
    LOGI("23.1.3-equip-diag: SetActive(%s) on '%s' from 0x%" PRIxPTR,
         value ? "true" : "false", name.c_str(), r > g_base ? r - g_base : r);
}

inline bool install(uintptr_t il2cpp_base) {
    if (il2cpp_base == 0u) return false;
    g_base = il2cpp_base;
    g_get_name = reinterpret_cast<GetNameFn>(il2cpp_base + kGetNameRva);
    void* info = il2cpp::find_method_info("UnityEngine", "GameObject", "SetActive", 1);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kSetActiveRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-equip-diag: GameObject.SetActive resolved to %p, expected %p;"
             " not hooked",
             ptr, expected);
        return false;
    }
    if (!hook::install({"UnityEngine", "GameObject", "SetActive", 1},
                       reinterpret_cast<void*>(&set_active_hook),
                       reinterpret_cast<void**>(&g_orig), true)) {
        LOGE("23.1.3-equip-diag: GameObject.SetActive could not be hooked");
        return false;
    }
    g_armed_us = now_us();
    LOGI("23.1.3-equip-diag: armed (logs SetActive on objects named *quip*)");
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace equip_diag_2313
