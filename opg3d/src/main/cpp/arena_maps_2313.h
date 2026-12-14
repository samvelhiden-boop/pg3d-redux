#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- Arena maps (Redux v11.50): Terrifying Resort in the Arena.
//
// Terrifying Resort (Key_1630) is the scene Paradise_Night; its bundle
// paradise_night_scene is already on the device. Coop Survival (TimeBattle) has it,
// the Arena does not.
//
// Where the Arena takes its map from (found in libil2cpp, 2026-12-09)
// -------------------------------------------------------------------
// A static constructor of a big settings class (RVA 0x2B724B8; class TypeInfo
// behind GOT 0x6788178) fills a static string[7] at static +0x308:
//   Arena_Underwater, Arena_Space, Arena_Castle, Arena_Swamp, Arena_Hockey,
//   Arena_Mine, Pizza
// and the Arena picks one at random (seen on the phone: Pizza came up, Arena2
// never). The ExpOpen config (ConfigId 116, modes.Arena) is only the menu's list
// and does not drive the pick.
//
// What this does
// --------------
// 1. Once that constructor has run (hooked, and checked at install in case it ran
//    already), the array is replaced by a copy with "Paradise_Night" appended,
//    written through il2cpp_field_static_set_value on the field at +0x308.
// 2. ExpOpen's modes.Arena gets "Paradise_Night":{"C":1} too, through
//    ConfigSystem.GetText(ConfigId, string) (0x24A0E10), so the lists agree.
// -----------------------------------------------------------------------------

#include <cstdint>
#include <cstring>
#include <string>

#include "elf_sym.h"
#include "shadowhook.h"
#include "il2cpp.h"
#include "log.h"

namespace arena_maps_2313 {
namespace detail {

constexpr const char* kMap = "Paradise_Night";
constexpr uintptr_t kCctorRva = 0x2B724B8u;    // settings class .cctor
constexpr uintptr_t kClassGotRva = 0x6788178u;  // GOT: -> TypeInfo slot -> Il2CppClass*
constexpr uint32_t kMapsOffset = 0x308u;        // static string[] of Arena maps
constexpr uintptr_t kGetText2Rva = 0x24A0E10u;  // ConfigSystem.GetText(ConfigId, string)

inline uintptr_t g_base = 0u;

// ------------------------------------------------------------- Arena map array
using ArrayNewFn = void* (*)(void* klass, uintptr_t length);
using FieldsFn = void* (*)(void* klass, void** iter);
using OffsetFn = size_t (*)(void* field);
using BarrierFn = void (*)(void* obj, void** target, void* value);
using HandleFn = uint32_t (*)(void* obj, bool pinned);
inline ArrayNewFn g_array_new = nullptr;
inline FieldsFn g_class_fields = nullptr;
inline OffsetFn g_field_offset = nullptr;
inline BarrierFn g_wbarrier = nullptr;
inline HandleFn g_gchandle_new = nullptr;
inline bool g_done = false;

inline void* settings_class() {
    auto** slot = *reinterpret_cast<void***>(g_base + kClassGotRva);
    void* klass = slot != nullptr ? *slot : nullptr;
    // Until the code that uses it first runs, the slot holds an encoded metadata
    // token (odd value), not the class.
    return (reinterpret_cast<uintptr_t>(klass) & 1u) == 0u ? klass : nullptr;
}

// Il2CppArray: max_length at +0x18, elements from +0x20.
inline uintptr_t array_length(void* a) { return *reinterpret_cast<uintptr_t*>(static_cast<char*>(a) + 0x18); }
inline void** array_items(void* a) { return reinterpret_cast<void**>(static_cast<char*>(a) + 0x20); }

inline void patch_maps(bool in_cctor) {
    if (g_done || g_base == 0u) return;
    void* klass = settings_class();
    if (klass == nullptr) return;
    // +0xE0: set by the runtime once the .cctor has finished (not yet inside it).
    if (!in_cctor && *reinterpret_cast<int32_t*>(static_cast<char*>(klass) + 0xE0) == 0) return;
    if (!g_array_new || !g_class_fields || !g_field_offset || !g_wbarrier || !g_gchandle_new ||
        !il2cpp::object_get_class || !il2cpp::string_new) {
        LOGE("23.1.3-arena-maps: il2cpp exports missing; Arena maps left stock");
        g_done = true;
        return;
    }
    void* field = nullptr;
    void* it = nullptr;
    while (void* f = g_class_fields(klass, &it)) {
        if (g_field_offset(f) == kMapsOffset) { field = f; break; }
    }
    char* statics = *reinterpret_cast<char**>(static_cast<char*>(klass) + 0xB8);
    void* old = statics != nullptr ? *reinterpret_cast<void**>(statics + kMapsOffset) : nullptr;
    if (field == nullptr || old == nullptr) {
        LOGE("23.1.3-arena-maps: map field %p / array %p not found; Arena maps left stock", field, old);
        g_done = true;
        return;
    }
    const uintptr_t n = array_length(old);
    std::string names;
    bool sane = n > 0 && n < 32;
    for (uintptr_t i = 0; sane && i < n; ++i) {
        void* s = array_items(old)[i];
        const std::string name = s != nullptr ? il2cpp::to_utf8(s, 64u) : "";
        if (name == kMap) { LOGI("23.1.3-arena-maps: Arena maps already have %s", kMap); g_done = true; return; }
        if (name.rfind("Arena", 0) != 0 && name != "Pizza") sane = false;  // not the list we know
        names += (i ? "," : "") + name;
    }
    if (!sane) {
        LOGE("23.1.3-arena-maps: +0x%x is not the Arena map list (%s); left stock", kMapsOffset, names.c_str());
        g_done = true;
        return;
    }
    void* string_class = il2cpp::object_get_class(array_items(old)[0]);
    void* grown = g_array_new(string_class, n + 1);
    void* extra = il2cpp::string_new(kMap);
    if (grown == nullptr || extra == nullptr) {
        LOGE("23.1.3-arena-maps: allocation failed; Arena maps left stock");
        g_done = true;
        return;
    }
    for (uintptr_t i = 0; i <= n; ++i) {
        void* v = i < n ? array_items(old)[i] : extra;
        g_wbarrier(grown, &array_items(grown)[i], v);
    }
    // The GC is incremental: a plain store (il2cpp_field_static_set_value included)
    // into the statics is not seen by a mark already under way, and the new array
    // was freed while still in use (v11.50 test build, crash in the Arena map
    // lookup 0x1D348C0). Store with the write barrier and hold a GC handle on it.
    g_gchandle_new(grown, false);
    g_wbarrier(grown, reinterpret_cast<void**>(statics + kMapsOffset), grown);
    g_done = true;
    LOGI("23.1.3-arena-maps: Arena maps %s + %s", names.c_str(), kMap);
}

using CctorFn = void (*)(void* method);
inline CctorFn o_cctor = nullptr;
inline void h_cctor(void* method) {
    o_cctor(method);
    patch_maps(true);
}

// ------------------------------------------------------- ExpOpen modes.Arena
inline size_t close_of(const std::string& s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == '{') ++depth;
        else if (s[i] == '}' && --depth == 0) return i;
    }
    return std::string::npos;
}

// modes.Arena with Paradise_Night added; empty when this is not the maps config.
inline std::string patched(const std::string& text) {
    const size_t modes = text.find("\"modes\":{\"MapsData\"");
    if (modes == std::string::npos) return {};
    const size_t at = text.find("\"Arena\":{\"Arena_", modes);  // modes.Arena, not the Arena map
    if (at == std::string::npos) return {};
    const size_t open = at + 8;
    const size_t close = close_of(text, open);
    if (close == std::string::npos) return {};
    if (text.substr(open, close - open).find(std::string("\"") + kMap + "\"") != std::string::npos) return {};
    std::string out = text;
    out.insert(close, std::string(",\"") + kMap + "\":{\"C\":1}");
    return out;
}

inline int g_text_logged = 0;
using GetText2Fn = void* (*)(void* self, int32_t id, void* fallback, void* method);
inline GetText2Fn o_get_text2 = nullptr;
inline void* h_get_text2(void* self, int32_t id, void* fallback, void* method) {
    void* text = o_get_text2(self, id, fallback, method);
    if (text == nullptr || il2cpp::string_new == nullptr || il2cpp::string_length == nullptr ||
        il2cpp::to_utf8(text, 8u).rfind("{\"all\":", 0) != 0) return text;
    const std::string out = patched(il2cpp::to_utf8(text, static_cast<size_t>(il2cpp::string_length(text)) + 1u));
    if (out.empty()) return text;
    void* answer = il2cpp::string_new(out.c_str());
    if (g_text_logged < 2) {
        ++g_text_logged;
        LOGI("23.1.3-arena-maps: config %d: %s added to modes.Arena (%s)", id, kMap, answer ? "ok" : "alloc failed");
    }
    return answer != nullptr ? answer : text;
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    g_base = base;
    g_array_new = reinterpret_cast<ArrayNewFn>(elfsym::find_symbol("libil2cpp.so", "il2cpp_array_new"));
    g_class_fields = reinterpret_cast<FieldsFn>(elfsym::find_symbol("libil2cpp.so", "il2cpp_class_get_fields"));
    g_field_offset = reinterpret_cast<OffsetFn>(elfsym::find_symbol("libil2cpp.so", "il2cpp_field_get_offset"));
    g_wbarrier = reinterpret_cast<BarrierFn>(elfsym::find_symbol("libil2cpp.so", "il2cpp_gc_wbarrier_set_field"));
    g_gchandle_new = reinterpret_cast<HandleFn>(elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_new"));
    const bool cctor = shadowhook_hook_func_addr(reinterpret_cast<void*>(base + kCctorRva),
                                                 reinterpret_cast<void*>(&h_cctor),
                                                 reinterpret_cast<void**>(&o_cctor)) != nullptr;
    const bool text = shadowhook_hook_func_addr(reinterpret_cast<void*>(base + kGetText2Rva),
                                                reinterpret_cast<void*>(&h_get_text2),
                                                reinterpret_cast<void**>(&o_get_text2)) != nullptr;
    patch_maps(false);  // the class may already be initialized
    LOGI("23.1.3-arena-maps: armed (%s; settings .cctor %s, ExpOpen %s)", kMap,
         cctor ? "hooked" : "NOT hooked", text ? "hooked" : "NOT hooked");
    return cctor;
}

}  // namespace arena_maps_2313
