#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) campaign diagnostics (Redux v9.0, read-only)
//
// Reported campaign problems: the first level button (0_Farm) is grayed out,
// a finished level shows the Survival results instead of the campaign win
// screen, and the next level hangs on CampaignLoading. Static analysis could
// not pin the deciding code (the NGUI setters are reached through virtual
// slots, and battle_ui's own log hit its cap before 0_Farm was disabled), so
// this module records it at runtime:
//
//   * every scene load (SceneManager.LoadSceneAsyncNameIndexInternal, the
//     funnel behind all string LoadScene/LoadSceneAsync overloads) with the
//     scene name and the managed call stack;
//   * every disable / gray-out of a campaign level button ("<digit>_<name>"),
//     called from battle_ui's existing UIButton hooks, with the call stack.
//
// Nothing is changed: originals always run with the original arguments.
// The call stack is walked through the frame-pointer chain (IL2CPP code on
// arm64 keeps x29 frames) with bounds checks, and only libil2cpp RVAs are
// printed.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <string>

#include <pthread.h>
#include <shadowhook.h>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace campaign_diag_2313 {
namespace detail {

constexpr uintptr_t kSceneLoadRva = 0x47A820Cu;
constexpr uintptr_t kIl2cppSpan = 0x6000000u;
constexpr int kMaxSceneLogs = 60;
constexpr int kMaxButtonLogs = 12;
constexpr int kMaxFrames = 8;

using SceneLoadFn = void* (*)(void* name, int32_t index, uint64_t params,
                              bool must_complete, void* method);

inline SceneLoadFn g_orig_scene = nullptr;
inline uintptr_t g_base = 0u;
inline int g_scene_logs = 0;
inline int g_button_logs = 0;

// Frame-pointer walk from the caller's frame. Returns "0x.. 0x.." of the
// libil2cpp return addresses (RVAs).
__attribute__((noinline)) inline std::string stack_rvas() {
    std::string out;
    if (g_base == 0u) return out;
    auto* fp = static_cast<uintptr_t*>(__builtin_frame_address(0));
    const uintptr_t start = reinterpret_cast<uintptr_t>(fp);
    int printed = 0;
    for (int depth = 0; depth < 24 && printed < kMaxFrames && fp != nullptr; ++depth) {
        const uintptr_t cur = reinterpret_cast<uintptr_t>(fp);
        if ((cur & 0xFu) != 0u || cur < start || cur - start > 0x80000u) break;
        const uintptr_t next = fp[0];
        const uintptr_t lr = fp[1] & 0x0000FFFFFFFFFFFFull;
        if (lr >= g_base && lr < g_base + kIl2cppSpan) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), " 0x%" PRIxPTR, lr - g_base);
            out += buf;
            ++printed;
        }
        if (next <= cur) break;
        fp = reinterpret_cast<uintptr_t*>(next);
    }
    return out;
}

inline void* g_mode_field = nullptr;      // GameConnect static +0x48 (game mode)
inline void* g_box_field = nullptr;       // 丁丏世万万三七丑丑 static +0x0
inline void* g_level_field = nullptr;     // 丁丏世万万三七丑丑 static +0x8

inline void resolve_state_fields() {
    if (il2cpp::class_get_field_from_name == nullptr) return;
    if (void* gc = il2cpp::find_class("", "GameConnect")) {
        g_mode_field = il2cpp::class_get_field_from_name(gc, "万丘丌丝一不丒万一");
    }
    if (void* cl = il2cpp::find_class("", "丁丏世万万三七丑丑")) {
        g_box_field = il2cpp::class_get_field_from_name(cl, "丑一专丑且且丝丌丗");
        g_level_field = il2cpp::class_get_field_from_name(cl, "丂丄丟世专丄丂丆丂");
    }
}

inline std::string static_string(void* field) {
    if (field == nullptr || il2cpp::field_static_get_value == nullptr) return "?";
    void* s = nullptr;
    il2cpp::field_static_get_value(field, &s);
    return s != nullptr ? il2cpp::to_utf8(s, 64u) : "<null>";
}

// "mode=11 box='..' level='..'" (Campaign = 11, Arena = 12, SpeedRun = 13).
inline std::string game_state() {
    int32_t mode = -1;
    if (g_mode_field != nullptr && il2cpp::field_static_get_value != nullptr) {
        il2cpp::field_static_get_value(g_mode_field, &mode);
    }
    char buf[48];
    std::snprintf(buf, sizeof(buf), "mode=%d", mode);
    return std::string(buf) + " box='" + static_string(g_box_field) + "' level='" +
           static_string(g_level_field) + "'";
}

inline void* scene_load_hook(void* name, int32_t index, uint64_t params,
                             bool must_complete, void* method) {
    if (g_scene_logs < kMaxSceneLogs) {
        ++g_scene_logs;
        const std::string scene = name != nullptr ? il2cpp::to_utf8(name, 64u) : "";
        LOGI("23.1.3-campaign-diag: LoadScene '%s' load-mode=%u %s stack:%s",
             scene.c_str(), static_cast<unsigned>(params & 0xFFFFFFFFu),
             game_state().c_str(), stack_rvas().c_str());
    }
    return g_orig_scene != nullptr
               ? g_orig_scene(name, index, params, must_complete, method)
               : nullptr;
}

// --- v9.2: LevelCompleteScript.Start (Rilisoft, RVA 0x41CA7D8) ---------------
constexpr uintptr_t kLcsStartRva = 0x41CA7D8u;
using StartFn = void (*)(void* self, void* method);
inline StartFn g_orig_lcs_start = nullptr;
inline void* g_boxes_field = nullptr;  // 丛与丆一丈丝且丟且 static +0x0 (List of boxes)

inline std::string obj_string(void* obj, uint32_t off) {
    if (obj == nullptr) return "<obj null>";
    void* s = *reinterpret_cast<void**>(static_cast<char*>(obj) + off);
    return s != nullptr ? il2cpp::to_utf8(s, 48u) : "<null>";
}

// List<T>: items array at +0x10, size at +0x18; array data at +0x20.
inline int list_size(void* list) {
    return list != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(list) + 0x18) : -1;
}
inline void* list_item(void* list, int i) {
    void* arr = *reinterpret_cast<void**>(static_cast<char*>(list) + 0x10);
    if (arr == nullptr) return nullptr;
    const int64_t len = *reinterpret_cast<int64_t*>(static_cast<char*>(arr) + 0x18);
    if (i < 0 || i >= len) return nullptr;
    return reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20)[i];
}

inline void dump_boxes() {
    if (g_boxes_field == nullptr || il2cpp::field_static_get_value == nullptr) {
        LOGI("23.1.3-campaign-diag: boxes field not resolved");
        return;
    }
    void* boxes = nullptr;
    il2cpp::field_static_get_value(g_boxes_field, &boxes);
    const int n = list_size(boxes);
    LOGI("23.1.3-campaign-diag: boxes list=%p count=%d", boxes, n);
    for (int i = 0; i < n && i < 8; ++i) {
        void* box = list_item(boxes, i);
        if (box == nullptr) continue;
        void* levels = *reinterpret_cast<void**>(static_cast<char*>(box) + 0x10);
        const int ln = list_size(levels);
        std::string line;
        for (int k = 0; k < ln && k < 12; ++k) {
            void* lv = list_item(levels, k);
            line += " [" + obj_string(lv, 0x10) + "|" + obj_string(lv, 0x28) + "]";
        }
        LOGI("23.1.3-campaign-diag: box #%d name='%s' levels=%d:%s", i,
             obj_string(box, 0x18).c_str(), ln, line.c_str());
    }
}

// --- v9.3: managed exception raise (il2cpp::vm::Exception::Raise) -----------
// 0x12CD8A8 Raise(Il2CppException*, MethodInfo* lastManagedFrame) and
// 0x12CD8D0 Raise(Il2CppException*) both wrap the managed exception in a C++
// exception and throw. While LevelCompleteScript.Start runs, every raise is
// logged with its type, message and the managed call stack. The original is
// reached through a guaranteed tail call, so this frame is gone before the
// throw unwinds.
constexpr uintptr_t kRaiseRva = 0x12CD8A8u;
constexpr uintptr_t kRaise2Rva = 0x12CD8D0u;
constexpr uint32_t kRaisePrologue = 0xA9BF7BF3u;  // stp x19, x30, [sp, #-0x10]!
using RaiseFn = void (*)(void* ex, void* method);
inline RaiseFn g_orig_raise = nullptr;
inline RaiseFn g_orig_raise2 = nullptr;
inline volatile bool g_in_lcs_start = false;
inline int g_raise_logs = 0;
constexpr int kMaxRaiseLogs = 40;

// Raw stack scan: IL2CPP's throw helpers build frame records with fp=0, so
// the frame chain stops there. Instead read the thread stack upward from here
// (bounded by pthread stack limits) and keep words that point into libil2cpp
// right after a BL/BLR instruction, i.e. plausible return addresses.
__attribute__((noinline)) inline std::string scan_stack_rvas(int max_hits) {
    std::string out;
    if (g_base == 0u) return out;
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return out;
    void* stack_lo = nullptr;
    size_t stack_size = 0;
    pthread_attr_getstack(&attr, &stack_lo, &stack_size);
    pthread_attr_destroy(&attr);
    const uintptr_t hi = reinterpret_cast<uintptr_t>(stack_lo) + stack_size;
    auto* p = static_cast<uintptr_t*>(__builtin_frame_address(0));
    int hits = 0;
    for (int i = 0; i < 4096 && hits < max_hits; ++i, ++p) {
        if (reinterpret_cast<uintptr_t>(p + 1) > hi) break;
        const uintptr_t v = *p & 0x0000FFFFFFFFFFFFull;
        if (v < g_base + 0x1000u || v >= g_base + kIl2cppSpan || (v & 3u) != 0u) continue;
        const uint32_t prev = *reinterpret_cast<const uint32_t*>(v - 4u);
        const bool is_bl = (prev & 0xFC000000u) == 0x94000000u;
        const bool is_blr = (prev & 0xFFFFFC1Fu) == 0xD63F0000u;
        if (!is_bl && !is_blr) continue;
        char buf[24];
        std::snprintf(buf, sizeof(buf), " 0x%" PRIxPTR, v - g_base);
        out += buf;
        ++hits;
    }
    return out;
}

inline void log_raise(void* ex, const char* which) {
    if (!g_in_lcs_start || g_raise_logs >= kMaxRaiseLogs || ex == nullptr) return;
    ++g_raise_logs;
    void* klass = *reinterpret_cast<void**>(ex);
    const char* name = klass != nullptr ? *reinterpret_cast<const char**>(
                                              static_cast<char*>(klass) + 0x10)
                                        : nullptr;
    void* msg = *reinterpret_cast<void**>(static_cast<char*>(ex) + 0x18);
    LOGI("23.1.3-campaign-diag: %s %s msg='%s' stack:%s", which,
         name != nullptr ? name : "?",
         msg != nullptr ? il2cpp::to_utf8(msg, 120u).c_str() : "",
         stack_rvas().c_str());
    LOGI("23.1.3-campaign-diag: %s raw stack:%s", which, scan_stack_rvas(24).c_str());
}

__attribute__((noinline)) inline void raise_hook(void* ex, void* method) {
    log_raise(ex, "EXCEPTION");
    [[clang::musttail]] return g_orig_raise(ex, method);
}
__attribute__((noinline)) inline void raise2_hook(void* ex, void* method) {
    log_raise(ex, "EXCEPTION(raw)");
    [[clang::musttail]] return g_orig_raise2(ex, method);
}

inline void install_raise(uintptr_t il2cpp_base) {
    struct T {
        uintptr_t rva;
        void* hook;
        RaiseFn* orig;
    } targets[] = {{kRaiseRva, reinterpret_cast<void*>(&raise_hook), &g_orig_raise},
                   {kRaise2Rva, reinterpret_cast<void*>(&raise2_hook), &g_orig_raise2}};
    for (const T& t : targets) {
        void* addr = reinterpret_cast<void*>(il2cpp_base + t.rva);
        const uint32_t word = *reinterpret_cast<const uint32_t*>(addr);
        if (word != kRaisePrologue) {
            LOGE("23.1.3-campaign-diag: raise +0x%x word 0x%08x unexpected; not hooked",
                 static_cast<unsigned>(t.rva), word);
            continue;
        }
        void* stub = shadowhook_hook_func_addr(addr, t.hook,
                                               reinterpret_cast<void**>(t.orig));
        LOGI("23.1.3-campaign-diag: raise +0x%x hook %s",
             static_cast<unsigned>(t.rva), stub != nullptr ? "on" : "failed");
    }
}

inline void lcs_start_hook(void* self, void* method) {
    LOGI("23.1.3-campaign-diag: LevelComplete.Start enter %s", game_state().c_str());
    dump_boxes();
    g_in_lcs_start = true;
    if (g_orig_lcs_start != nullptr) g_orig_lcs_start(self, method);
    g_in_lcs_start = false;
    if (self != nullptr) {
        auto* p = static_cast<char*>(self);
        LOGI("23.1.3-campaign-diag: LevelComplete.Start exit next='%s' f38=%d f39=%d"
             " boxDone=%d %s",
             obj_string(self, 0x40).c_str(), p[0x38], p[0x39], p[0x3a],
             game_state().c_str());
    }
}

inline void install_lcs_start(uintptr_t il2cpp_base) {
    if (void* bc = il2cpp::find_class("", "丛与丆一丈丝且丟且")) {
        g_boxes_field = il2cpp::class_get_field_from_name(bc, "七且下且丗三丙丒丒");
    }
    void* info = il2cpp::find_method_info("Rilisoft", "LevelCompleteScript", "Start", 0);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kLcsStartRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-campaign-diag: LevelCompleteScript.Start resolved to %p, expected"
             " %p; not hooked",
             ptr, expected);
        return;
    }
    if (!hook::install({"Rilisoft", "LevelCompleteScript", "Start", 0},
                       reinterpret_cast<void*>(&lcs_start_hook),
                       reinterpret_cast<void**>(&g_orig_lcs_start), true)) {
        LOGE("23.1.3-campaign-diag: LevelCompleteScript.Start could not be hooked");
    }
}

inline bool install(uintptr_t il2cpp_base) {
    if (il2cpp_base == 0u) return false;
    g_base = il2cpp_base;
    resolve_state_fields();
    LOGI("23.1.3-campaign-diag: state fields mode=%p box=%p level=%p", g_mode_field,
         g_box_field, g_level_field);
    install_lcs_start(il2cpp_base);
    install_raise(il2cpp_base);
    const char* ns = "UnityEngine.SceneManagement";
    const char* cls = "SceneManager";
    const char* m = "LoadSceneAsyncNameIndexInternal";
    void* info = il2cpp::find_method_info(ns, cls, m, 4);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    void* expected = reinterpret_cast<void*>(il2cpp_base + kSceneLoadRva);
    if (ptr == nullptr || ptr != expected) {
        LOGE("23.1.3-campaign-diag: %s.%s resolved to %p, expected %p; scene log"
             " off (button log stays on)",
             cls, m, ptr, expected);
        return true;
    }
    if (!hook::install({ns, cls, m, 4}, reinterpret_cast<void*>(&scene_load_hook),
                       reinterpret_cast<void**>(&g_orig_scene), true)) {
        LOGE("23.1.3-campaign-diag: scene load could not be hooked");
    }
    LOGI("23.1.3-campaign-diag: armed (scene loads and level-button disables"
         " are logged with call stacks)");
    return true;
}

}  // namespace detail

// Campaign level buttons are named "<index>_<map>", e.g. "0_Farm".
inline bool is_level_button(const std::string& name) {
    std::size_t i = 0;
    while (i < name.size() && i < 3 && name[i] >= '0' && name[i] <= '9') ++i;
    return i > 0 && i + 1 < name.size() && name[i] == '_';
}

// Called from battle_ui's UIButton hooks for disables / gray-outs.
__attribute__((noinline)) inline void log_button(const std::string& name,
                                                 const char* what) {
    if (detail::g_base == 0u || detail::g_button_logs >= detail::kMaxButtonLogs ||
        !is_level_button(name)) {
        return;
    }
    ++detail::g_button_logs;
    LOGI("23.1.3-campaign-diag: %s on '%s' stack:%s", what, name.c_str(),
         detail::stack_rvas().c_str());
}

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace campaign_diag_2313
