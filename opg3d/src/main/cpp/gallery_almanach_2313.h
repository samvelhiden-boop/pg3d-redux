#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) Gallery (Almanach) in offline mode (Redux v10.5 - v10.8)
//
// What the device showed (v10.8 diagnostics, 2026-11-29)
// --------------------------------------------------------
//   * The Gallery data is NOT missing: ConfigSystem.GetText(Collections = 49)
//     returns the game's own embedded document ({"c":[{"t":"starter",...},
//     {"t":"dater",...},{"t":"campaign",...},...]}). Nothing is authored here.
//   * No Gallery entry object exists in the running offline game at all:
//     Resources.FindObjectsOfTypeAll finds 0 AlmanachLobbyButton, 0
//     GoToAlmanachButton and 0 GoToAlmanachItemButton objects, and neither the
//     online lobby (Lobby_New/Holder/OnlineMode: Armory, Store, Lottery, Set,
//     CardRoulette ...) nor the offline layout (OfflineLobbyButtons) nor the
//     Armory holds one. The v10.6/v10.7 idea of re-showing a hidden lobby
//     button therefore had nothing to show.
//   * The only code that opens the Gallery is
//     BannerWindowController.ForceShowBanner(BannerWindowType 41, null,
//     <0xF8-byte struct, zeroed>) (RVA 0x3DE2DD4), called by exactly three
//     sites: AlmanachLobbyButton.GoToAlmanach 0x1E2A6D8, its deferred lambda
//     0x1E2A82C and GoToAlmanachButton.GoToAlmanach 0x436D0FC (full-image BL
//     scan). The controller instance is its class's static slot +8.
//
// What this module does
// ---------------------
// 1. Entry points (v10.5, kept): the stock Gallery entry methods read the
//    offline flag (static bool +0x700 of 丙一业三丅万丂丙丞) and bail out; each
//    is hooked and runs with the flag held off for the call only:
//      AlmanachLobbyButton.丝万不丘下丄丄三丟()   0x1E2A1AC
//      AlmanachLobbyButton.GoToAlmanach()       0x1E2A4C4
//      GoToAlmanachButton.GoToAlmanach()        0x436CE6C
//      GoToAlmanachItemButton.OnClick()         0x436D12C
// 2. Lobby entry (v10.8): after NewLobbyUI.上专丅丑丘丟丙东与 (0x4A7CD18) builds
//    the offline lobby, the offline layout's Armory button is cloned once with
//    the game's own instantiate helper (下丑东且丕丙丒业且.世东丛丅丟丘丗不不
//    0x4CA1DF0, the call NewLobbyUI itself uses for the offline layout),
//    named BtnGallery_Redux and labelled "Gallery" (Localize components on the
//    clone are disabled so they do not put the Armory text back).
//    NewLobbyUI.LobbyButtonClicked(LobbyButton) (0x4A791BC) is hooked: a
//    click on the clone opens the Gallery through the call above, with the
//    offline flag held off; every other button runs the stock method.
// 3. Lobby customization (v10.9): a second clone, "Lobby", one slot above
//    Gallery, runs NewLobbyUI.GoToCraft (0x4A7DFE0) -- the stock entry for
//    LobbyButton type Craft (24), which opens Lobby Craft through
//    MainMenuController (Bundles / Buildings / Pet House / Decorations /
//    Background). No 23.1.3 lobby layout, offline or online, carries a
//    type-24 button (device census: online BtnSet is EventRoulette, type 3).
//    Known limit: item icons and 3D models come from lobby-item asset
//    bundles that were never downloaded to the device and are not in the
//    APK, so cards show no picture and buildings do not appear in preview.
//
// Diagnostics (read-only)
// -----------------------
//   * ConfigSystem.GetText(49): presence and start of the stock document
//     (through boosters_config_2313's provider hook, which returns nullptr --
//     the stock answer is never replaced);
//   * AlmanachMainUI.Show (0x1E2B848) / UpdateView (0x1E2C30C) log the
//     manager's loaded data;
//   * managed exceptions raised (il2cpp Raise 0x12CD8A8 / 0x12CD8D0) during
//     the 30 s after a Gallery entry are logged with type, message and stack.
// -----------------------------------------------------------------------------

#include <pthread.h>
#include <shadowhook.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "boosters_config_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

namespace gallery_almanach_2313 {
namespace detail {

constexpr const char* kFlagClass = "丙一业三丅万丂丙丞";
constexpr const char* kFlagField = "丛丝丕且且丘丞丌丕";  // static bool, +0x700
constexpr const char* kManagerClass = "万且丕专下不丟丟丕";
constexpr int32_t kConfigCollections = 49;  // PGCompany.ConfigId.Collections

inline uintptr_t g_base = 0u;
inline void* g_flag_field = nullptr;

inline bool offline_flag() {
    bool offline = false;
    if (g_flag_field != nullptr) il2cpp::field_static_get_value(g_flag_field, &offline);
    return offline;
}

// Runs fn with the offline flag cleared, restoring the previous value after.
template <typename Fn>
inline void with_flag_off(Fn&& fn) {
    const bool offline = offline_flag();
    if (offline) {
        bool off = false;
        il2cpp::field_static_set_value(g_flag_field, &off);
    }
    fn();
    if (offline) {
        bool on = true;
        il2cpp::field_static_set_value(g_flag_field, &on);
    }
}

// ------------------------------------------------------------ time window

inline uint64_t now_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}
inline volatile uint64_t g_watch_until_ms = 0u;
inline void arm_watch() { g_watch_until_ms = now_ms() + 30000u; }
inline bool watching() { return now_ms() < g_watch_until_ms; }

// ---------------------------------------------------- 1. entry points

struct Target {
    const char* klass;
    const char* method;
    uintptr_t rva;
};
constexpr Target kTargets[] = {
    {"AlmanachLobbyButton", "丝万不丘下丄丄三丟", 0x1E2A1ACu},
    {"AlmanachLobbyButton", "GoToAlmanach", 0x1E2A4C4u},
    {"GoToAlmanachButton", "GoToAlmanach", 0x436CE6Cu},
    {"GoToAlmanachItemButton", "OnClick", 0x436D12Cu},
};
constexpr int kTargetCount = 4;

using VoidFn = void (*)(void* self, void* method);
inline VoidFn g_orig[kTargetCount] = {nullptr, nullptr, nullptr, nullptr};
inline int g_entry_logs = 0;

inline void call_online(int index, void* self, void* method) {
    if (index != 0) arm_watch();  // a real open attempt, not the lobby redraw
    if (g_entry_logs < 40 && (index != 0 || g_entry_logs < 4)) {
        ++g_entry_logs;
        LOGI("23.1.3-gallery: %s.%s (offline flag %s for the call)", kTargets[index].klass,
             kTargets[index].method, offline_flag() ? "held off" : "already off");
    }
    with_flag_off([&] {
        if (g_orig[index] != nullptr) g_orig[index](self, method);
    });
}

inline void hook0(void* s, void* m) { call_online(0, s, m); }
inline void hook1(void* s, void* m) { call_online(1, s, m); }
inline void hook2(void* s, void* m) { call_online(2, s, m); }
inline void hook3(void* s, void* m) { call_online(3, s, m); }

// ------------------------------------------- managed helpers (Unity API)

struct Call {
    void* info = nullptr;
    void* ptr = nullptr;
    bool ok() const { return ptr != nullptr; }
};

inline Call resolve_call(const char* ns, const char* klass, const char* method, int argc) {
    Call c;
    c.info = il2cpp::find_method_info(ns, klass, method, argc);
    c.ptr = c.info != nullptr ? il2cpp::method_pointer(c.info) : nullptr;
    return c;
}

struct UnityApi {
    Call comp_go;          // Component.get_gameObject()
    Call comp_transform;   // Component.get_transform()
    Call parent;           // Transform.get_parent()
    Call in_children;      // Component.GetComponentsInChildren(Type, bool)
    Call alive;            // Object.op_Implicit(Object)
    Call get_name;         // Object.get_name()
    Call set_name;         // Object.set_name(string)
    Call set_enabled;      // Behaviour.set_enabled(bool)
    Call label_set_text;   // UILabel.set_text(string)
    bool ok() const {
        return comp_go.ok() && comp_transform.ok() && parent.ok() && in_children.ok() &&
               alive.ok() && get_name.ok() && set_name.ok() && set_enabled.ok() &&
               label_set_text.ok();
    }
};
inline UnityApi g_unity{};

using ObjFn = void* (*)(void* self, void* method);
using AliveFn = bool (*)(void* obj, void* method);
using SetObjFn = void (*)(void* self, void* value, void* method);
using SetBoolFn = void (*)(void* self, bool value, void* method);
using InChildrenFn = void* (*)(void* self, void* type, bool include_inactive, void* method);

inline void* call_obj(const Call& c, void* self) {
    return reinterpret_cast<ObjFn>(c.ptr)(self, c.info);
}
inline bool alive(void* obj) {
    return obj != nullptr && reinterpret_cast<AliveFn>(g_unity.alive.ptr)(obj, g_unity.alive.info);
}
inline std::string object_name(void* obj) {
    void* s = alive(obj) ? call_obj(g_unity.get_name, obj) : nullptr;
    return s != nullptr ? il2cpp::to_utf8(s, 48u) : std::string();
}
inline void* type_object(const char* ns, const char* klass) {
    void* k = il2cpp::find_class(ns, klass);
    return k != nullptr && il2cpp::class_get_type != nullptr && il2cpp::type_get_object != nullptr
               ? il2cpp::type_get_object(il2cpp::class_get_type(k))
               : nullptr;
}
// Managed array helpers: length at +0x18, elements from +0x20.
inline int32_t array_length(void* arr) {
    return arr != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(arr) + 0x18) : 0;
}
inline void* array_at(void* arr, int32_t i) {
    return reinterpret_cast<void**>(static_cast<char*>(arr) + 0x20)[i];
}
inline void* components_in_children(void* component, void* type) {
    return reinterpret_cast<InChildrenFn>(g_unity.in_children.ptr)(component, type, true,
                                                                    g_unity.in_children.info);
}

// ------------------------------------------------ opening the Gallery

constexpr uintptr_t kForceShowBannerRva = 0x3DE2DD4u;
constexpr int32_t kBannerAlmanach = 41;  // BannerWindowType used by all stock entries
constexpr size_t kBannerArgSize = 0xF8u;
inline void* g_banner_class = nullptr;
inline int g_open_logs = 0;
// Set by lucky_chest_2313 (v11.1): opens the Lucky Chest for the lobby button.
inline void (*g_open_lucky_chest)() = nullptr;

// Same call the stock GoToAlmanach makes: ForceShowBanner(41, null, zeroed).
inline bool open_gallery() {
    if (g_banner_class == nullptr) return false;
    void* statics = *reinterpret_cast<void**>(static_cast<char*>(g_banner_class) + 0xB8);
    void* controller =
        statics != nullptr ? *reinterpret_cast<void**>(static_cast<char*>(statics) + 8) : nullptr;
    if (controller == nullptr) {
        LOGW("23.1.3-gallery: open: no BannerWindowController instance");
        return false;
    }
    alignas(16) unsigned char arg[kBannerArgSize];
    std::memset(arg, 0, sizeof(arg));
    using ShowFn = void (*)(void* self, int32_t type, void* text, void* arg, void* method);
    arm_watch();
    with_flag_off([&] {
        reinterpret_cast<ShowFn>(g_base + kForceShowBannerRva)(controller, kBannerAlmanach,
                                                              nullptr, arg, nullptr);
    });
    if (g_open_logs < 20) {
        ++g_open_logs;
        LOGI("23.1.3-gallery: open: ForceShowBanner(Almanach) called from the lobby button");
    }
    return true;
}

// ------------------------------------------------- 2. lobby entry button

constexpr uintptr_t kLobbyLayoutRva = 0x4A7CD18u;   // NewLobbyUI.上专丅丑丘丟丙东与
constexpr const char* kLobbyLayoutMethod = "上专丅丑丘丟丙东与";
constexpr uintptr_t kLobbyClickRva = 0x4A791BCu;    // NewLobbyUI.LobbyButtonClicked
constexpr uintptr_t kInstantiateRva = 0x4CA1DF0u;   // 下丑东且丕丙丒业且.世东丛丅丟丘丗不不
constexpr const char* kInstantiateClass = "下丑东且丕丙丒业且";
constexpr const char* kInstantiateMethod = "世东丛丅丟丘丗不不";
constexpr const char* kOfflineLayoutField = "下丙不丕丙与丂丌业";  // NewLobbyUI +0x50
// Extra offline-lobby buttons, stacked above Store with the Armory -> Store
// spacing: slot 1 = Gallery, slot 2 = Lobby (lobby customization, v10.9).
// v11.0: each clone shows the game's own icon for its feature instead of the
// Armory one. The Armory clone's picture is every "Icon_Holder" UISprite
// (icon_lobby_armory / _bw in LobbyIconAtlas_v2, which has no Gallery or Lobby
// Craft icon); those sprites are switched to the named atlas and sprite, both
// found on device in the stock atlases. icon_scale resizes the Icon_Holder
// widget relative to the Armory icon: craft_bundles_icon has no transparent
// border, so at the same widget size it looks larger than the padded Armory
// and Gallery icons (checked on device).
struct ExtraButton {
    const char* name;
    const char* text;
    int slot;
    const char* icon_atlas;
    const char* icon_sprite;
    float icon_scale;
};
constexpr ExtraButton kGalleryButton{"BtnGallery_Redux", "Gallery", 1, "LobbyIconsAtlas",
                                     "almanach_icon", 1.0f};
constexpr ExtraButton kLobbyCraftButton{"BtnLobbyCraft_Redux", "Lobby", 2, "LobbyIconsAtlas",
                                        "craft_bundles_icon", 0.7f};
constexpr ExtraButton kLuckyButton{"BtnLuckyChest_Redux", "Lucky Chest", 3, "LobbyIconAtlas_v2",
                                   "icon_lobby_chestlottery", 1.0f};
constexpr ExtraButton kExtraButtons[] = {kGalleryButton, kLobbyCraftButton, kLuckyButton};
constexpr int32_t kLobbyButtonArmory = 1;  // LobbyButton.丞丛丞业丂丗丁丗丒.Armory
constexpr int32_t kLobbyButtonStore = 2;   // LobbyButton.丞丛丞业丂丗丁丗丒.MainStore

struct Vec3 {
    float x, y, z;
};
inline Call g_get_local_pos{};  // Transform.get_localPosition()
inline Call g_set_local_pos{};  // Transform.set_localPosition(Vector3)
inline Vec3 get_local_position(void* transform) {
    using Fn = Vec3 (*)(void* self, void* method);
    return reinterpret_cast<Fn>(g_get_local_pos.ptr)(transform, g_get_local_pos.info);
}
inline void set_local_position(void* transform, Vec3 v) {
    using Fn = void (*)(void* self, Vec3 value, void* method);
    reinterpret_cast<Fn>(g_set_local_pos.ptr)(transform, v, g_set_local_pos.info);
}

inline VoidFn g_orig_layout = nullptr;
using ClickFn = void (*)(void* self, void* button, void* method);
inline ClickFn g_orig_click = nullptr;
inline void* g_offline_layout_field = nullptr;
inline void* g_button_type_field = nullptr;  // LobbyButton._buttonType
inline void* g_lobby_button_type = nullptr;
inline void* g_label_type = nullptr;
inline void* g_behaviour_type = nullptr;
inline int g_layout_logs = 0;

inline int32_t button_type(void* lobby_button) {
    int32_t t = -1;
    if (lobby_button != nullptr && g_button_type_field != nullptr) {
        il2cpp::field_get_value(lobby_button, g_button_type_field, &t);
    }
    return t;
}

// Relabels the clone: every UILabel gets the button text; Localize* behaviours
// are disabled first so they do not restore the Armory caption.
inline int relabel(void* clone_transform, const char* caption) {
    int localize = 0;
    void* behaviours = components_in_children(clone_transform, g_behaviour_type);
    for (int32_t i = 0; i < array_length(behaviours); ++i) {
        void* b = array_at(behaviours, i);
        const char* cls = b != nullptr ? il2cpp::class_get_name(il2cpp::object_get_class(b)) : nullptr;
        if (cls != nullptr && std::strncmp(cls, "Localize", 8) == 0) {
            reinterpret_cast<SetBoolFn>(g_unity.set_enabled.ptr)(b, false, g_unity.set_enabled.info);
            ++localize;
        }
    }
    int labels = 0;
    void* text = il2cpp::string_new(caption);
    void* arr = components_in_children(clone_transform, g_label_type);
    for (int32_t i = 0; i < array_length(arr); ++i) {
        void* label = array_at(arr, i);
        if (!alive(label)) continue;
        reinterpret_cast<SetObjFn>(g_unity.label_set_text.ptr)(label, text,
                                                               g_unity.label_set_text.info);
        ++labels;
    }
    return labels * 100 + localize;
}

// Icon swap (see ExtraButton). Returns the number of sprites changed; 0 when
// the atlas or sprite is not loaded, in which case the Armory icon stays.
inline Call g_find_all{};      // Resources.FindObjectsOfTypeAll(Type)
inline Call g_sprite_set_atlas{};  // UISprite.set_atlas(UIAtlas)
inline Call g_sprite_set_name{};   // UISprite.set_spriteName(string)
inline Call g_atlas_get_sprite{};  // UIAtlas.GetSprite(string)
inline Call g_widget_width{};     // UIWidget.get_width()
inline Call g_widget_height{};    // UIWidget.get_height()
inline Call g_widget_set_dims{};  // UIWidget.SetDimensions(int, int)
inline void* g_sprite_type = nullptr;
inline void* g_atlas_type = nullptr;

inline void* find_atlas(const char* name) {
    using FindAllFn = void* (*)(void* type, void* method);
    void* atlases = reinterpret_cast<FindAllFn>(g_find_all.ptr)(g_atlas_type, g_find_all.info);
    for (int32_t i = 0; i < array_length(atlases); ++i) {
        void* at = array_at(atlases, i);
        if (alive(at) && object_name(at) == name) return at;
    }
    return nullptr;
}

inline int set_icon(void* clone_transform, const ExtraButton& spec) {
    if (!g_find_all.ok() || !g_sprite_set_atlas.ok() || !g_sprite_set_name.ok() ||
        !g_atlas_get_sprite.ok() || g_sprite_type == nullptr || g_atlas_type == nullptr) {
        return 0;
    }
    void* atlas = find_atlas(spec.icon_atlas);
    if (atlas == nullptr) return 0;
    void* sprite_name = il2cpp::string_new(spec.icon_sprite);
    using GetSpriteFn = void* (*)(void* atlas, void* name, void* method);
    if (reinterpret_cast<GetSpriteFn>(g_atlas_get_sprite.ptr)(atlas, sprite_name,
                                                              g_atlas_get_sprite.info) == nullptr) {
        return 0;
    }
    int changed = 0;
    void* sprites = components_in_children(clone_transform, g_sprite_type);
    for (int32_t i = 0; i < array_length(sprites); ++i) {
        void* s = array_at(sprites, i);
        if (!alive(s) || object_name(call_obj(g_unity.comp_go, s)) != "Icon_Holder") continue;
        // Keep the Armory icon's on-screen size: the new sprite may resize
        // the widget to its own pixel size.
        using IntGetFn = int32_t (*)(void* self, void* method);
        using DimFn = void (*)(void* self, int32_t w, int32_t h, void* method);
        const int32_t w = g_widget_width.ok() ? reinterpret_cast<IntGetFn>(g_widget_width.ptr)(
                                                    s, g_widget_width.info)
                                              : 0;
        const int32_t h = g_widget_height.ok() ? reinterpret_cast<IntGetFn>(g_widget_height.ptr)(
                                                     s, g_widget_height.info)
                                               : 0;
        reinterpret_cast<SetObjFn>(g_sprite_set_atlas.ptr)(s, atlas, g_sprite_set_atlas.info);
        reinterpret_cast<SetObjFn>(g_sprite_set_name.ptr)(s, sprite_name, g_sprite_set_name.info);
        if (w > 0 && h > 0 && g_widget_set_dims.ok()) {
            reinterpret_cast<DimFn>(g_widget_set_dims.ptr)(
                s, static_cast<int32_t>(static_cast<float>(w) * spec.icon_scale),
                static_cast<int32_t>(static_cast<float>(h) * spec.icon_scale),
                g_widget_set_dims.info);
        }
        ++changed;
    }
    return changed;
}

// Returns nullptr on success, else a reason for the log.
inline const char* add_extra_button(void* lobby, const ExtraButton& spec, bool* added) {
    *added = false;
    void* layout = nullptr;
    il2cpp::field_get_value(lobby, g_offline_layout_field, &layout);
    if (!alive(layout)) return "no offline lobby layout";
    // The layout is a GameObject; component searches start from its transform.
    using GoTransformFn = void* (*)(void* go, void* method);
    static Call go_transform = resolve_call("UnityEngine", "GameObject", "get_transform", 0);
    if (!go_transform.ok()) return "GameObject.get_transform missing";
    void* layout_t = reinterpret_cast<GoTransformFn>(go_transform.ptr)(layout, go_transform.info);
    void* buttons = components_in_children(layout_t, g_lobby_button_type);
    void* armory = nullptr;
    void* store = nullptr;
    for (int32_t i = 0; i < array_length(buttons); ++i) {
        void* b = array_at(buttons, i);
        if (!alive(b)) continue;
        if (object_name(call_obj(g_unity.comp_go, b)) == spec.name) return nullptr;  // present
        if (armory == nullptr && button_type(b) == kLobbyButtonArmory) armory = b;
        if (store == nullptr && button_type(b) == kLobbyButtonStore) store = b;
    }
    if (armory == nullptr) return "no Armory button in the offline layout";
    if (store == nullptr) return "no Store button in the offline layout";
    void* armory_go = call_obj(g_unity.comp_go, armory);
    void* parent = call_obj(g_unity.parent, call_obj(g_unity.comp_transform, armory));
    using InstantiateFn = void* (*)(void* prefab, void* parent, bool keep, uint64_t nullable,
                                    void* method);
    void* clone = reinterpret_cast<InstantiateFn>(g_base + kInstantiateRva)(armory_go, parent, true,
                                                                            0u, nullptr);
    if (!alive(clone)) return "instantiate returned null";
    reinterpret_cast<SetObjFn>(g_unity.set_name.ptr)(clone, il2cpp::string_new(spec.name),
                                                     g_unity.set_name.info);
    // The clone lands on the Armory button; move it spec.slot slots past
    // Store, using the Armory -> Store spacing of the stock layout.
    const Vec3 a = get_local_position(call_obj(g_unity.comp_transform, armory));
    const Vec3 s = get_local_position(call_obj(g_unity.comp_transform, store));
    const float k = static_cast<float>(spec.slot);
    const Vec3 g{s.x + k * (s.x - a.x), s.y + k * (s.y - a.y), s.z + k * (s.z - a.z)};
    set_local_position(reinterpret_cast<GoTransformFn>(go_transform.ptr)(clone, go_transform.info),
                       g);
    void* clone_t = reinterpret_cast<GoTransformFn>(go_transform.ptr)(clone, go_transform.info);
    const int relabelled = relabel(clone_t, spec.text);
    const int icons = set_icon(clone_t, spec);
    *added = true;
    LOGI("23.1.3-gallery: lobby: %s button added %d slot(s) above '%s' at (%.1f, %.1f) [Armory"
         " (%.1f, %.1f)] (%d label(s), %d Localize component(s) disabled, icon %s/%s on %d"
         " sprite(s))",
         spec.text, spec.slot, object_name(call_obj(g_unity.comp_go, store)).c_str(), g.x, g.y,
         a.x, a.y, relabelled / 100, relabelled % 100, spec.icon_atlas, spec.icon_sprite, icons);
    return nullptr;
}

inline void lobby_layout_hook(void* self, void* method) {
    if (g_orig_layout != nullptr) g_orig_layout(self, method);
    if (self == nullptr || !offline_flag()) return;
    for (const ExtraButton& spec : kExtraButtons) {
        bool added = false;
        const char* failure = add_extra_button(self, spec, &added);
        if (failure != nullptr && g_layout_logs < 12) {
            ++g_layout_logs;
            LOGW("23.1.3-gallery: lobby: %s button not added (%s)", spec.text, failure);
        }
    }
}

// Lobby customization (Lobby Craft): NewLobbyUI.GoToCraft (0x4A7DFE0) is the
// stock entry for LobbyButton type Craft (24), which no offline or online
// lobby layout of 23.1.3 carries. It is run for the Lobby button with the
// offline flag held off.
constexpr uintptr_t kGoToCraftRva = 0x4A7DFE0u;
inline int g_craft_logs = 0;

inline void open_lobby_craft(void* lobby) {
    if (g_craft_logs < 20) {
        ++g_craft_logs;
        LOGI("23.1.3-gallery: open: NewLobbyUI.GoToCraft (lobby customization) from the Lobby"
             " button");
    }
    arm_watch();
    with_flag_off([&] { reinterpret_cast<VoidFn>(g_base + kGoToCraftRva)(lobby, nullptr); });
}

inline void lobby_click_hook(void* self, void* button, void* method) {
    const std::string name =
        alive(button) ? object_name(call_obj(g_unity.comp_go, button)) : std::string();
    if (name == kGalleryButton.name) {
        if (open_gallery()) return;
        LOGW("23.1.3-gallery: open failed; click ignored");
        return;
    }
    if (name == kLuckyButton.name) {
        if (g_open_lucky_chest != nullptr) g_open_lucky_chest();
        return;
    }
    if (name == kLobbyCraftButton.name) {
        open_lobby_craft(self);
        return;
    }
    if (g_orig_click != nullptr) g_orig_click(self, button, method);
}

// --------------------------------------------- diagnostics (read-only)

inline int g_config_logs = 0;
// boosters_config_2313::g_config_provider; never replaces the stock answer.
inline void* observe_config(int32_t config_id, void* stock) {
    if (config_id != kConfigCollections || g_config_logs >= 3) return nullptr;
    ++g_config_logs;
    const int32_t len = stock != nullptr && il2cpp::string_length != nullptr
                            ? il2cpp::string_length(stock)
                            : -1;
    LOGI("23.1.3-gallery: Collections config (stock, unchanged): length=%d starts '%s'", len,
         stock != nullptr ? il2cpp::to_utf8(stock, 120u).c_str() : "<null>");
    return nullptr;
}

inline int list_count(void* list) {
    return list != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(list) + 0x18) : -1;
}

inline void* manager_static(const char* field) {
    void* klass = il2cpp::find_class("", kManagerClass);
    void* f = klass != nullptr ? il2cpp::class_get_field_from_name(klass, field) : nullptr;
    void* value = nullptr;
    if (f != nullptr) il2cpp::field_static_get_value(f, &value);
    return value;
}

inline void log_snapshot(const char* when) {
    void* weapons = manager_static("丑丏专丒丙万丅东下");         // +0x48 List<weapon>
    void* sets = manager_static("丗万一专丕一丂一世");            // +0x50 List<AlmanachWeaponSet>
    void* steps = manager_static("丐丂丐不丕丐丟万三");            // +0x58 List<CollectWeaponsStep>
    void* data = manager_static("丟三一丄丈丒三丈丞");             // +0x70 AlmanachDataContainer
    char container[160] = "<null>";
    if (data != nullptr) {
        auto* d = static_cast<char*>(data);
        std::snprintf(container, sizeof(container),
                      "sets(c)=%d prices(a)=%s steps(r)=%d migration(m)=%d",
                      list_count(*reinterpret_cast<void**>(d + 0x10)),
                      *reinterpret_cast<void**>(d + 0x18) != nullptr ? "present" : "null",
                      list_count(*reinterpret_cast<void**>(d + 0x20)),
                      list_count(*reinterpret_cast<void**>(d + 0x28)));
    }
    LOGI("23.1.3-gallery: %s: weapons=%d sets=%d steps=%d container: %s", when,
         list_count(weapons), list_count(sets), list_count(steps), container);
}

inline VoidFn g_orig_show = nullptr;
inline VoidFn g_orig_update = nullptr;
inline int g_show_logs = 0;
inline int g_update_logs = 0;

inline void show_hook(void* self, void* method) {
    arm_watch();
    if (g_orig_show != nullptr) g_orig_show(self, method);
    if (g_show_logs < 10) {
        ++g_show_logs;
        log_snapshot("AlmanachMainUI.Show");
    }
}
inline void update_hook(void* self, void* method) {
    if (g_orig_update != nullptr) g_orig_update(self, method);
    if (g_update_logs < 6) {
        ++g_update_logs;
        log_snapshot("AlmanachMainUI.UpdateView");
    }
}

constexpr uintptr_t kRaiseRva = 0x12CD8A8u;
constexpr uintptr_t kRaise2Rva = 0x12CD8D0u;
constexpr uint32_t kRaisePrologue = 0xA9BF7BF3u;
using RaiseFn = void (*)(void* ex, void* method);
inline RaiseFn g_orig_raise = nullptr;
inline RaiseFn g_orig_raise2 = nullptr;
inline int g_raise_logs = 0;

__attribute__((noinline)) inline std::string stack_rvas() {
    std::string out;
    pthread_attr_t attr;
    if (g_base == 0u || pthread_getattr_np(pthread_self(), &attr) != 0) return out;
    void* lo = nullptr;
    size_t size = 0;
    pthread_attr_getstack(&attr, &lo, &size);
    pthread_attr_destroy(&attr);
    const uintptr_t hi = reinterpret_cast<uintptr_t>(lo) + size;
    auto* p = static_cast<uintptr_t*>(__builtin_frame_address(0));
    int hits = 0;
    for (int i = 0; i < 4096 && hits < 20; ++i, ++p) {
        if (reinterpret_cast<uintptr_t>(p + 1) > hi) break;
        const uintptr_t v = *p & 0x0000FFFFFFFFFFFFull;
        if (v < g_base + 0x1000u || v >= g_base + 0x6000000u || (v & 3u) != 0u) continue;
        const uint32_t prev = *reinterpret_cast<const uint32_t*>(v - 4u);
        if ((prev & 0xFC000000u) != 0x94000000u && (prev & 0xFFFFFC1Fu) != 0xD63F0000u) continue;
        char buf[24];
        std::snprintf(buf, sizeof(buf), " 0x%" PRIxPTR, v - g_base);
        out += buf;
        ++hits;
    }
    return out;
}

inline void log_raise(void* ex, const char* which) {
    if (!watching() || g_raise_logs >= 40 || ex == nullptr) return;
    ++g_raise_logs;
    void* klass = *reinterpret_cast<void**>(ex);
    const char* name =
        klass != nullptr ? *reinterpret_cast<const char**>(static_cast<char*>(klass) + 0x10) : nullptr;
    void* msg = *reinterpret_cast<void**>(static_cast<char*>(ex) + 0x18);
    LOGW("23.1.3-gallery: %s %s msg='%s' stack:%s", which, name != nullptr ? name : "?",
         msg != nullptr ? il2cpp::to_utf8(msg, 160u).c_str() : "", stack_rvas().c_str());
}

__attribute__((noinline)) inline void raise_hook(void* ex, void* method) {
    log_raise(ex, "EXCEPTION");
    [[clang::musttail]] return g_orig_raise(ex, method);
}
__attribute__((noinline)) inline void raise2_hook(void* ex, void* method) {
    log_raise(ex, "EXCEPTION(raw)");
    [[clang::musttail]] return g_orig_raise2(ex, method);
}

// ------------------------------------------------------------- install

inline bool rva_matches(const char* ns, const char* klass, const char* method, int argc,
                        uintptr_t rva) {
    void* info = il2cpp::find_method_info(ns, klass, method, argc);
    void* ptr = info != nullptr ? il2cpp::method_pointer(info) : nullptr;
    if (ptr != reinterpret_cast<void*>(g_base + rva)) {
        LOGE("23.1.3-gallery: %s.%s/%d resolved to %p, expected %p; skipped", klass, method, argc,
             ptr, reinterpret_cast<void*>(g_base + rva));
        return false;
    }
    return true;
}

inline bool verified_hook(const char* klass, const char* method, int argc, uintptr_t rva,
                          void* hook, void** orig, const char* ns = "") {
    return rva_matches(ns, klass, method, argc, rva) &&
           hook::install({ns, klass, method, argc}, hook, orig, true);
}

inline bool install_lobby_entry() {
    g_unity.comp_go = resolve_call("UnityEngine", "Component", "get_gameObject", 0);
    g_unity.comp_transform = resolve_call("UnityEngine", "Component", "get_transform", 0);
    g_unity.parent = resolve_call("UnityEngine", "Transform", "get_parent", 0);
    g_unity.in_children = resolve_call("UnityEngine", "Component", "GetComponentsInChildren", 2);
    g_unity.alive = resolve_call("UnityEngine", "Object", "op_Implicit", 1);
    g_unity.get_name = resolve_call("UnityEngine", "Object", "get_name", 0);
    g_unity.set_name = resolve_call("UnityEngine", "Object", "set_name", 1);
    g_unity.set_enabled = resolve_call("UnityEngine", "Behaviour", "set_enabled", 1);
    g_unity.label_set_text = resolve_call("", "UILabel", "set_text", 1);
    g_find_all = resolve_call("UnityEngine", "Resources", "FindObjectsOfTypeAll", 1);
    g_sprite_set_atlas = resolve_call("", "UISprite", "set_atlas", 1);
    g_sprite_set_name = resolve_call("", "UISprite", "set_spriteName", 1);
    g_atlas_get_sprite = resolve_call("", "UIAtlas", "GetSprite", 1);
    g_widget_width = resolve_call("", "UIWidget", "get_width", 0);
    g_widget_height = resolve_call("", "UIWidget", "get_height", 0);
    g_widget_set_dims = resolve_call("", "UIWidget", "SetDimensions", 2);
    g_sprite_type = type_object("", "UISprite");
    g_atlas_type = type_object("", "UIAtlas");
    g_get_local_pos = resolve_call("UnityEngine", "Transform", "get_localPosition", 0);
    g_set_local_pos = resolve_call("UnityEngine", "Transform", "set_localPosition", 1);
    void* lobby_class = il2cpp::find_class("", "NewLobbyUI");
    g_offline_layout_field = lobby_class != nullptr ? il2cpp::class_get_field_from_name(
                                                          lobby_class, kOfflineLayoutField)
                                                    : nullptr;
    void* button_class = il2cpp::find_class("", "LobbyButton");
    g_button_type_field = button_class != nullptr
                              ? il2cpp::class_get_field_from_name(button_class, "_buttonType")
                              : nullptr;
    g_lobby_button_type = type_object("", "LobbyButton");
    g_label_type = type_object("", "UILabel");
    g_behaviour_type = type_object("UnityEngine", "Behaviour");
    g_banner_class = il2cpp::find_class("", "BannerWindowController");
    if (!g_unity.ok() || !g_get_local_pos.ok() || !g_set_local_pos.ok() ||
        g_offline_layout_field == nullptr || g_button_type_field == nullptr ||
        g_lobby_button_type == nullptr || g_label_type == nullptr || g_behaviour_type == nullptr ||
        g_banner_class == nullptr || il2cpp::string_new == nullptr ||
        il2cpp::class_get_name == nullptr) {
        LOGE("23.1.3-gallery: lobby entry: Unity/game API incomplete (unity=%d layout=%d"
             " type=%d banner=%d); not installed",
             g_unity.ok() ? 1 : 0, g_offline_layout_field != nullptr ? 1 : 0,
             g_button_type_field != nullptr ? 1 : 0, g_banner_class != nullptr ? 1 : 0);
        return false;
    }
    if (!rva_matches("", "BannerWindowController", "ForceShowBanner", 3, kForceShowBannerRva) ||
        !rva_matches("", kInstantiateClass, kInstantiateMethod, 4, kInstantiateRva) ||
        !rva_matches("", "NewLobbyUI", "GoToCraft", 0, kGoToCraftRva)) {
        return false;
    }
    return verified_hook("NewLobbyUI", kLobbyLayoutMethod, 0, kLobbyLayoutRva,
                         reinterpret_cast<void*>(&lobby_layout_hook),
                         reinterpret_cast<void**>(&g_orig_layout)) &&
           verified_hook("NewLobbyUI", "LobbyButtonClicked", 1, kLobbyClickRva,
                         reinterpret_cast<void*>(&lobby_click_hook),
                         reinterpret_cast<void**>(&g_orig_click));
}

inline bool install(uintptr_t base) {
    if (base == 0u) return false;
    g_base = base;
    void* flag_class = il2cpp::find_class("", kFlagClass);
    g_flag_field = flag_class != nullptr && il2cpp::class_get_field_from_name != nullptr
                       ? il2cpp::class_get_field_from_name(flag_class, kFlagField)
                       : nullptr;
    if (g_flag_field == nullptr || il2cpp::field_static_get_value == nullptr ||
        il2cpp::field_static_set_value == nullptr || il2cpp::field_get_value == nullptr) {
        LOGE("23.1.3-gallery: offline flag %s.%s not found; nothing patched", kFlagClass,
             kFlagField);
        return false;
    }

    void* hooks[kTargetCount] = {reinterpret_cast<void*>(&hook0), reinterpret_cast<void*>(&hook1),
                                 reinterpret_cast<void*>(&hook2), reinterpret_cast<void*>(&hook3)};
    int entries = 0;
    for (int i = 0; i < kTargetCount; ++i) {
        if (verified_hook(kTargets[i].klass, kTargets[i].method, 0, kTargets[i].rva, hooks[i],
                          reinterpret_cast<void**>(&g_orig[i]))) {
            ++entries;
        }
    }
    const bool lobby = install_lobby_entry();

    const bool config = boosters_config_2313::detail::g_orig != nullptr;
    if (config) boosters_config_2313::g_config_provider = &observe_config;
    int diag = 0;
    diag += verified_hook("AlmanachMainUI", "Show", 0, 0x1E2B848u,
                          reinterpret_cast<void*>(&show_hook),
                          reinterpret_cast<void**>(&g_orig_show))
                ? 1
                : 0;
    diag += verified_hook("AlmanachMainUI", "UpdateView", 0, 0x1E2C30Cu,
                          reinterpret_cast<void*>(&update_hook),
                          reinterpret_cast<void**>(&g_orig_update))
                ? 1
                : 0;
    const struct {
        uintptr_t rva;
        void* hook;
        RaiseFn* orig;
    } raises[] = {{kRaiseRva, reinterpret_cast<void*>(&raise_hook), &g_orig_raise},
                  {kRaise2Rva, reinterpret_cast<void*>(&raise2_hook), &g_orig_raise2}};
    for (const auto& r : raises) {
        void* addr = reinterpret_cast<void*>(base + r.rva);
        if (*reinterpret_cast<const uint32_t*>(addr) != kRaisePrologue) continue;
        if (shadowhook_hook_func_addr(addr, r.hook, reinterpret_cast<void**>(r.orig)) != nullptr) {
            ++diag;
        }
    }
    LOGI("23.1.3-gallery: armed (entry points %d/4, lobby entry %d; diagnostics: config"
         " observer %d, hooks %d/4)",
         entries, lobby ? 1 : 0, config ? 1 : 0, diag);
    return entries == kTargetCount && lobby;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace gallery_almanach_2313
