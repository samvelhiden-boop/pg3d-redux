#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) own player id for the profile screens (Redux v8.7)
//
// Why the profile is empty
// ------------------------
// PlayerProfileViewController (0x413204C) loads the profile it shows from its
// target id. With no id it returns at once, leaving the empty ID field, the
// "-" stats and the endless "Receiving data..." spinner. When the id equals the
// player's own id -- 下丞丆丛丌丛丘丘丂::丕丌丂丗丆一三下丁() at RVA 0x4394994 -- the
// game builds the own PlayerData locally (丌专不丈丆万丙丗丒 0x25063A0: level,
// nickname, clan, stats, pets, equipment). That getter reads the id from a
// storage path the server login used to fill, so offline it is empty.
//
// What this module does
// ---------------------
// Hooks that getter. The stock value wins whenever it is non-empty; only an
// empty answer is replaced by Redux's local account id (backend_emu_store), the
// same id the emulated backend already serves. The resolved pointer must equal
// base + the verified RVA, otherwise nothing is patched.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <string>

#include "backend_emu_store.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace own_player_id_2313 {
namespace detail {

constexpr const char* kNs = "";
constexpr const char* kClass = "下丞丆丛丌丛丘丘丂";
constexpr const char* kMethod = "丕丌丂丗丆一三下丁";  // static string, 0 args
constexpr uintptr_t kRva = 0x4394994u;

using GetIdFn = void* (*)(void* method);
inline GetIdFn g_orig = nullptr;
inline int g_logged = 0;

// A fresh managed string per call: a string cached in native memory is not a
// GC root and could be collected, so nothing managed is kept across calls.
inline void* get_id_hook(void* method) {
    void* stock = g_orig != nullptr ? g_orig(method) : nullptr;
    if (stock != nullptr && !il2cpp::to_utf8(stock, 32u).empty()) return stock;

    const char* local = backend_emu_store::player_id();
    if (local == nullptr || local[0] == '\0' || il2cpp::string_new == nullptr) {
        return stock;
    }
    if (g_logged < 2) {
        ++g_logged;
        LOGI("23.1.3-profile-id: own player id was empty; answering the local"
             " account id %s",
             local);
    }
    void* answer = il2cpp::string_new(local);
    return answer != nullptr ? answer : stock;
}

inline bool install(uintptr_t il2cpp_base) {
    if (il2cpp_base == 0u) return false;
    void* info = il2cpp::find_method_info(kNs, kClass, kMethod, 0);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-profile-id: %s::%s resolved to %p, expected %p; nothing"
             " patched",
             kClass, kMethod, ptr, expected);
        return false;
    }
    if (!hook::install({kNs, kClass, kMethod, 0},
                       reinterpret_cast<void*>(&get_id_hook),
                       reinterpret_cast<void**>(&g_orig), true)) {
        LOGE("23.1.3-profile-id: the own-id getter could not be hooked");
        return false;
    }
    LOGI("23.1.3-profile-id: armed (an empty own player id is answered with the"
         " local account id, so the own profile is built locally)");
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace own_player_id_2313
