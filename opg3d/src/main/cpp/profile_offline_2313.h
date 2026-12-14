#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) own profile in offline mode (Redux v11.5)
//
// What was wrong (device, v11.4)
// ------------------------------
// The own profile showed the id, nickname, level and character, but:
//   * General: all "30 Days Stats" were "-" and the loadout grid was empty;
//   * Stats:   every global-wins and collection value was "-";
//   * League:  reset to its empty state;
//   * "Receiving data..." stayed on screen forever, on every tab.
//
// Why (proven from this exact libil2cpp.so)
// -----------------------------------------
// 1. The three tab fills read the game's offline flag (static bool +0x700 of
//    丙一业三丅万丂丙丞) and, when it is set, call their reset method and return:
//      PlayerProfileGeneralView.丝万不丘下丄丄三丟(PlayerData,string) 0x4128674 (check 0x41289CC)
//      PlayerProfileStatsView.丝万不丘下丄丄三丟(PlayerData)          0x412DE30 (check 0x412E000)
//      PlayerProfileLeagueView.丝万不丘下丄丄三丟(PlayerData,string)  0x412CF78 (check 0x412D004)
//    The PlayerData they receive is complete: the own builder
//    丌专不丈丆万丙丗丒.专丘丕丞与丗丆丆下 0x25063A0 fills level, rating, stats,
//    collection counts and accessories from the game's own local storage.
// 2. The pending caption (+0xD8) is hidden only by the reveal node
//    PlayerProfileViewController.丘丙丝丟丑丏丂上丄 0x413204C. OnEnable subscribes
//    it to the PlayerData cache's update event (0x412F830..0x412F85C), which
//    only a server reply raises. The node itself already handles the own id:
//    it rebuilds the own PlayerData locally and refills every tab.
//
// What this module does
// ---------------------
//   * runs each of the three tab fills with the offline flag held off for the
//     duration of the call and restores it exactly (same technique as v8.6's
//     offline_nickname_2313.h); nothing else ever sees a changed flag;
//   * after the stock profile open (PlayerProfileViewController.丐丆丙专一丒丗上且
//     0x412F2A4), when the game is offline and the profile opened is the
//     player's OWN id, calls the stock reveal node once. Profiles of other
//     players are left to stock behaviour: their data only ever came from the
//     retired server, and no reply is invented for them.
// Every method pointer must equal base + its verified RVA, otherwise that
// method is left alone (fail closed).
//
// These methods were previously owned by passive trace hooks in
// battle_flow_trace_2313.h (one inline hook per method); the trace now leaves
// them to this module, and the same enter/exit evidence is logged here.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <string>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace profile_offline_2313 {
namespace detail {

constexpr const char* kFlagClass = "丙一业三丅万丂丙丞";
constexpr const char* kFlagField = "丛丝丕且且丘丞丌丕";  // private static bool, +0x700

constexpr const char* kController = "PlayerProfileViewController";
constexpr const char* kOpen = "丐丆丙专一丒丗上且";    // (string id, PlayerData, int, enum, callback)
constexpr const char* kReveal = "丘丙丝丟丑丏丂上丄";  // private void, 0 args
constexpr uintptr_t kOpenRva = 0x412F2A4u;
constexpr uintptr_t kRevealRva = 0x413204Cu;

constexpr const char* kOwnIdClass = "下丞丆丛丌丛丘丘丂";
constexpr const char* kOwnIdGetter = "丕丌丂丗丆一三下丁";  // static string, 0 args
constexpr uintptr_t kOwnIdRva = 0x4394994u;

constexpr const char* kFill = "丝万不丘下丄丄三丟";

struct FillTarget {
    const char* klass;
    int args;
    uintptr_t rva;
};
constexpr FillTarget kFills[] = {
    {"PlayerProfileGeneralView", 2, 0x4128674u},
    {"PlayerProfileStatsView", 1, 0x412DE30u},
    {"PlayerProfileLeagueView", 2, 0x412CF78u},
};
constexpr int kFillCount = 3;
constexpr size_t kIdChars = 32u;
constexpr int kLogLimit = 6;

using Fill1Fn = void (*)(void* self, void* data, void* method);
using Fill2Fn = void (*)(void* self, void* data, void* text, void* method);
using OpenFn = void (*)(void* self, void* id, void* data, int32_t number,
                        int32_t source, void* callback, void* method);
using RevealFn = void (*)(void* self, void* method);
using OwnIdFn = void* (*)(void* method);

inline void* g_flag_field = nullptr;
inline void* g_fill_orig[kFillCount] = {nullptr, nullptr, nullptr};
inline OpenFn g_open_orig = nullptr;
inline RevealFn g_reveal = nullptr;
inline void* g_reveal_info = nullptr;
inline OwnIdFn g_own_id = nullptr;
inline void* g_own_id_info = nullptr;
inline int g_fill_logs = 0;
inline int g_reveal_logs = 0;

inline bool offline() {
    bool value = false;
    if (g_flag_field != nullptr && il2cpp::field_static_get_value != nullptr) {
        il2cpp::field_static_get_value(g_flag_field, &value);
    }
    return value;
}

inline void set_flag(bool value) {
    if (g_flag_field != nullptr && il2cpp::field_static_set_value != nullptr) {
        il2cpp::field_static_set_value(g_flag_field, &value);
    }
}

// Holds the offline flag off for exactly one stock call. The flag is restored
// to the value it had, so a nested call (reveal -> fill -> tab fill) is safe.
struct OnlineScope {
    bool was_offline;
    OnlineScope() : was_offline(offline()) {
        if (was_offline) set_flag(false);
    }
    ~OnlineScope() {
        if (was_offline) set_flag(true);
    }
    OnlineScope(const OnlineScope&) = delete;
    OnlineScope& operator=(const OnlineScope&) = delete;
};

inline void note_fill(int index, bool was_offline, void* data) {
    if (!was_offline || g_fill_logs >= kLogLimit) return;
    ++g_fill_logs;
    LOGI("23.1.3-profile: %s filled with the offline flag held off"
         " (playerData=%s)",
         kFills[index].klass, data != nullptr ? "present" : "NULL");
}

inline void fill_general(void* self, void* data, void* text, void* method) {
    OnlineScope scope;
    auto original = reinterpret_cast<Fill2Fn>(g_fill_orig[0]);
    if (original != nullptr) original(self, data, text, method);
    note_fill(0, scope.was_offline, data);
}

inline void fill_stats(void* self, void* data, void* method) {
    OnlineScope scope;
    auto original = reinterpret_cast<Fill1Fn>(g_fill_orig[1]);
    if (original != nullptr) original(self, data, method);
    note_fill(1, scope.was_offline, data);
}

inline void fill_league(void* self, void* data, void* text, void* method) {
    OnlineScope scope;
    auto original = reinterpret_cast<Fill2Fn>(g_fill_orig[2]);
    if (original != nullptr) original(self, data, text, method);
    note_fill(2, scope.was_offline, data);
}

inline std::string own_id() {
    if (g_own_id == nullptr) return std::string();
    return il2cpp::to_utf8(g_own_id(g_own_id_info), kIdChars);
}

inline void open_hook(void* self, void* id, void* data, int32_t number,
                      int32_t source, void* callback, void* method) {
    const std::string target = il2cpp::to_utf8(id, kIdChars);
    LOGI("23.1.3-profile: -> open '%s' playerData=%s source=%" PRId32,
         target.c_str(), data != nullptr ? "present" : "NULL", source);
    if (g_open_orig != nullptr) {
        g_open_orig(self, id, data, number, source, callback, method);
    }
    if (self == nullptr || g_reveal == nullptr || !offline()) return;
    const std::string mine = own_id();
    if (target.empty() || mine.empty() || target != mine) {
        if (g_reveal_logs < kLogLimit) {
            ++g_reveal_logs;
            LOGI("23.1.3-profile: opened profile '%s' is not the own id; its"
                 " data only ever came from the retired server, stock"
                 " behaviour kept", target.c_str());
        }
        return;
    }
    g_reveal(self, g_reveal_info);
    if (g_reveal_logs < kLogLimit) {
        ++g_reveal_logs;
        LOGI("23.1.3-profile: own profile %s revealed from local data (pending"
             " caption hidden, tabs refilled)", target.c_str());
    }
}

inline void* verified_pointer(const char* klass, const char* name, int args,
                              uintptr_t base, uintptr_t rva, void** info_out) {
    void* info = il2cpp::find_method_info("", klass, name, args);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(base + rva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-profile: %s::%s resolved to %p, expected %p; skipped",
             klass, name, ptr, expected);
        return nullptr;
    }
    if (info_out != nullptr) *info_out = info;
    return ptr;
}

inline bool install(uintptr_t base) {
    if (base == 0u) return false;
    void* flag_class = il2cpp::find_class("", kFlagClass);
    g_flag_field = flag_class != nullptr && il2cpp::class_get_field_from_name != nullptr
                       ? il2cpp::class_get_field_from_name(flag_class, kFlagField)
                       : nullptr;
    if (g_flag_field == nullptr || il2cpp::field_static_get_value == nullptr ||
        il2cpp::field_static_set_value == nullptr) {
        LOGE("23.1.3-profile: offline flag %s.%s not found; nothing patched",
             kFlagClass, kFlagField);
        return false;
    }

    void* const fill_hooks[kFillCount] = {
        reinterpret_cast<void*>(&fill_general),
        reinterpret_cast<void*>(&fill_stats),
        reinterpret_cast<void*>(&fill_league),
    };
    int fills = 0;
    for (int i = 0; i < kFillCount; ++i) {
        if (verified_pointer(kFills[i].klass, kFill, kFills[i].args, base,
                             kFills[i].rva, nullptr) == nullptr) {
            continue;
        }
        if (hook::install({"", kFills[i].klass, kFill, kFills[i].args},
                          fill_hooks[i], &g_fill_orig[i], true)) {
            ++fills;
        }
    }

    bool reveal = false;
    g_reveal = reinterpret_cast<RevealFn>(verified_pointer(
        kController, kReveal, 0, base, kRevealRva, &g_reveal_info));
    g_own_id = reinterpret_cast<OwnIdFn>(verified_pointer(
        kOwnIdClass, kOwnIdGetter, 0, base, kOwnIdRva, &g_own_id_info));
    if (g_reveal != nullptr && g_own_id != nullptr &&
        verified_pointer(kController, kOpen, 5, base, kOpenRva, nullptr) != nullptr) {
        reveal = hook::install({"", kController, kOpen, 5},
                               reinterpret_cast<void*>(&open_hook),
                               reinterpret_cast<void**>(&g_open_orig), true);
    }

    LOGI("23.1.3-profile: armed (%d/%d tab fills run with the offline flag held"
         " off; own-profile reveal %s)",
         fills, kFillCount, reveal ? "OK" : "FAILED");
    return fills == kFillCount && reveal;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace profile_offline_2313
