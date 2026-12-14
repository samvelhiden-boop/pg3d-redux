#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) offline armory sections (Redux v7.6)
//
// Why Royale and Craft are grey
// -----------------------------
// When the armory opens, ShopNGUIController (static method at RVA 0x38EA7D8)
// walks the supercategory buttons of CategoryButtonsController and sets
//
//   BtnCategory.set_isEnable(OfflineModController.丌业丅东世丂丂丆丘(btnName))
//
// (call site 0x38ED7E0 -> 0x38ED818). That predicate (RVA 0x4C1FFE0) checks a
// static List<string> of sections the game hides in offline mode: a listed
// name returns !offlineFlag, every other name returns true. Redux runs the
// game in its offline mode, so the listed sections (Royale, Craft) stay
// disabled even though their content ships in the build. Proven on device by
// the v7.5 probes: every ExpOpenSystem feature id and all nine armory section
// checks answered open, and tapping the grey buttons queried nothing.
//
// What this module does
// ---------------------
// Hooks that one predicate and answers true. The offline flag itself, the
// game-mode gate next to it (0x4C200D8) and every other offline behaviour are
// left alone. The resolved method pointer must equal base + the verified RVA,
// otherwise nothing is patched.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <string>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace offline_sections_2313 {
namespace detail {

constexpr const char* kNs = "";
constexpr const char* kClass = "OfflineModController";
constexpr const char* kMethod = "丌业丅东世丂丂丆丘";  // static bool (string btnName)
constexpr uintptr_t kRva = 0x4C1FFE0u;
constexpr int kMaxLogged = 16;

using SectionGateFn = bool (*)(void* btn_name, void* method);
inline SectionGateFn g_orig = nullptr;
inline bool g_installed = false;
inline int g_logged = 0;

inline bool section_gate_hook(void* btn_name, void* method) {
    const bool stock = g_orig != nullptr ? g_orig(btn_name, method) : true;
    if (!stock && g_logged < kMaxLogged) {
        ++g_logged;
        LOGI("23.1.3-offline-sections: '%s' is hidden in offline mode by the"
             " stock rule; enabled",
             il2cpp::to_utf8(btn_name, 48u).c_str());
    }
    return true;
}

inline bool install(uintptr_t il2cpp_base) {
    if (g_installed) return true;
    if (il2cpp_base == 0u) return false;
    void* info = il2cpp::find_method_info(kNs, kClass, kMethod, 1);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-offline-sections: %s::%s/1 resolved to %p, expected %p;"
             " nothing patched",
             kClass, kMethod, ptr, expected);
        return false;
    }
    if (!hook::install({kNs, kClass, kMethod, 1},
                       reinterpret_cast<void*>(&section_gate_hook),
                       reinterpret_cast<void**>(&g_orig), true)) {
        LOGE("23.1.3-offline-sections: the section gate could not be hooked");
        return false;
    }
    g_installed = true;
    LOGI("23.1.3-offline-sections: armed: armory sections hidden by offline"
         " mode (Royale, Craft) report enabled; offline flag and game modes"
         " untouched");
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace offline_sections_2313
