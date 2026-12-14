#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) Equip button for owned wear in offline mode (Redux v8.9)
//
// Why the Equip button is missing
// -------------------------------
// The armory item panel is laid out by
//   ShopNGUIController.丝丛丕丐丝丙丂丐与(string, string, PropertiesArmoryItemContainer, ...)
// at RVA 0x3895150. BtnEquip (ShopNGUIController+0x4F0) is shown at 0x38a3544
// from a local flag ([sp+0x17c]) AND ShopNGUIController.不丐丅上丒丅且上丌() AND
// the item-valid flag. v8.8 runtime logs confirmed BtnEquip is only ever
// toggled from that one call site.
//
// In the branch for owned, not-worn wear the local flag is written at 0x38a84d4:
//
//   38a84d0: ldrb w8, [x8, #0x700]   ; 丙一业三丅万丂丙丞 offline flag (static +0x700)
//   38a84d4: eor  w8, w8, #1         ; flag = !offline
//   ...
//   38a84f4: str  w8, [sp, #0x17c]
//
// so the button is hidden whenever the game runs in its offline mode, which is
// how Redux runs it. Weapons take a different branch, which is why they still
// show the button.
//
// What this module does
// ---------------------
// Replaces that single instruction with `mov w8, #1`, i.e. the value the game
// computes online. Only this one flag changes; the other 18 offline checks in
// the method and the offline flag itself are left alone. The word at the
// address must be the expected `eor w8, w8, #1` (0x52000108), otherwise nothing
// is written (fail-closed).
// -----------------------------------------------------------------------------

#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstring>

#include "log.h"

namespace equip_offline_2313 {
namespace detail {

constexpr uintptr_t kRva = 0x38A84D4u;
constexpr uint32_t kExpected = 0x52000108u;     // eor w8, w8, #1
constexpr uint32_t kReplacement = 0x52800028u;  // mov w8, #1

inline bool write_word(uintptr_t address, uint32_t value) {
    const long page_size_raw = sysconf(_SC_PAGESIZE);
    if (page_size_raw <= 0) return false;
    const uintptr_t page_size = static_cast<uintptr_t>(page_size_raw);
    const uintptr_t page = address & ~(page_size - 1u);
    if (mprotect(reinterpret_cast<void*>(page), page_size,
                 PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        LOGE("23.1.3-equip: mprotect RWX failed: %s", std::strerror(errno));
        return false;
    }
    auto* word = reinterpret_cast<volatile uint32_t*>(address);
    *word = value;
    __builtin___clear_cache(reinterpret_cast<char*>(address),
                            reinterpret_cast<char*>(address + sizeof(uint32_t)));
    const bool written = (*word == value);
    if (mprotect(reinterpret_cast<void*>(page), page_size, PROT_READ | PROT_EXEC) != 0) {
        LOGW("23.1.3-equip: could not restore RX: %s", std::strerror(errno));
    }
    return written;
}

inline bool install(uintptr_t il2cpp_base) {
    if (il2cpp_base == 0u) return false;
    const uintptr_t address = il2cpp_base + kRva;
    const uint32_t current = *reinterpret_cast<const volatile uint32_t*>(address);
    if (current == kReplacement) {
        LOGI("23.1.3-equip: already patched");
        return true;
    }
    if (current != kExpected) {
        LOGE("23.1.3-equip: word at +0x%x is 0x%08x, expected 0x%08x; not patched",
             static_cast<unsigned>(kRva), current, kExpected);
        return false;
    }
    if (!write_word(address, kReplacement)) {
        LOGE("23.1.3-equip: patch write failed");
        return false;
    }
    LOGI("23.1.3-equip: armed (owned wear shows the Equip button in offline mode)");
    return true;
}

}  // namespace detail

inline bool install_hooks(uintptr_t il2cpp_base) {
    return detail::install(il2cpp_base);
}

}  // namespace equip_offline_2313
