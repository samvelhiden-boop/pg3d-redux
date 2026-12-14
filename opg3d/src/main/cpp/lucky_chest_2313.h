#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) Lucky Chest in offline mode (Redux v11.1)
//
// What is in the client
// ---------------------
// The Lucky Chest added in 10.2.0 (2016; community name "Gift Box") was never
// deleted from the code, only from the lobby. 23.1.3 still ships all of it:
//   * GiftController -- the chest logic: timer gift, spin price ladder, slot
//     strip, rewards (GetGift / AddReward), persisted through the Progress
//     service. Its constructor sets the free-gift cooldown to 0x3840 s = 4 h,
//     the value the chest got in 10.4.0.
//   * GiftSettingType = All / Military / Space / Magical / Winter -- the four
//     2016 chest variants.
//   * the chest window: banner prefab "GiftBonuse" (GiftBannerWindow, title
//     "Lucky Chest", "You can get:", "Next gift in:", "Open Now!"), the slot
//     strip GiftScroll / GiftHUDItem, and the lobby present (AnimationGift
//     "Present") that MainMenuHeroCamera.PlayShowGift flies the camera to.
//   * its data: ConfigSystem id 16 ("gift2_config-v5"), which the game loads
//     from its own embedded config (assets/EmbeddedConfigs/<platform>/16):
//     SpinPrice [0, 3, 5, 10, 25] gems, the reward pool, the variant schedule.
// Nothing here is authored: no prices, timers or rewards are invented.
//
// Why it does not work offline (device, 2026-11-30)
// --------------------------------------------------
// 1. No lobby entry: the stock entry ButOpenGift (OpenWithSelectedGift,
//    0x2B644B8) has no instance in any 23.1.3 lobby.
// 2. GiftController.get_ActiveGift (0x2E98AD4) returns false while the
//    offline flag (static bool +0x700 of 丙一业三丅万丂丙丞) is set.
// 3. The 23.1.3 banner prefab lost five UI references that the chest code
//    still uses unchecked (lbTimer elements, NextChestTimerLabel,
//    NextChestNameLabel, NextChestTextureComponent): GiftBannerWindow throws
//    NullReferenceException in OnEnable (0x2B66938) and in the timer refresh
//    (0x2B66F64), which also aborts "Open Now!" (BuyCanGetGift 0x2B680EC
//    calls the same refresh).
//
// What this module does
// ---------------------
// 1. open(): the stock ButOpenGift.OpenWithSelectedGift(null) sequence,
//    step for step, minus the two calls on the missing ButOpenGift object
//    (its highlight and HUD refresh). Called by the "Lucky Chest" button the
//    gallery module adds to the offline lobby.
// 2. get_ActiveGift runs with the offline flag held off for the call; every
//    other condition (config loaded, slots built, synced time, unlock level)
//    stays the game's own.
// 3. After GiftBannerWindow.Awake, every null entry of the label arrays and
//    each null single reference above is pointed at one inactive "sink"
//    GameObject (a UILabel and a UITextureMasked) parented to the window. The
//    stock code then runs unchanged; writes to the sink are never shown.
// 4. Closing (v11.2): GiftAnimationCloseStateBehaviour.OnStateExit
//    (0x1BFE86C) hands the close to ButOpenGift.CloseGift, which runs
//    GiftBannerWindow.CloseBannerEndAnimtion (hides the window, brings the
//    lobby panels back) -- but only when a ButOpenGift exists, and 23.1.3 has
//    none, so the lobby stayed empty after leaving the chest. With no
//    ButOpenGift, the same two steps CloseGift takes are run after the stock
//    method (its own ShowSavePanel branch is left as it is).
// 5. Chest texture (v11.2): GiftSeasonMaterialController puts the variant's
//    texture on the lobby chest from asset bundle LuckyChest/lucky_chest_<v>,
//    which is not on the device; the load gives null and the chest lost its
//    texture. When the load gives nothing, the chest keeps the texture it had.
// 7. Prize cell count (v11.4): the prize cell's count-up coroutine
//    (GiftHUDItem iterator, MoveNext 0x2EA5F54) animates the cell's
//    IconCountLabel (GiftHUDItem +0xC8). The 23.1.3 prize view (InfoGift) has
//    none; the coroutine's first step checks for that, its second step does
//    not, so every prize threw NullReferenceException there. Without a
//    counter the coroutine now ends the way its last step does: it records
//    the final count (GiftHUDItem +0x148 = SlotInfo.CountGift) and stops.
// -----------------------------------------------------------------------------

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>


#include <shadowhook.h>

#include "elf_sym.h"
#include "gallery_almanach_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace lucky_chest_2313 {
namespace detail {

namespace g = gallery_almanach_2313::detail;

constexpr uintptr_t kCamBusyRva = 0x1ED7F08u;        // MainMenuHeroCamera.丁丌丕丟上下丘丏丞
constexpr uintptr_t kPlayShowGiftRva = 0x1ED8014u;   // MainMenuHeroCamera.PlayShowGift
constexpr uintptr_t kSelectGiftRva = 0x2E9F3D0u;     // GiftController.万丛专丆丘丄不丘丙(string)
constexpr uintptr_t kSavePanelsRva = 0x4448C08u;     // MainMenuController.SaveShowPanelAndClose
constexpr uintptr_t kShowBannerGiftRva = 0x4455028u; // MainMenuController.OnShowBannerGift
constexpr uintptr_t kSetVisibleRva = 0x2B64764u;     // GiftBannerWindow.SetVisibleBanner(bool)
constexpr uintptr_t kActiveGiftRva = 0x2E98AD4u;     // GiftController.get_ActiveGift
constexpr uintptr_t kBannerAwakeRva = 0x2B65B78u;    // GiftBannerWindow.Awake
constexpr uintptr_t kGetGiftRva = 0x2E9F714u;        // GiftController.GetGift(bool)
constexpr uintptr_t kAddRewardRva = 0x2E9FBB0u;      // GiftController.AddReward(SlotInfo)
constexpr uintptr_t kPriceRva = 0x2E98834u;          // GiftController.丒三三丘丘丑世且丁 (price)
constexpr uintptr_t kDecodeIntRva = 0x3F9DAC8u;      // 丅丏丏丛丕丁丟上丞.丞丏三丁丅丗丕三丝 (decode)
constexpr uintptr_t kPixelTimeRva = 0x3D5E394u;      // PixelTime.丒万丟且丑上东丂丈 (unix s)
constexpr uintptr_t kLastFreeRva = 0x2E98FB4u;       // GiftController.丑丌丐业丐七不丕业 (stored)
constexpr uintptr_t kGoCtorRva = 0x4421E2Cu;         // GameObject..ctor(string)
constexpr uintptr_t kSetActiveRva = 0x4421A10u;      // GameObject.SetActive(bool)
constexpr uintptr_t kAddComponentRva = 0x44218CCu;   // GameObject.AddComponent(Type)
constexpr uintptr_t kSetParentRva = 0x4443520u;      // Transform.SetParent(Transform, bool)

inline uintptr_t g_base = 0u;

template <typename T>
inline T at(uintptr_t rva) {
    return reinterpret_cast<T>(g_base + rva);
}

// Static slot of a global-namespace class (its statics block at klass+0xB8).
inline void* class_static(const char* klass, size_t off) {
    void* k = il2cpp::find_class("", klass);
    void* statics = k != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(k) + 0xB8) : nullptr;
    return statics != nullptr ? static_cast<char*>(statics) + off : nullptr;
}
inline void* class_static_ns(const char* ns, const char* klass, size_t off) {
    void* k = il2cpp::find_class(ns, klass);
    void* statics = k != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(k) + 0xB8) : nullptr;
    return statics != nullptr ? static_cast<char*>(statics) + off : nullptr;
}
inline void* static_object(const char* klass, size_t off) {
    void** slot = static_cast<void**>(class_static(klass, off));
    return slot != nullptr ? *slot : nullptr;
}

inline int32_t decode_int(uint64_t enc) {
    using Fn = int32_t (*)(uint64_t*, void*);
    return at<Fn>(kDecodeIntRva)(&enc, nullptr);
}
inline int32_t current_price(void* gc) {
    using Fn = uint64_t (*)(void*, void*);
    return gc != nullptr ? decode_int(at<Fn>(kPriceRva)(gc, nullptr)) : -1;
}
inline void log_clock(const char* when, void* gc) {
    using LFn = int64_t (*)(void*);
    const int64_t now = at<LFn>(kPixelTimeRva)(nullptr);
    const int64_t last = at<LFn>(kLastFreeRva)(nullptr);
    LOGI("23.1.3-lucky: %s: price=%d gems, server time %lld, last free gift %lld (device %lld)",
         when, current_price(gc), static_cast<long long>(now), static_cast<long long>(last),
         static_cast<long long>(time(nullptr)));
}

// List<T>: items array +0x10, size +0x18.
inline int32_t list_size(void* list) {
    return list != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(list) + 0x18) : 0;
}
inline void* list_item(void* list, int32_t i) {
    void* items = *reinterpret_cast<void**>(static_cast<char*>(list) + 0x10);
    return g::array_at(items, i);
}
inline std::string str_at(void* obj, size_t off) {
    void* s = obj != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(obj) + off) : nullptr;
    return s != nullptr ? il2cpp::to_utf8(s, 40u) : std::string("-");
}

// Slots (SlotInfo: gift +0x20, index +0x28, IsSlotAvailable +0x2c, IsEmpty
// +0x2d, _originalType +0x34) and categories (GiftCategory: _rootGifts
// +0x10, _ag +0x18, Type +0x38, unlockLevel +0x3c) of the controller.
inline void log_slots(void* gc) {
    void* slots = *reinterpret_cast<void**>(static_cast<char*>(gc) + 0x30);
    void* cats = *reinterpret_cast<void**>(static_cast<char*>(gc) + 0x28);
    std::string line;
    for (int32_t i = 0; i < list_size(slots); ++i) {
        auto* s = static_cast<char*>(list_item(slots, i));
        if (s == nullptr) continue;
        void* gift = *reinterpret_cast<void**>(s + 0x20);
        char b[96];
        std::snprintf(b, sizeof(b), " [%d t=%d av=%d em=%d %s]", *reinterpret_cast<int32_t*>(s + 0x28),
                      *reinterpret_cast<int32_t*>(s + 0x34), s[0x2c], s[0x2d],
                      str_at(gift, 0x20).c_str());
        line += b;
    }
    LOGI("23.1.3-lucky: slots %d:%s", list_size(slots), line.c_str());
    line.clear();
    for (int32_t i = 0; i < list_size(cats); ++i) {
        auto* c = static_cast<char*>(list_item(cats, i));
        if (c == nullptr) continue;
        char b[64];
        std::snprintf(b, sizeof(b), " [t=%d root=%d avail=%d lvl=%d pct=%.3f]",
                      *reinterpret_cast<int32_t*>(c + 0x38),
                      list_size(*reinterpret_cast<void**>(c + 0x10)),
                      list_size(*reinterpret_cast<void**>(c + 0x18)),
                      *reinterpret_cast<int32_t*>(c + 0x3c),
                      static_cast<double>(*reinterpret_cast<float*>(c + 0x40)));
        line += b;
    }
    LOGI("23.1.3-lucky: categories %d:%s", list_size(cats), line.c_str());
}

// ------------------------------------------------------------- 1. opening

inline int g_open_logs = 0;

// ------------------------------------------------- 6. the chest model (v11.2)
// AnimationGift's show/hide method (0x2B6194C) ignores its argument in 23.1.3
// and always deactivates the chest model (GameObject at +0x30): the lobby
// chest was switched off that way. While the Lucky Chest window is open the
// model is shown, so the camera flight lands on the chest as in the original;
// once the window closes the stock method hides it again.
constexpr uintptr_t kPresentShowRva = 0x2B6194Cu;  // AnimationGift.丆丘丅上一丐东丘丕(bool)
constexpr uintptr_t kSetActiveHelperRva = 0x4C911ECu;  // 下丑东且丕丙丒业且.丘丈丛丅丟世丁丂丝(GameObject, bool)
inline bool g_window_open = false;
using PresentFn = void (*)(void*, bool, void*);
inline PresentFn g_orig_present = nullptr;

inline void set_model_active(void* gift, bool on) {
    void* model = gift != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(gift) + 0x30)
                                  : nullptr;
    if (!g::alive(model)) return;
    using HelperFn = void (*)(void*, bool, void*);
    at<HelperFn>(kSetActiveHelperRva)(model, on, nullptr);
}
inline void present_hook(void* self, bool visible, void* method) {
    if (g_window_open) {
        set_model_active(self, true);
        return;
    }
    g_orig_present(self, visible, method);
}
inline void show_presents(bool on) {
    using FindFn = void* (*)(void*, void*);
    void* type = g::type_object("", "AnimationGift");
    void* all = type != nullptr ? reinterpret_cast<FindFn>(g::g_find_all.ptr)(type, g::g_find_all.info)
                                : nullptr;
    for (int32_t i = 0; i < g::array_length(all); ++i) {
        void* gift = g::array_at(all, i);
        if (on) {
            set_model_active(gift, true);
        } else if (g_orig_present != nullptr) {
            g_orig_present(gift, false, nullptr);
        }
    }
}

// ButOpenGift.OpenWithSelectedGift(null) 0x2B644B8, without its two calls on
// the ButOpenGift instance (set_ActiveHighLight(false), UpdateHUDStateGift).
inline void open() {
    using VoidFn = void (*)(void*, void*);
    using BoolFn = bool (*)(void*, void*);
    void* cam = static_object("MainMenuHeroCamera", 0);
    void* gc = static_object("GiftController", 0);
    void* menu = static_object("MainMenuController", 0x28);
    const bool busy = cam != nullptr && at<BoolFn>(kCamBusyRva)(cam, nullptr);
    if (cam == nullptr || gc == nullptr || menu == nullptr || busy) {
        LOGW("23.1.3-lucky: open refused (camera=%p busy=%d controller=%p menu=%p)", cam,
             busy ? 1 : 0, gc, menu);
        return;
    }
    if (g_open_logs < 20) {
        ++g_open_logs;
        log_clock("open", gc);
        log_slots(gc);
    }
    g::arm_watch();
    g::with_flag_off([&] {
        using SelectFn = void (*)(void*, void*, void*);
        at<SelectFn>(kSelectGiftRva)(gc, nullptr, nullptr);
        if (auto* p = static_cast<uint8_t*>(class_static("GiftScroll", 0))) *p = 1;
        if (auto* p = static_cast<uint8_t*>(class_static("MainMenuController", 0x48))) *p = 0;
        if (auto* p = static_cast<uint8_t*>(class_static("GiftBannerWindow", 9))) {
            p[0] = 0;  // the stock code stores the halfword 0x0100 at +9
            p[1] = 1;
        }
        at<VoidFn>(kSavePanelsRva)(menu, nullptr);
        at<VoidFn>(kShowBannerGiftRva)(menu, nullptr);
        void* banner = static_object("GiftBannerWindow", 0);
        if (banner != nullptr && g::alive(banner)) {
            using SetVisFn = void (*)(void*, bool, void*);
            at<SetVisFn>(kSetVisibleRva)(banner, false, nullptr);
        }
        g_window_open = true;
        show_presents(true);
        at<VoidFn>(kPlayShowGiftRva)(cam, nullptr);
    });
}

// ------------------------------------------------- 2. ActiveGift offline

using ActiveFn = bool (*)(void*, void*);
inline ActiveFn g_orig_active = nullptr;
inline bool active_hook(void* self, void* method) {
    bool result = false;
    g::with_flag_off([&] { result = g_orig_active(self, method); });
    return result;
}

// ------------------------------------------- 3. missing prefab references

// label_name: the window's own labels the array drives (their GameObject
// name); every copy -- the text and its stacked shadow duplicates -- is bound.
struct LabelArrayField {
    const char* name;
    const char* label_name;
    void* field;
};
inline LabelArrayField g_arrays[] = {{"lbPriceForBuy", "LabelOpenPrice", nullptr},
                                     {"lbTimer", "Timer", nullptr},
                                     {"ChestNameLabel", nullptr, nullptr}};
inline void* g_label_class = nullptr;
inline void* (*g_array_new)(void* klass, uintptr_t length) = nullptr;
inline void* g_next_timer = nullptr;    // NextChestTimerLabel (UILabel)
inline void* g_next_name = nullptr;     // NextChestNameLabel (UILabel)
inline void* g_next_texture = nullptr;  // NextChestTextureComponent (UITextureMasked)
inline void* g_reward_view = nullptr;   // giftRewardView (GiftHUDItem)
inline void* g_info_view = nullptr;     // giftInfoView (GiftHUDItem)
inline void* g_hud_type = nullptr;      // GiftHUDItem System.Type
inline void* g_hud_name_field = nullptr;  // GiftHUDItem.nameGift (UILabel[])
inline void* g_go_class = nullptr;
inline void* g_label_type = nullptr;
inline void* g_masked_type = nullptr;
inline g::Call g_go_transform{};  // GameObject.get_transform()
// il2cpp_gc_wbarrier_set_field(Il2CppObject* obj, void** targetAddress, void* object)
inline void (*g_wbarrier)(void* obj, void** slot, void* value) = nullptr;

inline void* get_ref(void* obj, void* field) {
    void* v = nullptr;
    il2cpp::field_get_value(obj, field, &v);
    return v;
}
inline void set_ref(void* obj, void* field, void* value) {
    il2cpp::field_set_value(obj, field, &value);
}
inline void set_element(void* arr, int32_t i, void* value) {
    void** slot = reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20) + i;
    if (g_wbarrier != nullptr) {
        g_wbarrier(arr, slot, value);
    } else {
        *slot = value;
    }
}

struct Sink {
    void* label = nullptr;
    void* masked = nullptr;
};

// One inactive child of the window carrying a UILabel and a UITextureMasked.
inline Sink make_sink(void* banner) {
    Sink s;
    if (g_go_class == nullptr || il2cpp::object_new == nullptr) return s;
    void* go = il2cpp::object_new(g_go_class);
    if (go == nullptr) return s;
    using CtorFn = void (*)(void*, void*, void*);
    at<CtorFn>(kGoCtorRva)(go, il2cpp::string_new("LuckyChestSink_Redux"), nullptr);
    using SetActiveFn = void (*)(void*, bool, void*);
    at<SetActiveFn>(kSetActiveRva)(go, false, nullptr);
    void* banner_transform = g::call_obj(g::g_unity.comp_transform, banner);
    void* transform = g::call_obj(g_go_transform, go);
    if (banner_transform != nullptr && transform != nullptr) {
        using ParentFn = void (*)(void*, void*, bool, void*);
        at<ParentFn>(kSetParentRva)(transform, banner_transform, false, nullptr);
    }
    using AddFn = void* (*)(void*, void*, void*);
    s.label = at<AddFn>(kAddComponentRva)(go, g_label_type, nullptr);
    s.masked = at<AddFn>(kAddComponentRva)(go, g_masked_type, nullptr);
    return s;
}

inline int g_patch_logs = 0;

inline bool has_dead(void* arr) {
    for (int32_t i = 0; arr != nullptr && i < g::array_length(arr); ++i) {
        if (!g::alive(g::array_at(arr, i))) return true;
    }
    return false;
}

// Rebinds an array field to every window label named label_name; false when
// the window has none.
inline bool rebind_field(void* owner, void* field, const char* label_name, void* labels,
                         int* bound) {
    if (label_name == nullptr || field == nullptr || g_array_new == nullptr ||
        g_label_class == nullptr) {
        return false;
    }
    void* found[8];
    int n = 0;
    for (int32_t i = 0; i < g::array_length(labels) && n < 8; ++i) {
        void* l = g::array_at(labels, i);
        if (g::object_name(g::call_obj(g::g_unity.comp_go, l)) == label_name) found[n++] = l;
    }
    if (n == 0) return false;
    void* arr = g_array_new(g_label_class, static_cast<uintptr_t>(n));
    if (arr == nullptr) return false;
    for (int i = 0; i < n; ++i) set_element(arr, i, found[i]);
    set_ref(owner, field, arr);
    *bound = n;
    return true;
}
inline bool rebind(void* banner, const LabelArrayField& a, void* labels, int* bound) {
    return rebind_field(banner, a.field, a.label_name, labels, bound);
}

inline void patch_banner(void* banner) {
    void* labels = g::components_in_children(banner, g_label_type);
    std::string report;
    bool need_sink = false;
    for (const auto& a : g_arrays) {
        if (!has_dead(get_ref(banner, a.field))) continue;
        int bound = 0;
        if (rebind(banner, a, labels, &bound)) {
            report += std::string(" ") + a.name + " -> " + std::to_string(bound) + " '" +
                      a.label_name + "' label(s);";
        } else {
            need_sink = true;
        }
    }
    int null_singles = 0;
    for (void* f : {g_next_timer, g_next_name, g_next_texture}) {
        if (!g::alive(get_ref(banner, f))) ++null_singles;
    }
    int sinked = 0;
    if (need_sink || null_singles > 0) {
        const Sink sink = make_sink(banner);
        if (sink.label == nullptr || sink.masked == nullptr) {
            LOGE("23.1.3-lucky: window: missing references, sink not created");
            return;
        }
        for (const auto& a : g_arrays) {
            void* arr = get_ref(banner, a.field);
            for (int32_t i = 0; arr != nullptr && i < g::array_length(arr); ++i) {
                if (!g::alive(g::array_at(arr, i))) {
                    set_element(arr, i, sink.label);
                    ++sinked;
                }
            }
        }
        if (!g::alive(get_ref(banner, g_next_timer))) set_ref(banner, g_next_timer, sink.label);
        if (!g::alive(get_ref(banner, g_next_name))) set_ref(banner, g_next_name, sink.label);
        if (!g::alive(get_ref(banner, g_next_texture))) {
            set_ref(banner, g_next_texture, sink.masked);
        }
    }
    // The prize view: giftRewardView / giftInfoView lost their link to the
    // window's own "InfoGift" GiftHUDItem ("YOUR PRIZE!"). Without it the award
    // coroutine dies before the prize is shown.
    void* hud_items = g::components_in_children(banner, g_hud_type);
    void* info_view = nullptr;
    for (int32_t i = 0; i < g::array_length(hud_items) && info_view == nullptr; ++i) {
        void* h = g::array_at(hud_items, i);
        if (g::object_name(g::call_obj(g::g_unity.comp_go, h)) == "InfoGift") info_view = h;
    }
    int views = 0;
    for (void* f : {g_reward_view, g_info_view}) {
        if (info_view != nullptr && !g::alive(get_ref(banner, f))) {
            set_ref(banner, f, info_view);
            ++views;
        }
    }
    if (views > 0) report += " " + std::to_string(views) + " prize view field(s) -> 'InfoGift';";
    // Its name labels (GiftHUDItem.nameGift) lost their link the same way; the
    // prize name otherwise keeps the prefab placeholder "ERROR".
    if (info_view != nullptr && g_hud_name_field != nullptr &&
        has_dead(get_ref(info_view, g_hud_name_field))) {
        int bound = 0;
        void* view_labels = g::components_in_children(info_view, g_label_type);
        if (rebind_field(info_view, g_hud_name_field, "LabelNameGift", view_labels, &bound)) {
            report += " nameGift -> " + std::to_string(bound) + " 'LabelNameGift' label(s);";
        }
    }
    if (g_patch_logs < 6) {
        ++g_patch_logs;
        LOGI("23.1.3-lucky: window: rebound%s %d label slot(s) and %d \"next chest\""
             " reference(s) pointed at the hidden sink",
             report.empty() ? " nothing;" : report.c_str(), sinked, null_singles);
    }
}

using VoidFn = void (*)(void*, void*);
inline VoidFn g_orig_awake = nullptr;
inline void awake_hook(void* self, void* method) {
    if (g_orig_awake != nullptr) g_orig_awake(self, method);
    if (self != nullptr) patch_banner(self);
}

// ------------------------------------------------------------ 4. closing

constexpr uintptr_t kCloseExitRva = 0x1BFE86Cu;   // GiftAnimationCloseStateBehaviour.OnStateExit
constexpr uintptr_t kCloseEndRva = 0x2B64F58u;    // GiftBannerWindow.CloseBannerEndAnimtion
using StateFn = void (*)(void*, void*, void*, int32_t, void*);
inline StateFn g_orig_close_exit = nullptr;
inline int g_close_logs = 0;

// AnimatorStateInfo is passed by reference (x2) in il2cpp's ABI.
inline void close_exit_hook(void* self, void* animator, void* state, int32_t layer, void* method) {
    auto* own_flag = static_cast<uint8_t*>(
        class_static_ns("Assets.Scripts.Gift", "GiftAnimationCloseStateBehaviour", 0));
    const bool flag = own_flag != nullptr && *own_flag != 0;
    void* but = static_object("ButOpenGift", 0);
    g_orig_close_exit(self, animator, state, layer, method);
    if ((but != nullptr && g::alive(but)) || flag) return;  // stock path handled it
    void* banner = static_object("GiftBannerWindow", 0);
    if (banner != nullptr && g::alive(banner)) {
        at<VoidFn>(kCloseEndRva)(banner, nullptr);
    }
    if (auto* p = static_cast<uint8_t*>(class_static("MainMenuController", 0x48))) *p = 1;
    if (g_close_logs < 10) {
        ++g_close_logs;
        LOGI("23.1.3-lucky: close: ran ButOpenGift.CloseGift's steps (window %p)", banner);
    }
}

// Window closed (CloseBannerEndAnimtion, ForceCloseAll): chest back to stock.
inline VoidFn g_orig_close_end = nullptr;
inline VoidFn g_orig_force_close = nullptr;
inline void window_closed() {
    if (!g_window_open) return;
    g_window_open = false;
    show_presents(false);
}
inline void close_end_hook(void* self, void* method) {
    g_orig_close_end(self, method);
    window_closed();
}
inline void force_close_hook(void* self, void* method) {
    g_orig_force_close(self, method);
    window_closed();
}

// ------------------------------------------------------- 5. chest texture

using SeasonFn = void (*)(void*, int32_t, int32_t, void*);
inline SeasonFn g_orig_season = nullptr;
inline g::Call g_get_material{};      // Renderer.get_material()
inline g::Call g_get_main_tex{};      // Material.get_mainTexture()
inline g::Call g_set_main_tex{};      // Material.set_mainTexture(Texture)
inline int g_season_logs = 0;

// GiftSeasonMaterialController: renderer at +0x18.
inline void season_hook(void* self, int32_t current, int32_t next, void* method) {
    void* renderer = self != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(self) + 0x18)
                                     : nullptr;
    void* material = g::alive(renderer) ? g::call_obj(g_get_material, renderer) : nullptr;
    void* before = material != nullptr ? g::call_obj(g_get_main_tex, material) : nullptr;
    g_orig_season(self, current, next, method);
    if (material == nullptr || !g::alive(before)) return;
    if (g::alive(g::call_obj(g_get_main_tex, material))) return;  // the bundle had it
    using SetFn = void (*)(void*, void*, void*);
    reinterpret_cast<SetFn>(g_set_main_tex.ptr)(material, before, g_set_main_tex.info);
    if (g_season_logs < 6) {
        ++g_season_logs;
        LOGI("23.1.3-lucky: chest: variant %d texture bundle missing; kept '%s'", current,
             g::object_name(before).c_str());
    }
}

// ---------------------------------------------------- 7. prize cell count

constexpr uintptr_t kCountUpMoveNextRva = 0x2EA5F54u;  // GiftHUDItem.<count-up>.MoveNext
constexpr uintptr_t kSlotCountRva = 0x30A6574u;        // SlotInfo.get_CountGift
using MoveNextFn = bool (*)(void*, void*);
inline MoveNextFn g_orig_count_up = nullptr;
inline int g_count_logs = 0;

// Iterator: state +0x10, owner GiftHUDItem +0x28. GiftHUDItem: _slotInfo
// +0x28, IconCountLabel +0xC8, last shown count +0x148.
inline bool count_up_hook(void* iter, void* method) {
    auto* it = static_cast<char*>(iter);
    auto* owner = it != nullptr ? *reinterpret_cast<char**>(it + 0x28) : nullptr;
    if (owner != nullptr && *reinterpret_cast<void**>(owner + 0xC8) == nullptr) {
        void* slot = *reinterpret_cast<void**>(owner + 0x28);
        if (slot != nullptr) {
            *reinterpret_cast<int32_t*>(owner + 0x148) =
                at<int32_t (*)(void*, void*)>(kSlotCountRva)(slot, nullptr);
        }
        *reinterpret_cast<int32_t*>(it + 0x10) = -1;
        if (g_count_logs < 3) {
            ++g_count_logs;
            LOGI("23.1.3-lucky: prize cell has no count label; count-up skipped");
        }
        return false;
    }
    return g_orig_count_up(iter, method);
}

// --------------------------------------------------- diagnostics (logs)

using GetGiftFn = void* (*)(void*, bool, void*);
inline GetGiftFn g_orig_get_gift = nullptr;
using AddRewardFn = void (*)(void*, void*, void*);
inline AddRewardFn g_orig_add_reward = nullptr;
inline int g_reward_logs = 0;

inline void* get_gift_hook(void* self, bool flag, void* method) {
    log_clock(flag ? "GetGift(true) before" : "GetGift(false) before", self);
    void* slot = g_orig_get_gift(self, flag, method);
    log_clock("GetGift after", self);
    return slot;
}
inline void add_reward_hook(void* self, void* slot, void* method) {
    if (g_reward_logs < 100) {
        ++g_reward_logs;
        LOGI("23.1.3-lucky: AddReward(slot %p)", slot);
    }
    g_orig_add_reward(self, slot, method);
}

// ------------------------------------------------------------- install

inline bool verified(const char* klass, const char* method, int argc, uintptr_t rva,
                     const char* ns = "") {
    return g::rva_matches(ns, klass, method, argc, rva);
}

inline bool install(uintptr_t base) {
    if (base == 0u || g::g_flag_field == nullptr) return false;
    g_base = base;
    void* banner_class = il2cpp::find_class("", "GiftBannerWindow");
    for (auto& a : g_arrays) {
        a.field = banner_class != nullptr ? il2cpp::class_get_field_from_name(banner_class, a.name)
                                          : nullptr;
    }
    if (banner_class != nullptr) {
        g_next_timer = il2cpp::class_get_field_from_name(banner_class, "NextChestTimerLabel");
        g_next_name = il2cpp::class_get_field_from_name(banner_class, "NextChestNameLabel");
        g_next_texture =
            il2cpp::class_get_field_from_name(banner_class, "NextChestTextureComponent");
    }
    g_go_class = il2cpp::find_class("UnityEngine", "GameObject");
    g_label_class = il2cpp::find_class("", "UILabel");
    g_array_new = reinterpret_cast<void* (*)(void*, uintptr_t)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_array_new"));
    g_label_type = g::type_object("", "UILabel");
    g_masked_type = g::type_object("", "UITextureMasked");
    g_hud_type = g::type_object("", "GiftHUDItem");
    if (void* hud_class = il2cpp::find_class("", "GiftHUDItem")) {
        g_hud_name_field = il2cpp::class_get_field_from_name(hud_class, "nameGift");
    }
    if (banner_class != nullptr) {
        g_reward_view = il2cpp::class_get_field_from_name(banner_class, "giftRewardView");
        g_info_view = il2cpp::class_get_field_from_name(banner_class, "giftInfoView");
    }
    g_go_transform = g::resolve_call("UnityEngine", "GameObject", "get_transform", 0);
    g_wbarrier = reinterpret_cast<void (*)(void*, void**, void*)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gc_wbarrier_set_field"));
    const bool fields = g_arrays[0].field != nullptr && g_arrays[1].field != nullptr &&
                        g_arrays[2].field != nullptr && g_next_timer != nullptr &&
                        g_next_name != nullptr && g_next_texture != nullptr &&
                        g_reward_view != nullptr && g_info_view != nullptr && g_hud_type != nullptr;
    if (!fields || g_go_class == nullptr || g_label_type == nullptr || g_masked_type == nullptr ||
        !g_go_transform.ok() || il2cpp::object_new == nullptr) {
        LOGE("23.1.3-lucky: window fields or Unity API missing (fields=%d); not installed",
             fields ? 1 : 0);
        return false;
    }
    const bool calls =
        verified("MainMenuHeroCamera", "PlayShowGift", 0, kPlayShowGiftRva) &&
        verified("MainMenuController", "SaveShowPanelAndClose", 0, kSavePanelsRva) &&
        verified("MainMenuController", "OnShowBannerGift", 0, kShowBannerGiftRva) &&
        verified("GiftBannerWindow", "SetVisibleBanner", 1, kSetVisibleRva) &&
        verified("GiftController", "万丛专丆丘丄不丘丙", 1, kSelectGiftRva) &&
        verified("MainMenuHeroCamera", "丁丌丕丟上下丘丏丞", 0, kCamBusyRva) &&
        verified("GiftController", "丒三三丘丘丑世且丁", 0, kPriceRva) &&
        verified("GiftController", "丑丌丐业丐七不丕业", 0, kLastFreeRva) &&
        verified("PixelTime", "丒万丟且丑上东丂丈", 0, kPixelTimeRva) &&
        verified("GameObject", ".ctor", 1, kGoCtorRva, "UnityEngine") &&
        verified("GameObject", "SetActive", 1, kSetActiveRva, "UnityEngine") &&
        verified("GameObject", "AddComponent", 1, kAddComponentRva, "UnityEngine") &&
        verified("Transform", "SetParent", 2, kSetParentRva, "UnityEngine");
    if (!calls) return false;
    const bool hooks =
        g::verified_hook("GiftController", "get_ActiveGift", 0, kActiveGiftRva,
                         reinterpret_cast<void*>(&active_hook),
                         reinterpret_cast<void**>(&g_orig_active)) &&
        g::verified_hook("GiftBannerWindow", "Awake", 0, kBannerAwakeRva,
                         reinterpret_cast<void*>(&awake_hook),
                         reinterpret_cast<void**>(&g_orig_awake));
    if (!hooks) return false;
    g_get_material = g::resolve_call("UnityEngine", "Renderer", "get_material", 0);
    g_get_main_tex = g::resolve_call("UnityEngine", "Material", "get_mainTexture", 0);
    g_set_main_tex = g::resolve_call("UnityEngine", "Material", "set_mainTexture", 1);
    const bool closing = g::verified_hook("GiftAnimationCloseStateBehaviour", "OnStateExit", 3,
                                          kCloseExitRva, reinterpret_cast<void*>(&close_exit_hook),
                                          reinterpret_cast<void**>(&g_orig_close_exit),
                                          "Assets.Scripts.Gift") &&
                         g::rva_matches("", "GiftBannerWindow", "CloseBannerEndAnimtion", 0,
                                        kCloseEndRva);
    const bool model =
        g::verified_hook("AnimationGift", "丆丘丅上一丐东丘丕", 1, kPresentShowRva,
                         reinterpret_cast<void*>(&present_hook),
                         reinterpret_cast<void**>(&g_orig_present)) &&
        g::verified_hook("GiftBannerWindow", "CloseBannerEndAnimtion", 0, kCloseEndRva,
                         reinterpret_cast<void*>(&close_end_hook),
                         reinterpret_cast<void**>(&g_orig_close_end)) &&
        g::verified_hook("GiftBannerWindow", "ForceCloseAll", 0, 0x2B693E0u,
                         reinterpret_cast<void*>(&force_close_hook),
                         reinterpret_cast<void**>(&g_orig_force_close)) &&
        g::rva_matches("", "下丑东且丕丙丒业且", "丘丈丛丅丟世丁丂丝", 2, kSetActiveHelperRva);
    const bool texture =
        g_get_material.ok() && g_get_main_tex.ok() && g_set_main_tex.ok() &&
        g::verified_hook("GiftSeasonMaterialController", "丙丅丒丘业丆丈丄丌", 2, 0x30A573Cu,
                         reinterpret_cast<void*>(&season_hook),
                         reinterpret_cast<void**>(&g_orig_season));
    const bool count = g::rva_matches("", "SlotInfo", "get_CountGift", 0, kSlotCountRva) &&
                       shadowhook_hook_func_addr(
                           reinterpret_cast<void*>(base + kCountUpMoveNextRva),
                           reinterpret_cast<void*>(&count_up_hook),
                           reinterpret_cast<void**>(&g_orig_count_up)) != nullptr;
    LOGI("23.1.3-lucky: closing fix %d, chest model %d, chest texture fix %d, prize count %d",
         closing ? 1 : 0, model ? 1 : 0, texture ? 1 : 0, count ? 1 : 0);
    const bool diag = g::verified_hook("GiftController", "GetGift", 1, kGetGiftRva,
                                       reinterpret_cast<void*>(&get_gift_hook),
                                       reinterpret_cast<void**>(&g_orig_get_gift)) &&
                      g::verified_hook("GiftController", "AddReward", 1, kAddRewardRva,
                                       reinterpret_cast<void*>(&add_reward_hook),
                                       reinterpret_cast<void**>(&g_orig_add_reward));
    g::g_open_lucky_chest = &open;
    LOGI("23.1.3-lucky: armed (lobby entry, offline ActiveGift, window references;"
         " diagnostics %d)",
         diag ? 1 : 0);
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace lucky_chest_2313
