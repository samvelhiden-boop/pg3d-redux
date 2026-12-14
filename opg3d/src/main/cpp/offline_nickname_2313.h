#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) editable nickname in offline mode (Redux v8.6)
//
// Why the nickname cannot be changed
// ----------------------------------
// The profile views pick between an editable nickname field and a read-only
// label in one method each:
//
//   PlayerProfileCharacterView.一丒业三丘且丐丝三()   RVA 0x402417C
//   ProfileView.一丒业三丘且丐丝三()                  RVA 0x413AD90
//
// Both read the game's offline flag directly -- the private static bool at
// +0x700 of class 丙一业三丅万丂丙丞 -- and when it is set they show the label
// (nicknameOffline) and hide the input (nicknameInput). Redux runs the game in
// its offline mode, so the field never appears.
//
// The rename itself is local: the input's submit event reaches
// PlayerProfileViewController, which validates the name and stores it through
// the Progress service (东丝丂丄业丕且丙丑, setter 0x1B5A920). No server is
// involved, so only the view switch is in the way.
//
// What this module does
// ---------------------
// Hooks both view methods. Around the original call the offline flag is read,
// cleared, the original runs (and shows the input), and the flag is put back
// exactly as it was. Nothing else in the game sees a changed flag. Each method
// pointer must equal base + its verified RVA, otherwise that method is left
// alone.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace offline_nickname_2313 {
namespace detail {

constexpr const char* kFlagClassNs = "";
constexpr const char* kFlagClass = "丙一业三丅万丂丙丞";
constexpr const char* kFlagField = "丛丝丕且且丘丞丌丕";  // private static bool, +0x700
constexpr const char* kViewMethod = "一丒业三丘且丐丝三";   // instance void, 0 args

struct Target {
    const char* klass;
    uintptr_t rva;
};
constexpr Target kTargets[] = {
    {"PlayerProfileCharacterView", 0x402417Cu},
    {"ProfileView", 0x413AD90u},
};

using ViewFn = void (*)(void* self, void* method);
inline ViewFn g_orig[2] = {nullptr, nullptr};
inline void* g_flag_field = nullptr;
inline int g_logged = 0;

inline void call_online(int index, void* self, void* method) {
    bool offline = false;
    if (g_flag_field != nullptr && il2cpp::field_static_get_value != nullptr) {
        il2cpp::field_static_get_value(g_flag_field, &offline);
    }
    if (offline && il2cpp::field_static_set_value != nullptr) {
        bool online = false;
        il2cpp::field_static_set_value(g_flag_field, &online);
    }
    if (g_orig[index] != nullptr) g_orig[index](self, method);
    if (offline && il2cpp::field_static_set_value != nullptr) {
        il2cpp::field_static_set_value(g_flag_field, &offline);
    }
    if (offline && g_logged < 4) {
        ++g_logged;
        LOGI("23.1.3-nickname: %s showed the editable nickname field (offline"
             " flag held off for the call)",
             kTargets[index].klass);
    }
}

inline void hook0(void* self, void* method) { call_online(0, self, method); }
inline void hook1(void* self, void* method) { call_online(1, self, method); }

inline bool install(uintptr_t il2cpp_base) {
    if (il2cpp_base == 0u) return false;
    void* flag_class = il2cpp::find_class(kFlagClassNs, kFlagClass);
    g_flag_field = flag_class != nullptr && il2cpp::class_get_field_from_name != nullptr
                       ? il2cpp::class_get_field_from_name(flag_class, kFlagField)
                       : nullptr;
    if (g_flag_field == nullptr || il2cpp::field_static_get_value == nullptr ||
        il2cpp::field_static_set_value == nullptr) {
        LOGE("23.1.3-nickname: offline flag %s.%s not found; nothing patched",
             kFlagClass, kFlagField);
        return false;
    }
    void* hooks[] = {reinterpret_cast<void*>(&hook0), reinterpret_cast<void*>(&hook1)};
    int installed = 0;
    for (int i = 0; i < 2; ++i) {
        void* info = il2cpp::find_method_info("", kTargets[i].klass, kViewMethod, 0);
        void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
        void* expected = reinterpret_cast<void*>(il2cpp_base + kTargets[i].rva);
        if (ptr == nullptr || ptr != expected) {
            LOGE("23.1.3-nickname: %s::%s resolved to %p, expected %p; skipped",
                 kTargets[i].klass, kViewMethod, ptr, expected);
            continue;
        }
        if (hook::install({"", kTargets[i].klass, kViewMethod, 0}, hooks[i],
                          reinterpret_cast<void**>(&g_orig[i]), true)) {
            ++installed;
        }
    }
    LOGI("23.1.3-nickname: armed (%d/2 profile views show the editable nickname"
         " field in offline mode)",
         installed);
    return installed > 0;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace offline_nickname_2313
