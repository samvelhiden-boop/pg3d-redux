#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) lobby coin/gem counter shows the real balance (Redux v11.3)
//
// What the device showed (2026-12-01)
// -----------------------------------
// The lobby counter (CoinsShopButton/CurrencyPanel: PGCompany.ItemCurrencyLayout
// -> ItemCurrencyUI) read 1 000 000 514 coins while the player's balance was
// 1 000 001 064 -- the value every other screen (e.g. the Lucky Chest window)
// shows and every reward writes. Restarting did not help.
//
// Why
// ---
// 23.1.3 keeps the balance in the Progress wallet (Progress.丁丞万上专上万丞丂,
// see docs/PORT_23_1_3_PROGRESSION.md). Rewards are credited through the
// Progress transaction 东丝丂丄业丕且丙丑.丄丝丄丙且丝丟上丒 (0x1B44CC0) -- Lucky
// Chest, CoinBonus, FortItemEffectFreeCoins, ... The lobby counter instead
// reads the item/offer service PGCompany.上丞丅三业丙世不丙, whose currency items
// keep their own saved amount. Online the server keeps the two in step; the
// offline game never copies Progress credits over, so the lobby number drifts
// (gems drift less only because spending happens to touch both).
//
// What this module does
// ---------------------
// 1. ItemCurrencyUI.丝万不丘下丄丄三丟(item, amount, animate) (0x3D16410), the
//    one place the counter is given its number, gets the Progress wallet's
//    coins (OfferItemType Coins = 1010) or gems (Gems = 1000) instead of the
//    stale item amount. Every other currency (event, clan, ...) is untouched.
// 2. After every Progress credit (0x1B44CC0) or spend (0x1B446A8) the active
//    counters are redrawn through their stock refresh
//    ItemCurrencyLayout.上专丅丑丘丟丙东与(false) (0x3D161A4), so the lobby follows
//    the balance live instead of only when it is rebuilt.
// Display only: no balance is written by this module.
// -----------------------------------------------------------------------------

#include <shadowhook.h>

#include <cstdint>

#include "il2cpp.h"
#include "log.h"

namespace currency_hud_2313 {
namespace detail {

constexpr uintptr_t kSetAmountRva = 0x3D16410u;     // ItemCurrencyUI.丝万不丘下丄丄三丟(item,int,bool)
constexpr uintptr_t kItemTypeRva = 0x304A8A8u;      // 三丛丐丙丈丌丈专万.专丌世三不与丕丕丟() -> OfferItemType
constexpr uintptr_t kWalletRva = 0x26FCBECu;        // Progress.与丅丟丈丕上东丟丁.万丒丗丅丆丗丗下三()
constexpr uintptr_t kCoinsRva = 0x26FA298u;         // Progress.丁丞万上专上万丞丂.丄业丛三丒丌专丈世()
constexpr uintptr_t kGemsRva = 0x26FA450u;          // Progress.丁丞万上专上万丞丂.丗丛七丝专丄业不丂()
constexpr uintptr_t kAddRva = 0x1B44CC0u;           // Progress.东丝丂丄业丕且丙丑.丄丝丄丙且丝丟上丒
constexpr uintptr_t kSpendRva = 0x1B446A8u;         // Progress.东丝丂丄业丕且丙丑.丞世丟丆丑专丝丝万
constexpr uintptr_t kLayoutRefreshRva = 0x3D161A4u; // ItemCurrencyLayout.上专丅丑丘丟丙东与(bool)
constexpr int32_t kOfferGems = 1000;
constexpr int32_t kOfferCoins = 1010;

inline uintptr_t g_base = 0u;

template <typename T>
inline T at(uintptr_t rva) {
    return reinterpret_cast<T>(g_base + rva);
}

inline bool real_balance(int32_t offer_type, int32_t* out) {
    if (offer_type != kOfferCoins && offer_type != kOfferGems) return false;
    void* wallet = at<void* (*)(void*)>(kWalletRva)(nullptr);
    if (wallet == nullptr) return false;
    using GetFn = int32_t (*)(void*, void*);
    *out = at<GetFn>(offer_type == kOfferCoins ? kCoinsRva : kGemsRva)(wallet, nullptr);
    return true;
}

// ------------------------------------------------- 1. counter amount

using SetAmountFn = void (*)(void* self, void* item, int32_t amount, bool animate, void* method);
inline SetAmountFn g_orig_set = nullptr;
inline int g_set_logs = 0;

inline void set_amount_hook(void* self, void* item, int32_t amount, bool animate, void* method) {
    if (item != nullptr) {
        const int32_t type = at<int32_t (*)(void*, void*)>(kItemTypeRva)(item, nullptr);
        int32_t real = 0;
        if (real_balance(type, &real)) {
            if (real != amount && g_set_logs < 6) {
                ++g_set_logs;
                LOGI("23.1.3-currency-hud: %s counter %d -> Progress balance %d",
                     type == kOfferCoins ? "coin" : "gem", amount, real);
            }
            amount = real;
        }
    }
    g_orig_set(self, item, amount, animate, method);
}

// ------------------------------------------------- 2. live refresh

inline void* g_find_all_ptr = nullptr;   // Resources.FindObjectsOfTypeAll(Type)
inline void* g_find_all_info = nullptr;
inline void* g_layout_type = nullptr;    // System.Type of PGCompany.ItemCurrencyLayout
inline void* g_active_ptr = nullptr;     // Behaviour.get_isActiveAndEnabled()
inline void* g_active_info = nullptr;
inline bool g_refreshing = false;

inline void refresh_counters() {
    if (g_refreshing || g_find_all_ptr == nullptr || g_layout_type == nullptr) return;
    g_refreshing = true;
    using FindFn = void* (*)(void*, void*);
    using ActiveFn = bool (*)(void*, void*);
    using RefreshFn = void (*)(void*, bool, void*);
    void* all = reinterpret_cast<FindFn>(g_find_all_ptr)(g_layout_type, g_find_all_info);
    const int32_t n = all != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(all) + 0x18) : 0;
    for (int32_t i = 0; i < n; ++i) {
        void* layout = reinterpret_cast<void**>(static_cast<char*>(all) + 0x20)[i];
        if (layout == nullptr) continue;
        if (!reinterpret_cast<ActiveFn>(g_active_ptr)(layout, g_active_info)) continue;
        at<RefreshFn>(kLayoutRefreshRva)(layout, false, nullptr);
    }
    g_refreshing = false;
}

// Register pass-through: every argument travels in its own x register, so
// declaring them as 64-bit words forwards them unchanged whatever their
// managed type (string, int, enum, nested class, bool).
using AddFn = void (*)(void*, void*, uint64_t, uint64_t, uint64_t, uint64_t, void*);
inline AddFn g_orig_add = nullptr;
inline void add_hook(void* self, void* key, uint64_t a, uint64_t b, uint64_t c, uint64_t d,
                     void* method) {
    g_orig_add(self, key, a, b, c, d, method);
    int32_t coins = -1;
    int32_t gems = -1;
    real_balance(kOfferCoins, &coins);
    real_balance(kOfferGems, &gems);
    LOGI("23.1.3-currency: added %d of '%s'; coins %d, gems %d", static_cast<int>(a),
         key != nullptr ? il2cpp::to_utf8(key, 32).c_str() : "?", coins, gems);
    refresh_counters();
}

using SpendFn = bool (*)(void*, void*, uint64_t, uint64_t, void*);
inline SpendFn g_orig_spend = nullptr;
inline bool spend_hook(void* self, void* key, uint64_t a, uint64_t b, void* method) {
    const bool ok = g_orig_spend(self, key, a, b, method);
    if (ok) {
        LOGI("23.1.3-currency: spent %d of '%s'", static_cast<int>(a),
             key != nullptr ? il2cpp::to_utf8(key, 32).c_str() : "?");
        refresh_counters();
    }
    return ok;
}

// ------------------------------------------------------------- install

inline bool same(void* info, uintptr_t rva) {
    return info != nullptr && il2cpp::method_pointer(info) == reinterpret_cast<void*>(g_base + rva);
}

inline bool hook_at(uintptr_t rva, void* hook, void** orig) {
    return shadowhook_hook_func_addr(reinterpret_cast<void*>(g_base + rva), hook, orig) != nullptr;
}

inline bool install(uintptr_t base) {
    if (base == 0u) return false;
    g_base = base;
    // Every address is checked against the method the runtime names for it.
    const bool verified =
        same(il2cpp::find_method_info("PGCompany", "ItemCurrencyUI", "丝万不丘下丄丄三丟", 3),
             kSetAmountRva) &&
        same(il2cpp::find_method_info("PGCompany", "ItemCurrencyLayout", "上专丅丑丘丟丙东与", 1),
             kLayoutRefreshRva) &&
        same(il2cpp::find_method_info("Progress", "与丅丟丈丕上东丟丁", "万丒丗丅丆丗丗下三", 0),
             kWalletRva) &&
        same(il2cpp::find_method_info("Progress", "丁丞万上专上万丞丂", "丄业丛三丒丌专丈世", 0), kCoinsRva) &&
        same(il2cpp::find_method_info("Progress", "丁丞万上专上万丞丂", "丗丛七丝专丄业不丂", 0), kGemsRva) &&
        same(il2cpp::find_method_info("Progress", "东丝丂丄业丕且丙丑", "丄丝丄丙且丝丟上丒", 5), kAddRva) &&
        same(il2cpp::find_method_info("Progress", "东丝丂丄业丕且丙丑", "丞世丟丆丑专丝丝万", 3), kSpendRva);
    if (!verified) {
        LOGE("23.1.3-currency-hud: method addresses do not match this build; not installed");
        return false;
    }
    void* find_all = il2cpp::find_method_info("UnityEngine", "Resources", "FindObjectsOfTypeAll", 1);
    void* active = il2cpp::find_method_info("UnityEngine", "Behaviour", "get_isActiveAndEnabled", 0);
    void* layout_class = il2cpp::find_class("PGCompany", "ItemCurrencyLayout");
    if (find_all != nullptr && active != nullptr && layout_class != nullptr &&
        il2cpp::class_get_type != nullptr && il2cpp::type_get_object != nullptr) {
        g_find_all_ptr = il2cpp::method_pointer(find_all);
        g_find_all_info = find_all;
        g_active_ptr = il2cpp::method_pointer(active);
        g_active_info = active;
        g_layout_type = il2cpp::type_get_object(il2cpp::class_get_type(layout_class));
    }
    if (!hook_at(kSetAmountRva, reinterpret_cast<void*>(&set_amount_hook),
                 reinterpret_cast<void**>(&g_orig_set))) {
        LOGE("23.1.3-currency-hud: counter hook failed");
        return false;
    }
    const bool live = g_layout_type != nullptr &&
                      hook_at(kAddRva, reinterpret_cast<void*>(&add_hook),
                              reinterpret_cast<void**>(&g_orig_add)) &&
                      hook_at(kSpendRva, reinterpret_cast<void*>(&spend_hook),
                              reinterpret_cast<void**>(&g_orig_spend));
    LOGI("23.1.3-currency-hud: armed (lobby counter shows the Progress balance; live refresh %d)",
         live ? 1 : 0);
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace currency_hud_2313
