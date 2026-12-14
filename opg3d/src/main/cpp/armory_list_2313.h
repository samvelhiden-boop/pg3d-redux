#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- the armory's weapon list is not empty when first opened.
//
// The list has a few rows of cells; UIWrapContent.WrapContent (0x4C2FC60) moves
// the rows that left the view, by one list length per call. When the armory
// opens, ShopNGUIController (0x38F9670) scrolls to the worn weapon. Only on the
// first opening UIWrapContent.Start (0x4C2F3C0) runs after that: it puts the rows
// back at the top. The game then wraps just twice more (Start itself and its
// onStarted callback, 0x2F72498). With this many weapons the view is further away
// than that, so it stays empty until the player scrolls.
//
// So wrap some more after that Start. Once every row is in place a call changes
// nothing. Only ShopNGUIController.itemsWrapContainer is touched.
// -----------------------------------------------------------------------------

#include <cstdint>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace armory_list_2313 {
namespace detail {

using MethodFn = void (*)(void* self, const void* method);

constexpr int kWraps = 32;                    // the longest tab needs about ten
constexpr uintptr_t kStaticFields = 0xB8;     // Il2CppClass
constexpr uintptr_t kShopInstance = 0x10;     // ShopNGUIController, static
constexpr uintptr_t kItemsWrap = 0x310;       // ShopNGUIController.itemsWrapContainer

inline MethodFn o_start = nullptr;
inline MethodFn g_wrap = nullptr;
inline const void* g_mi_wrap = nullptr;
inline void* g_shop_class = nullptr;

inline void* pointer_at(void* object, uintptr_t offset) {
    return object == nullptr
               ? nullptr
               : *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(object) + offset);
}

inline void h_start(void* self, const void* method) {
    o_start(self, method);
    void* shop = pointer_at(pointer_at(g_shop_class, kStaticFields), kShopInstance);
    if (self == nullptr || pointer_at(shop, kItemsWrap) != self) return;
    for (int i = 0; i < kWraps; ++i) g_wrap(self, g_mi_wrap);
    LOGI("23.1.3-armory-list: the list's rows were brought into view");
}

}  // namespace detail

inline bool install_hooks() {
    using namespace detail;
    g_shop_class = il2cpp::find_class("", "ShopNGUIController");
    void* info = il2cpp::find_method_info("", "UIWrapContent", "WrapContent", 0);
    g_mi_wrap = info;
    g_wrap = reinterpret_cast<MethodFn>(info != nullptr ? il2cpp::method_pointer(info) : nullptr);
    if (g_shop_class == nullptr || g_wrap == nullptr) {
        LOGE("23.1.3-armory-list: not found in this build; nothing changed");
        return false;
    }
    return hook::install({"", "UIWrapContent", "Start", 0}, reinterpret_cast<void*>(&h_start),
                         reinterpret_cast<void**>(&o_start));
}

}  // namespace armory_list_2313
