#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) Boosters remote config served locally (Redux v9.5)
//
// Why
// ---
// Redux's local backend answers every remote-config request with "{}", so the
// game starts with no Boosters config ("[Boosters] ---- _config == null" at
// startup). The Boosters manager survives that, but its game-modes getter
// (不丛丕丌业丕丗丕丂.丂丝丒丄丛三丗丑丙, RVA 0x366C0AC) then returns null, and the
// developers' code uses that list unchecked:
//
//   * LevelCompleteScript.Start -> PGCompany.Analytics level-end event
//     (0x28C7750, null use at 0x28C7A48). The NullReferenceException cuts
//     Start() short, so the campaign never records the next level, never
//     shows the win screen with stars and never saves progress; "Next" then
//     hangs on CampaignLoading with an empty level name. Verified on device
//     (Redux v9.4 diagnostics).
//   * NetworkStartTableNGUIController (end-of-match table) and
//     GameModeController.LocalEndMode read the same list.
//
// What this module does
// ---------------------
// Hooks the config text accessor ConfigSystem.GetText(ConfigId)
// (东下丘上丗丞丅丆丌.丒不丏一丂丈丙东丟, RVA 0x24981B0). For ConfigId.Boosters (167)
// only, and only when the stock answer is empty, it returns the Boosters
// document below. Every other id, and a non-empty stock answer, pass through
// untouched. The resolved method pointer must equal base + the verified RVA,
// otherwise nothing is hooked.
//
// The document is the reconstructed Boosters config from the upstream
// OPEN-PIXEL-GUN-3D-BACKEND project (content/sio-configs/Boosters.json,
// branch 23.1.3, GPL-3.0-or-later, same author family as this project). Per
// its docs/POST_MATCH_BOOSTERS_23_1_3.md: "bs" and "gm" must be non-null
// arrays; the four boosters are +25/+50/+100/+200 % XP (bp key 3 =
// FactorExp); the 1800 s lifetime and the game-mode list are reconstructions,
// not recovered originals.
// -----------------------------------------------------------------------------

#include <cstdint>
#include <string>

#include "elf_sym.h"
#include "exception_trace_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace boosters_config_2313 {
namespace detail {

// v10.8: ConfigSystem lives in namespace PGCompany (the "PGCompany." prefix of
// its TypeInfo in the code). v9.5-v10.7 looked it up in the global namespace,
// so every build logged "resolved to 0x0 ... nothing patched" and this hook
// never ran.
constexpr const char* kNs = "PGCompany";
constexpr const char* kClass = "东下丘上丗丞丅丆丌";  // ConfigSystem
constexpr const char* kMethod = "丒不丏一丂丈丙东丟";  // string GetText(ConfigId)
constexpr uintptr_t kRva = 0x24981B0u;
constexpr int32_t kConfigBoosters = 167;  // PGCompany.ConfigId.Boosters

constexpr const char* kBoostersJson =
    R"({"configId":"Boosters","e":false,"l":1,"s":1,)"
    R"("sd":"2026-01-01T00:00:00","ed":"2027-01-01T00:00:00","bs":[)"
    R"({"id":"booster1","lt":1800,"t":"offericons/booster/icon_booster1",)"
    R"("st":"offericons/booster/icon_booster1_n","mi":"offerminiicons/icon_booster1_mini","bp":{"3":25}},)"
    R"({"id":"booster2","lt":1800,"t":"offericons/booster/icon_booster2",)"
    R"("st":"offericons/booster/icon_booster2_n","mi":"offerminiicons/icon_booster2_mini","bp":{"3":50}},)"
    R"({"id":"booster3","lt":1800,"t":"offericons/booster/icon_booster3",)"
    R"("st":"offericons/booster/icon_booster3_n","mi":"offerminiicons/icon_booster3_mini","bp":{"3":100}},)"
    R"({"id":"booster4","lt":1800,"t":"offericons/booster/icon_booster4",)"
    R"("st":"offericons/booster/icon_booster4_n","mi":"offerminiicons/icon_booster4_mini","bp":{"3":200}}],)"
    R"("gm":[0,2,3,4,5,8,19,28],"ms":{},"bes":{"e":false}})";

using GetTextFn = void* (*)(void* self, int32_t config_id, void* method);
inline GetTextFn g_orig = nullptr;
inline int g_logged = 0;
// v10.8: whether an empty Boosters config is answered with kBoostersJson. The
// hook itself now also serves other modules (see g_config_provider), and the
// Boosters answer never ran on a device before (namespace bug above), so it is
// switched separately from main.cpp.
inline bool g_serve_boosters = false;

}  // namespace detail

// Other modules' answers for configs the local backend leaves empty (Redux
// v10.8: the Gallery's Collections config, id 49). Called with the stock
// GetText answer; returns a replacement managed string, or nullptr to keep the
// stock answer. Set before the game first asks; nullptr means no provider.
inline void* (*g_config_provider)(int32_t config_id, void* stock_text) = nullptr;

namespace detail {

// A fresh managed string per call: nothing managed is cached in native memory.
inline void* get_text_hook(void* self, int32_t config_id, void* method) {
    void* stock = g_orig != nullptr ? g_orig(self, config_id, method) : nullptr;
    if (g_config_provider != nullptr) {
        if (void* provided = g_config_provider(config_id, stock)) return provided;
    }
    if (config_id != kConfigBoosters || !g_serve_boosters) return stock;
    if (stock != nullptr && !il2cpp::to_utf8(stock, 8u).empty()) return stock;
    if (il2cpp::string_new == nullptr) return stock;
    void* answer = il2cpp::string_new(kBoostersJson);
    if (g_logged < 3) {
        ++g_logged;
        LOGI("23.1.3-boosters: ConfigSystem.GetText(Boosters) was empty; served the"
             " local Boosters config (%s)",
             answer != nullptr ? "ok" : "string alloc failed");
    }
    return answer != nullptr ? answer : stock;
}

// v11.22.12: the game-modes getter of the Boosters manager. With no config it
// returns null and its callers use the list unchecked: the end-of-match table
// lost its whole flow to that. An empty list means "boosters apply in no mode",
// so no reward changes. Callers only read it.
constexpr const char* kModesNs = "Boosters";
constexpr const char* kModesClass = "不丛丕丌业丕丗丕丂";
constexpr const char* kModesMethod = "丂丝丒丄丛三丗丑丙";
constexpr uintptr_t kModesRva = 0x366C0ACu;
using ModesFn = void* (*)(void* self, void* method);
inline ModesFn g_orig_modes = nullptr;
inline void* g_list_class = nullptr;
inline void* g_list_ctor = nullptr;
inline int g_modes_logged = 0;

inline void* modes_hook(void* self, void* method) {
    void* stock = g_orig_modes(self, method);
    if (stock != nullptr || exception_trace_2313::g_invoke == nullptr) return stock;
    void* list = il2cpp::object_new(g_list_class);
    if (list == nullptr) return stock;
    void* ex = nullptr;
    exception_trace_2313::g_invoke(g_list_ctor, list, nullptr, &ex);
    if (g_modes_logged < 3) {
        ++g_modes_logged;
        LOGI("23.1.3-boosters: no game modes; answered an empty list (%s)",
             ex == nullptr ? "ok" : "constructor threw");
    }
    return ex == nullptr ? list : stock;
}

inline void install_modes(uintptr_t base) {
    using ReturnTypeFn = const void* (*)(const void*);
    using ClassFromTypeFn = void* (*)(const void*);
    auto return_type = reinterpret_cast<ReturnTypeFn>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_method_get_return_type"));
    auto class_from_type = reinterpret_cast<ClassFromTypeFn>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_class_from_type"));
    void* info = il2cpp::find_method_info(kModesNs, kModesClass, kModesMethod, 0);
    if (info == nullptr || return_type == nullptr || class_from_type == nullptr ||
        il2cpp::object_new == nullptr ||
        il2cpp::method_pointer(info) != reinterpret_cast<void*>(base + kModesRva)) {
        LOGE("23.1.3-boosters: game-modes getter not found; left stock");
        return;
    }
    g_list_class = class_from_type(return_type(info));
    const char* name = g_list_class != nullptr ? il2cpp::class_get_name(g_list_class) : nullptr;
    g_list_ctor = g_list_class != nullptr
                      ? il2cpp::class_get_method_from_name(g_list_class, ".ctor", 0) : nullptr;
    if (name == nullptr || std::string(name) != "List`1" || g_list_ctor == nullptr) {
        LOGE("23.1.3-boosters: game modes are %s, not a list; left stock",
             name != nullptr ? name : "?");
        return;
    }
    const bool hooked = hook::install({kModesNs, kModesClass, kModesMethod, 0},
                                      reinterpret_cast<void*>(&modes_hook),
                                      reinterpret_cast<void**>(&g_orig_modes), false);
    LOGI("23.1.3-boosters: game-modes getter %s", hooked ? "hooked" : "not hooked");
}

inline bool install(uintptr_t il2cpp_base, bool serve_boosters) {
    if (il2cpp_base == 0u) return false;
    g_serve_boosters = serve_boosters;
    install_modes(il2cpp_base);
    void* info = il2cpp::find_method_info(kNs, kClass, kMethod, 1);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-boosters: ConfigSystem.GetText resolved to %p, expected %p;"
             " nothing patched",
             ptr, expected);
        return false;
    }
    if (!hook::install({kNs, kClass, kMethod, 1}, reinterpret_cast<void*>(&get_text_hook),
                       reinterpret_cast<void**>(&g_orig), true)) {
        LOGE("23.1.3-boosters: ConfigSystem.GetText could not be hooked");
        return false;
    }
    LOGI("23.1.3-boosters: armed (GetText hooked; empty Boosters config %s)",
         serve_boosters ? "answered locally" : "left stock");
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base, bool serve_boosters) {
    return detail::install(il2cpp_base, serve_boosters);
}

}  // namespace boosters_config_2313
