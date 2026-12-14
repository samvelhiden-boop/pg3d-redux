#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) hidden weapon, wear and gadget unlock - v6, completion memory
//
// v1 granted every definition the build ships, one full stock inventory
// transaction at a time, and locked the main menu up for minutes on the first
// launch. v2 fixed the freeze by granting only definitions that no shop tab,
// craft list or event list offers, which quietly dropped every weapon the shop
// happens to sell. v3 restored the full weapon sweep behind a per-frame
// wall-clock budget.
//
// v3 did not freeze, but it was unusably slow, and the reason was its own
// pacing rather than the amount of work:
//
//   kGrantBudgetUs was 10 ms per frame, and note_grant_cost() treated *any*
//   grant costing more than that as a stall, doubling an exponential backoff
//   up to kBackoffMaxFrames = 90. A full inventory transaction always costs
//   more than 10 ms on real hardware, so the backoff saturated on the first
//   few grants and never came back down: the sweep settled at roughly one
//   weapon per 90 frames, i.e. 1.5 s each, i.e. about twenty minutes for ~800
//   weapons. The menu stayed perfectly responsive the whole time, which is
//   exactly how the defect was reported: not laggy, just insanely slow.
//
// So the budget was protecting a frame rate that was never in danger. v4 keeps
// the same mechanism and re-aims it:
//
//  1. The first pass is a bulk pass and is budgeted for throughput
//     (kBurstBudgetUs, kBurstGrantsPerFrame). Dropping the menu to ~8 fps for
//     a few seconds while the arsenal lands is the trade that was asked for.
//  2. The backoff is no longer armed by "this grant cost more than one frame".
//     It is armed only by kGrantStallUs, a genuinely pathological transaction
//     (a quarter of a second), and it is capped at kBackoffMaxFrames = 8 so it
//     can slow the sweep down without stopping it.
//  3. Later passes are re-checks over an inventory that is already full, so
//     they keep the gentle steady-state budget.
//  4. The sweep starts earlier (kWarmupFrames), so it overlaps the time the
//     player spends reading the main menu instead of starting after it.
//
// v5 extends that treatment from weapons to wear. Until now armor, masks,
// hats, boots and capes were still filtered by v2's rule "grant only what
// nothing offers", and the craft screen is exactly what that rule excludes: a
// wear piece priced at 250 gears *is* offered, by the craft list, so the sweep
// deliberately walked past it and left the player to pay. That is the same
// mistake the weapon filter made, so kGrantEveryWear now grants every wear
// definition the build ships, catalogue or not.
//
// -----------------------------------------------------------------------------
// v6: the inventory is complete, so stop working on it
// -----------------------------------------------------------------------------
//
// v5 shipped and the arsenal did fill up. What it also did, on every launch
// and on every pass, was this:
//
//   hidden-items: pass 1 complete (seen=1401 already owned=1330 wanted=8
//                 granted=0 left to the shop=63 failed=8) in 791 ms
//   hidden-items: grant did not register weapon 'Revolver' (count 0 -> 0,
//                 48623 us)
//
// and seven more like it, for Machingun, AK47, DoubleShotgun, AlienGun, m16_2,
// Uzi2 and Badcode_gun.
//
// Those eight weapons are in the player's arsenal and usable. So the premise
// the sweep is built on -- that 丙丛业丐丐七丛不丂() is the ownership oracle -- is
// not true for all of them. They are default weapons: the build hands them to
// every profile without writing an inventory record, so the owned count reads
// 0 forever, the grant transaction runs, the count still reads 0, and the
// sweep calls that a failure. It costs a real ~48 ms stock transaction each
// time, on every pass, to change nothing.
//
// v6 stops guessing and starts remembering. A definition whose grant
// transaction completes without raising the owned count is recorded once, in
// g_implicit_owned, and is never attempted again: it is reported as owned
// (which it is, from the player's point of view) instead of as a failure.
//
// Two more pieces of the same idea, because re-checking a finished inventory
// was most of the remaining cost:
//
//  - Per-type completion. A type walked end to end without a single
//    successful grant is marked done in g_type_done[] and later passes skip
//    it wholesale -- no list fetch, no per-definition owned check.
//  - The find-by-id probe runs once per session rather than once per pass.
//    (It is how the harpoon was identified; the device now answers that
//    question -- 'HarpoonGun_1' exists and reads owned 1 -- so the probe has
//    served its purpose and only needs to confirm it once.)
//
// Taken together, a complete inventory now disarms the sweep on the first
// pass and says so, instead of re-running a full walk a minute later.
//
// The safety net is deliberately left alone: g_consecutive_failures still
// counts these non-registering grants, because a genuine layout mismatch
// would show up as *every* grant failing, and any definition that really is
// owned resets the counter. On a healthy profile 1330 owned definitions reset
// it constantly, so the net only trips when something is actually wrong.
//
// Cost of the v5 decision, unchanged: wear is a wider catalogue than weapons
// (five types, much of it seasonal), so the bulk pass is a few thousand
// transactions rather than roughly 800. The progress log reports the real
// figure instead of an estimate.
//
// One thing gets cheaper per definition: a type that is granted whole needs no
// catalogue lookup at all, because the answer cannot change the decision.
//
// Gadgets keep the catalogue filter and skins stay opt-in (kIncludeSkins):
// neither was asked for, and both are a one-line flip if that changes.
//
// Where the time goes (BL scan of the shipped ARM64 code):
//
//   丘上丄三业丏丙不且(key, Nullable<cause>, Action)             0x3062B08  <- called here
//   └─ 丘上丄三业丏丙不且(List<key>, Nullable<cause>, Action)     0x3061C20
//      └─ 下万丗世丑万丌东东(List<key> give, List<key> take, cause)  0x3061DB0
//         ├─ Progress.东丝丂丄业丕且丙丑::丞丏业丐丒与业丗与()               0x1B3BA40
//         ├─ Progress.东丝丂丄业丕且丙丑::丂一丈东世业丆业丅(...)             0x1B44114
//         └─ Progress.东丝丂丄业丕且丙丑::丈且东丝丝东且丈专(Dictionary<string,object>)
//                                                             0x1B44230
//
// The single-key entry point is a thin wrapper: it allocates a one-element list
// and runs the complete transaction, which appends a profile-update command and
// re-serialises the whole pending command queue (PrUpCmKey) every time. The
// cost of item N therefore grows with N.
//
// The real end state is the batch entry point at 0x3061C20, which takes a
// List<key> and collapses the whole sweep into one transaction and one
// serialisation. It is still not called here, and the blocker is narrow and
// worth recording: il2cpp.h exposes no object_new and no generic-instantiation
// helper, so a managed List<丑一丘与丁丄专专专> cannot be constructed from native
// code. It can, however, be *borrowed*: several shipped methods return
// List<丑一丘与丁丄专专专> (for instance Progress.东丝丂丄业丕且丙丑::专与丁丞丂丁丐与丝(enum) at
// 0x1B4B0E0), and List<T>.GetRange(0, 0) on any of them yields a fresh, empty,
// correctly typed list that we own outright. That remains the next step for
// the *first* launch on a fresh profile; v6 makes it much less urgent, because
// on an already-complete inventory there is now nothing to batch.
//
// Also kept: a targeted find-by-id probe 与丒丅丝丕丕丒丟丆(OfferItemType, string) at
// 0x3060088 reaches definitions the per-type enumeration may not list, and the
// gadget definitions are dumped to logcat once.
//
// Unchanged safety model: fail closed. Nothing is patched, no game memory is
// written, only stock public calls are made, RVA-taken pointers are used only
// after the loaded libil2cpp.so is proven to be this exact build through four
// unambiguous metadata anchors, and every grant is guarded by an owned check so
// re-running the sweep can never duplicate an item.
//
// ARM64 ABI reminder: generated managed methods take their explicit arguments
// followed by MethodInfo*; instance methods take `this` first. Enum arguments
// (OfferItemType, CategoryNames) are plain int32. Per AAPCS64 a composite
// argument larger than 16 bytes (both Nullable<> arguments below) is passed
// indirectly as a pointer to a caller-owned copy, and an all-zero Nullable<>
// is a null optional (has_value lives at offset 0), so the callee substitutes
// its own defaults.
// -----------------------------------------------------------------------------

#include <cinttypes>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "elf_sym.h"
#include "il2cpp.h"
#include "log.h"
#include "provisioning_state_2313.h"
#include "redux_tick_bus.h"

// -----------------------------------------------------------------------------
// Redux v7: resumable, screen-independent provisioning with progress reporting
//
//  - Pacing is wall-clock time, not frames: warm-up, backoff and the re-check
//    interval are measured in microseconds, so the sweep behaves the same at
//    20 fps and at 120 fps. Each tick still spends at most the existing time
//    budget on stock grant transactions.
//  - A read-only census runs before the first sweep: for every category it
//    counts the definitions in scope, how many the profile already owns and
//    how many are left. No transaction is made; the profile's own owned count
//    is the only source of truth. Categories with nothing left are skipped, so
//    a restarted game resumes directly at the first unfinished category.
//  - Progress (total / owned / remaining / current category) is logged on
//    every category change, every kProgressLogEvery grants and on completion,
//    and is persisted in provisioning.kv together with lifetime counters.
//  - Besides MainMenuController.Update, the sweep also ticks from the
//    FriendsController.Update hook (redux_tick_bus), so it keeps working on
//    the armory, the shop and every other menu screen. That second driver only
//    ticks when the main menu has not ticked in the last
//    kSecondaryMenuQuietUs, so there is never more than one tick per frame, and
//    it stays idle while Photon is joining or playing a match.
//  - Unchanged safety model: an item counts as granted only after the stock
//    transaction ran and the game's owned count went up; owned items are never
//    granted again.
//
// Hard limit: the stock grant runs on the Unity main thread. While the app is
// in the background, the screen is off or the game is closed, that thread does
// not run and nothing can be granted; the sweep resumes from the game's own
// records the next time the game is in a menu.
// -----------------------------------------------------------------------------

namespace hidden_items_2313 {
namespace detail {

static_assert(sizeof(void*) == 8, "PG3D 23.1.3 target must be arm64-v8a");

// ------------------------------------------------------------------ tunables

// weapon_modules_2313 starts its own sweep at menu frame 120 and needs about
// 25 frames for its 42 definitions. This port starts after that on purpose:
// both drive the same stock transaction and must not overlap on a single
// frame. 180 leaves a comfortable margin while still starting the bulk work
// inside the first few seconds of the menu.
constexpr uint64_t kWarmupFrames = 180;

// Read-only checks per main-menu frame (list access, owned count, catalogue
// lookup). These are cheap: no transaction, no persist, no allocation. This
// number also decides how fast a *second* launch skips over an inventory that
// is already complete.
constexpr int32_t kChecksPerTick = 64;

// Bulk pass (the first one): budgeted for throughput, not for frame rate. The
// menu is expected to drop to single-digit fps for a few seconds while the
// arsenal lands, which is the whole point.
constexpr uint64_t kBurstBudgetUs = 120000u;  // 120 ms per frame
constexpr int32_t kBurstGrantsPerFrame = 64;

// Steady state (re-check passes over an inventory that is already full).
constexpr uint64_t kGrantBudgetUs = 20000u;  // 20 ms per frame
constexpr int32_t kGrantsPerFrameCap = 8;

// A single transaction slower than this is pathological, not merely expensive,
// and is the only thing that arms the backoff. v3 armed it at the frame budget
// instead, which is why the backoff saturated and the sweep crawled.
constexpr uint64_t kGrantStallUs = 250000u;  // 250 ms

// The backoff may slow the sweep down; it may not stop it. Redux v7: measured
// in wall-clock time (was 2..8 frames, i.e. ~33..133 ms at 60 fps).
constexpr uint64_t kBackoffStartUs = 50000u;   // 50 ms
constexpr uint64_t kBackoffMaxUs = 200000u;    // 200 ms

// Full sweeps attempted in total (late registry population included).
constexpr int32_t kMaxPasses = 2;

// Time between two sweeps (was 3600 frames, ~60 s at 60 fps).
constexpr uint64_t kRecheckUs = 60000000u;  // 60 s

// Redux v7: wall-clock warm-up after the main menu is first reached (was
// kWarmupFrames = 180, ~3 s at 60 fps). weapon_modules_2313 starts its own
// sweep at menu frame 120 and the two must not overlap.
constexpr uint64_t kWarmupUs = 5000000u;  // 5 s

// Redux v7: the secondary (any-screen) driver only ticks when the main menu
// has not ticked for this long, so the two drivers never tick the same frame.
constexpr uint64_t kSecondaryMenuQuietUs = 250000u;  // 250 ms

// Redux v7: read-only census checks per tick (no transactions).
constexpr int32_t kCensusChecksPerTick = 128;

// Redux v7: progress line and state save every N successful grants.
constexpr int32_t kProgressLogEvery = 25;

// Consecutive failed grants after which the port disarms itself, so a layout
// mismatch degrades to a no-op instead of a per-frame spin.
constexpr int32_t kMaxConsecutiveFailures = 24;

// Definitions whose grant transaction completes without raising the owned
// count. These are items the build hands to every profile without writing an
// inventory record (Revolver, AK47 and the rest of the starting arsenal), so
// they are remembered once and never attempted again. The bound is generous:
// the device reported eight.
constexpr int32_t kMaxImplicitOwned = 128;

// Sanity bound for a single managed list.
constexpr int32_t kMaxListEntries = 8192;

// Log the first kLogBurst grants in full, then every kLogPeriod-th one.
constexpr uint64_t kLogBurst = 12u;
constexpr uint64_t kLogPeriod = 64u;

// Running progress line every N successful grants, so the actual rate can be
// read off logcat instead of guessed at.
constexpr int32_t kRateLogEvery = 100;

// Character, weapon and armor skins are cosmetics with a much larger
// catalogue and are not part of the "hidden and impossible to craft" set, so
// they stay opt-in.
constexpr bool kIncludeSkins = true;  // Redux v7.8

// Every weapon definition the build ships is granted, whether or not a shop
// tab, craft list or event list offers it. This is the v1 behaviour for
// weapons specifically, restored on purpose: on a private server the point is
// to own the whole arsenal, not only the parts nothing else sells.
constexpr bool kGrantEveryWeapon = true;

// The same for wear: armor, masks, hats, boots and capes. These are what the
// craft screen prices at 250 gears each, so the catalogue filter classified
// them as "offered, leave them to the shop" and the sweep walked straight past
// them -- which is why the arsenal filled up while the wardrobe stayed empty.
// On a private server owning the whole wardrobe is the point, exactly as it is
// for the whole arsenal.
//
// Gadgets are deliberately not included here: they were not asked for, and the
// gadget catalogue is also where the one-shot id dump below is still doing
// useful diagnostic work.
constexpr bool kGrantEveryWear = true;

// Redux v7.7: every Royale definition the build ships (the armory's Royale
// section is reachable again since v7.6 offline_sections_2313). Same stock
// grant, same owned-count guard, same pacing as weapons and wear.
constexpr bool kGrantEveryRoyale = true;

// Redux v7.8: character skins (65), weapon skins (1170), wear skins (1510),
// armor skins (1350) and pets (80) are granted whole as well, through the same
// stock transaction a chest or shop purchase uses.
constexpr bool kGrantEveryCosmeticAndPet = true;

// Set to true to restore the v1 behaviour for *every* item type (gadgets and,
// if enabled, skins included), now paced. The driver also flips this on by
// itself for one retry if the unobtainable-only filter selects nothing at all,
// so a wrong assumption about the catalogue degrades into "slower but
// complete" instead of "does nothing".
constexpr bool kGrantEverything = false;
constexpr int32_t kFallbackMinDefinitions = 64;

// One-shot dump of every gadget definition id to logcat. This is how the
// harpoon gets identified: 23.1.3 metadata has no harpoon item id, so the ids
// have to be read off a running device (adb logcat -s OPG3D, or just logcat on
// a rooted device).
constexpr bool kDumpGadgetIds = true;
constexpr int32_t kDumpLimit = 96;

// Ids that are always granted when they exist, whatever the catalogue says, so
// that items which already work for players today can never regress. Matched
// case-insensitively as a substring of the definition name.
constexpr const char* kAlwaysGrantIds[] = {
    "ultimatum",
    "locator",
    "harpoon",
};
constexpr int32_t kAlwaysGrantCount =
    static_cast<int32_t>(sizeof(kAlwaysGrantIds) / sizeof(kAlwaysGrantIds[0]));

// Ids probed directly through the registry find-by-id entry point, for
// definitions the per-type enumeration may not list. Cheap: a lookup is not a
// transaction. The device has since answered the harpoon question --
// 'HarpoonGun_1' resolves and reads owned 1 -- so this now only confirms.
constexpr const char* kProbeIds[] = {
    "Harpoon", "HarpoonGun", "Harpoon_1", "HarpoonGun_1", "harpoon",
};
constexpr int32_t kProbeIdCount =
    static_cast<int32_t>(sizeof(kProbeIds) / sizeof(kProbeIds[0]));
constexpr int32_t kMaxProbeGrants = 8;

// --------------------------------------------------------- item type tables
//
// Rilisoft.OfferItemType (dump2313.cs, TypeDefIndex 8931).
constexpr int32_t kTypeWeapon = 10;
constexpr int32_t kTypeArmor = 20;
constexpr int32_t kTypeMask = 30;
constexpr int32_t kTypeHat = 40;
constexpr int32_t kTypeBoots = 50;
constexpr int32_t kTypeCape = 60;
constexpr int32_t kTypeSkin = 65;
constexpr int32_t kTypeGadget = 70;
// Redux v7.7: Battle Royale cosmetics (gliders, shovels, trails, transport).
constexpr int32_t kTypeRoyale = 1080;
// Redux v7.8: pets and the remaining cosmetics.
constexpr int32_t kTypePet = 80;
constexpr int32_t kTypeWeaponSkin = 1170;
constexpr int32_t kTypeArmorSkin = 1350;
constexpr int32_t kTypeWearSkin = 1510;
// Redux v8.5: lobby decorations and graffiti.
constexpr int32_t kTypeLobbyItem = 85;
constexpr int32_t kTypeGraffiti = 1470;

// The five wear slots. A predicate rather than a table because it is asked
// once per definition inside the sweep loop.
inline bool is_wear_type(int32_t type) {
    return type == kTypeArmor || type == kTypeMask || type == kTypeHat ||
           type == kTypeBoots || type == kTypeCape;
}

// Weapons first, then the five wear slots: those are the two groups that are
// granted whole, so they are both the bulk of the work and the part the player
// checks first. Gadgets and skins follow because they are filtered (cheap)
// rather than granted whole.
constexpr int32_t kSweptTypes[] = {
    kTypeWeapon, kTypeArmor, kTypeMask,   kTypeHat,
    kTypeBoots,  kTypeCape,  kTypeGadget, kTypeSkin,
    kTypeRoyale, kTypeWeaponSkin, kTypeWearSkin, kTypeArmorSkin, kTypePet,
    kTypeLobbyItem, kTypeGraffiti,
};
constexpr int32_t kSweptTypeCount =
    static_cast<int32_t>(sizeof(kSweptTypes) / sizeof(kSweptTypes[0]));

inline bool is_target_type(int32_t type) {
    if (type == kTypeSkin) return kIncludeSkins;
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (kSweptTypes[i] == type) return true;
    }
    return false;
}

inline const char* type_label(int32_t type) {
    switch (type) {
        case kTypeWeapon: return "weapon";
        case kTypeArmor: return "armor";
        case kTypeMask: return "mask";
        case kTypeHat: return "hat";
        case kTypeBoots: return "boots";
        case kTypeCape: return "cape";
        case kTypeSkin: return "skin";
        case kTypeGadget: return "gadget";
        case kTypeRoyale: return "royale";
        case kTypePet: return "pet";
        case kTypeLobbyItem: return "lobby item";
        case kTypeGraffiti: return "graffiti";
        case kTypeWeaponSkin: return "weapon skin";
        case kTypeArmorSkin: return "armor skin";
        case kTypeWearSkin: return "wear skin";
        default: return "item";
    }
}

// ----------------------------------------------------------- metadata names

constexpr const char* kNamespace = "PGCompany";
constexpr const char* kProgressNs = "Progress";

// Item registry: the ownership source of truth.
constexpr const char* kRegistryClass = "上丞丅三业丙世不丙";
constexpr const char* kRegistryInstance = "下丌丑丁下丟丛丘上";  // static, 0 args

// Base item class of every registry item: carries the key and the item name.
constexpr const char* kItemBaseClass = "三丛丐丙丈丌丈专万";
constexpr const char* kItemKeyField = "<下丕三上丂三丝丅丐>k__BackingField";
constexpr const char* kItemNameField = "<世下丐不丞与丞七丄>k__BackingField";

// Static catalogue helper (extension class). Two of its members are only bound
// to prove the image (see verify_image) and are never called here.
constexpr const char* kCatalogClass = "丄丝丘丆丈丆丝丆丄";
constexpr const char* kCatalogByCategory = "三与七丆丅丆丕丒业";  // static, 2 args
constexpr const char* kEntryKey = "丌丄丛丈与丝丑世丆";            // static, 1 arg
constexpr const char* kCategoryType = "丁丒丕丌丂丌且丙且";        // static, 1 arg

// Progress service: the grant transaction notifies it, so it must exist first.
constexpr const char* kProgressService = "东丝丂丄业丕且丙丑";
constexpr const char* kProgressInstance = "丞丏业丐丒与业丗与";  // static, 0 args

// ---------------------------------------------------------- verified offsets
//
// The entry points below are overloaded by argument type only, so metadata
// name plus argument count cannot select the right overload. They are taken by
// RVA from the verified 23.1.3 ARM64 libil2cpp.so (ELF build id
// 57fcc18d2db06212416d480d53c0f881ee47c52a) and the base address is proven
// first: four unambiguous metadata targets must resolve to exactly
// base + their own RVA. If any check fails, nothing is armed.
constexpr uintptr_t kRegistryInstanceRva = 0x3046000u;
constexpr uintptr_t kCatalogByCategoryRva = 0x305C074u;
constexpr uintptr_t kEntryKeyRva = 0x30479D0u;
constexpr uintptr_t kCategoryTypeRva = 0x305C50Cu;

// 丈丂丆丙丂一七丞丌(OfferItemType) -> List<item>, the unfiltered definition list
// (not 万下丘丗丈万业世世 at 0x305C330, which is owned-filtered).
constexpr uintptr_t kRegistryItemsOfTypeRva = 0x3060030u;
// 丙丛业丐丐七丛不丂(key, Nullable<filter>) -> owned count.
constexpr uintptr_t kRegistryCountRva = 0x304F634u;
// 丘上丄三业丏丙不且(key, Nullable<cause>, Action) -> item, the stock grant.
constexpr uintptr_t kRegistryGrantRva = 0x3062B08u;
// 丘上丄三业丏丙不且(List<key>, Nullable<cause>, Action) -> List<item>, the batch
// grant. Recorded for the follow-up work described in the header comment; not
// called yet, because a managed List<key> cannot be constructed from native
// code with the current il2cpp.h surface.
constexpr uintptr_t kRegistryGrantBatchRva = 0x3061C20u;
// 与丒丅丝丕丕丒丟丆(OfferItemType, string) -> item, find a definition by id.
constexpr uintptr_t kRegistryFindByIdRva = 0x3060088u;
// 与丅丟七与丌东丙丌(item) -> catalogue entry, null when nothing offers the item.
// (The 0x305C640 overload takes a key instead and is not used here.)
constexpr uintptr_t kCatalogEntryForItemRva = 0x305C6C0u;

// sizeof(Nullable<T>) for the two stock optional arguments. IL2CPP lays
// Nullable<T> out as { bool has_value; T value; }, so an all-zero buffer is a
// null optional and the callee substitutes its own default.
constexpr size_t kOwnedFilterSize = 24u;   // Nullable<丙与不与丟丂一东丟>
constexpr size_t kObtainCauseSize = 104u;  // Nullable<与专丂丕丌丅东丂东>

// ------------------------------------------------------------- managed ABI

using StaticObjFn = void* (*)(void* method);
using ListCountFn = int32_t (*)(void* list, void* method);
using ListItemFn = void* (*)(void* list, int32_t index, void* method);

// (this, OfferItemType, MethodInfo*) -> List<item>
using RegistryItemsOfTypeFn = void* (*)(void* self, int32_t type, void* method);
// (this, key, Nullable<owned-filter>*, MethodInfo*) -> owned count
using RegistryCountFn = int32_t (*)(void* self, void* key, void* filter,
                                    void* method);
// (this, key, Nullable<obtain-cause>*, Action, MethodInfo*) -> granted item
using RegistryGrantFn = void* (*)(void* self, void* key, void* cause,
                                  void* callback, void* method);
// (this, OfferItemType, string id, MethodInfo*) -> item
using RegistryFindByIdFn = void* (*)(void* self, int32_t type, void* id,
                                     void* method);
// (item, MethodInfo*) -> catalogue entry
using CatalogEntryForItemFn = void* (*)(void* item, void* method);

struct Managed {
    void* info = nullptr;
    void* ptr = nullptr;
    explicit operator bool() const noexcept {
        return info != nullptr && ptr != nullptr;
    }
};

inline bool bind(Managed& out, const char* namespaze, const char* klass,
                 const char* method, int args_count) {
    void* info = il2cpp::find_method_info(namespaze, klass, method, args_count);
    if (info == nullptr) {
        LOGE("23.1.3-hidden-items: %s::%s/%d not found in metadata", klass,
             method, args_count);
        return false;
    }
    void* ptr = il2cpp::method_pointer(info);
    if (ptr == nullptr) {
        LOGE("23.1.3-hidden-items: %s::%s/%d has no compiled body", klass,
             method, args_count);
        return false;
    }
    out.info = info;
    out.ptr = ptr;
    return true;
}

// List<T> is a generic instantiation, so its accessors are resolved off the
// concrete object instead of by namespace and name.
struct ListApi {
    void* count_info = nullptr;
    void* count_ptr = nullptr;
    void* item_info = nullptr;
    void* item_ptr = nullptr;

    explicit operator bool() const noexcept {
        return count_ptr != nullptr && item_ptr != nullptr;
    }
};

inline bool resolve_list_api(void* list, ListApi& api) {
    if (list == nullptr || il2cpp::object_get_class == nullptr ||
        il2cpp::class_get_method_from_name == nullptr) {
        return false;
    }
    void* klass = il2cpp::object_get_class(list);
    if (klass == nullptr) return false;

    api.count_info = il2cpp::class_get_method_from_name(klass, "get_Count", 0);
    api.item_info = il2cpp::class_get_method_from_name(klass, "get_Item", 1);
    if (api.count_info == nullptr || api.item_info == nullptr) return false;

    api.count_ptr = il2cpp::method_pointer(api.count_info);
    api.item_ptr = il2cpp::method_pointer(api.item_info);
    return static_cast<bool>(api);
}

// ------------------------------------------------------------------- state

enum class Stage : uint8_t { Census, Probe, Sweep, Idle };

inline Managed g_registry_instance{};
inline Managed g_progress_service{};
inline Managed g_category_items{};  // image proof only
inline Managed g_entry_key{};       // image proof only
inline Managed g_category_type{};   // image proof only

inline RegistryItemsOfTypeFn g_items_of_type = nullptr;
inline RegistryCountFn g_registry_count = nullptr;
inline RegistryGrantFn g_registry_grant = nullptr;
inline RegistryFindByIdFn g_find_by_id = nullptr;
inline CatalogEntryForItemFn g_catalog_entry = nullptr;

inline void* g_key_field = nullptr;
inline void* g_name_field = nullptr;

inline ListApi g_item_list{};  // List<三丛丐丙丈丌丈专万>

inline uint64_t g_frames = 0;           // ticks, diagnostics only
inline uint64_t g_next_sweep_us = 0;    // Redux v7: wall clock
inline uint64_t g_grant_log = 0;
inline uint64_t g_next_grant_us = 0;    // Redux v7: wall clock
inline uint64_t g_backoff_us = 0;       // Redux v7: wall clock
inline uint64_t g_worst_grant_us = 0;
inline uint64_t g_frame_spent_us = 0;
inline uint64_t g_total_grant_us = 0;
inline uint64_t g_sweep_started_us = 0;
inline int32_t g_stalled_grants = 0;
inline int32_t g_grants_this_frame = 0;
inline Stage g_stage = Stage::Probe;
inline int32_t g_slot = 0;    // index into kSweptTypes
inline int32_t g_cursor = 0;  // index inside the current managed list
inline int32_t g_pass = 0;
inline int32_t g_seen = 0;
inline int32_t g_granted = 0;
inline int32_t g_already_owned = 0;
inline int32_t g_offered_skipped = 0;
inline int32_t g_candidates = 0;
inline int32_t g_failed = 0;
inline int32_t g_total_granted = 0;
inline int32_t g_consecutive_failures = 0;
inline int32_t g_type_seen = 0;
inline int32_t g_type_granted = 0;
inline int32_t g_type_owned = 0;
inline int32_t g_type_hidden = 0;
inline int32_t g_dumped = 0;
inline int32_t g_probe_grants = 0;
inline bool g_grant_everything = kGrantEverything;
inline bool g_armed = false;
inline bool g_installed = false;

// v6 completion memory. These deliberately survive begin_pass(): the whole
// point is that a later pass must not redo work an earlier one proved futile.
//
// g_implicit_owned holds definition names whose grant transaction completed
// without raising the owned count -- items the build provides without an
// inventory record. g_type_done marks item types walked end to end without a
// single successful grant. g_probe_done retires the find-by-id probe after one
// full round.
inline std::vector<std::string> g_implicit_owned{};
inline bool g_type_done[kSweptTypeCount] = {};
inline bool g_probe_done = false;
inline int32_t g_implicit_skipped = 0;
inline int32_t g_implicit_found = 0;

// Redux v7: census and progress. Indexed like kSweptTypes. "In scope" means
// owned, owned without a record, or wanted and still missing; definitions the
// selection rule leaves to the shop are not counted.
inline int32_t g_cen_total[kSweptTypeCount] = {};
inline int32_t g_cen_owned[kSweptTypeCount] = {};
inline int32_t g_cen_implicit[kSweptTypeCount] = {};
inline int32_t g_cen_remaining[kSweptTypeCount] = {};
inline int32_t g_cen_unreadable[kSweptTypeCount] = {};
inline bool g_census_done = false;
inline int32_t g_census_slot = 0;
inline int32_t g_census_cursor = 0;
inline uint64_t g_census_started_us = 0;
inline int32_t g_progress_slot = -1;     // category last announced

// Redux v7: drivers.
inline bool g_menu_seen = false;
inline uint64_t g_first_menu_us = 0;
inline uint64_t g_last_menu_tick_us = 0;
inline bool g_paused_for_match = false;
inline uint64_t g_secondary_ticks = 0;
inline uint64_t g_menu_ticks = 0;

// Redux v7: lifetime counter carried over from provisioning.kv.
inline int64_t g_lifetime_base = 0;
inline bool g_complete = false;

// ------------------------------------------------------------- diagnostics

inline uint64_t now_us() {
    struct timespec ts {};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0u;
    return static_cast<uint64_t>(ts.tv_sec) * 1000000ull +
           static_cast<uint64_t>(ts.tv_nsec) / 1000ull;
}

inline bool should_log(uint64_t counter) {
    return counter <= kLogBurst || (counter % kLogPeriod) == 0u;
}

inline std::string item_name(void* item) {
    if (item == nullptr || g_name_field == nullptr ||
        il2cpp::field_get_value == nullptr) {
        return std::string();
    }
    void* managed = nullptr;
    il2cpp::field_get_value(item, g_name_field, &managed);
    return il2cpp::to_utf8(managed, 48u);
}

inline const char* display_name(const std::string& name) {
    return name.empty() ? "<key>" : name.c_str();
}

inline bool contains_ci(const std::string& haystack, const char* needle) {
    const size_t needle_len = std::strlen(needle);
    if (needle_len == 0u || haystack.size() < needle_len) return false;
    for (size_t start = 0; start + needle_len <= haystack.size(); ++start) {
        size_t i = 0;
        for (; i < needle_len; ++i) {
            unsigned char a = static_cast<unsigned char>(haystack[start + i]);
            unsigned char b = static_cast<unsigned char>(needle[i]);
            if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a + 32);
            if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b + 32);
            if (a != b) break;
        }
        if (i == needle_len) return true;
    }
    return false;
}

inline bool is_always_granted(const std::string& name) {
    for (int32_t i = 0; i < kAlwaysGrantCount; ++i) {
        if (contains_ci(name, kAlwaysGrantIds[i])) return true;
    }
    return false;
}

// ------------------------------------------------- v6 completion memory

// Has this definition already proven that the stock grant cannot register it?
inline bool is_implicitly_owned(const std::string& name) {
    if (name.empty()) return false;
    for (const std::string& seen : g_implicit_owned) {
        if (seen == name) return true;
    }
    return false;
}

// Record a definition the build owns implicitly, so it is never attempted
// again. Logged once, as information rather than as a failure: from the
// player's point of view the item is present and usable.
inline void remember_implicitly_owned(const std::string& name, int32_t type,
                                      uint64_t cost_us) {
    ++g_implicit_found;
    if (name.empty() ||
        static_cast<int32_t>(g_implicit_owned.size()) >= kMaxImplicitOwned) {
        return;
    }
    g_implicit_owned.push_back(name);
    // Redux v7: remembered across launches (reported as "owned without a
    // record", never as granted).
    provisioning_state_2313::add_implicit(name);
    LOGI("23.1.3-hidden-items: the build owns %s '%s' without an inventory"
         " record (grant left the count at 0 after %" PRIu64 " us); it is"
         " already usable in game, so it will not be attempted again",
         type_label(type), display_name(name), cost_us);
}

// True once every swept type has been walked without finding anything to
// grant, i.e. the inventory is complete and there is no work left at all.
inline bool every_type_complete() {
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (!is_target_type(kSweptTypes[i])) continue;
        if (!g_type_done[i]) return false;
    }
    return true;
}

// ------------------------------------------------- Redux v7: progress report

struct ProgressTotals {
    int32_t total = 0;
    int32_t owned = 0;      // owned by record + owned without a record
    int32_t implicit = 0;   // subset of owned
    int32_t remaining = 0;
    int32_t unreadable = 0;
};

inline ProgressTotals progress_totals() {
    ProgressTotals t;
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (!is_target_type(kSweptTypes[i])) continue;
        t.total += g_cen_total[i];
        t.owned += g_cen_owned[i] + g_cen_implicit[i];
        t.implicit += g_cen_implicit[i];
        t.remaining += g_cen_remaining[i];
        t.unreadable += g_cen_unreadable[i];
    }
    return t;
}

inline int64_t lifetime_granted() {
    return g_lifetime_base + static_cast<int64_t>(g_total_granted);
}

// Snapshot of the census plus lifetime counters into provisioning.kv.
inline void save_progress(const char* category) {
    namespace ps = provisioning_state_2313;
    const ProgressTotals t = progress_totals();
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (!is_target_type(kSweptTypes[i])) continue;
        const std::string prefix = std::string("census.") + type_label(kSweptTypes[i]);
        ps::set_int((prefix + ".total").c_str(), g_cen_total[i]);
        ps::set_int((prefix + ".owned").c_str(), g_cen_owned[i] + g_cen_implicit[i]);
        ps::set_int((prefix + ".remaining").c_str(), g_cen_remaining[i]);
    }
    ps::set_int("total", t.total);
    ps::set_int("owned", t.owned);
    ps::set_int("owned_without_record", t.implicit);
    ps::set_int("remaining", t.remaining);
    ps::set_int("lifetime_granted", lifetime_granted());
    ps::set_int("complete", g_complete ? 1 : 0);
    if (category != nullptr) ps::set("last_category", category);
    ps::save();
}

// One progress line: overall totals plus the category being worked on.
inline void log_progress(const char* why, int32_t slot) {
    if (!g_census_done) return;
    const ProgressTotals t = progress_totals();
    const char* label = (slot >= 0 && slot < kSweptTypeCount)
                            ? type_label(kSweptTypes[slot])
                            : "none";
    const int32_t cat_total =
        (slot >= 0 && slot < kSweptTypeCount) ? g_cen_total[slot] : 0;
    const int32_t cat_owned =
        (slot >= 0 && slot < kSweptTypeCount)
            ? g_cen_owned[slot] + g_cen_implicit[slot]
            : 0;
    const int32_t cat_left =
        (slot >= 0 && slot < kSweptTypeCount) ? g_cen_remaining[slot] : 0;
    LOGI("23.1.3-provisioning: %s | total %" PRId32 ", owned %" PRId32
         " (%" PRId32 " without a record), remaining %" PRId32
         " | current category: %s %" PRId32 "/%" PRId32 " owned, %" PRId32
         " left | granted this session %" PRId32 ", lifetime %" PRId64,
         why, t.total, t.owned, t.implicit, t.remaining, label, cat_owned,
         cat_total, cat_left, g_total_granted, lifetime_granted());
}

// Bookkeeping for one definition the sweep has just resolved in `slot`.
inline void census_note_granted(int32_t slot) {
    if (slot < 0 || slot >= kSweptTypeCount) return;
    ++g_cen_owned[slot];
    if (g_cen_remaining[slot] > 0) --g_cen_remaining[slot];
}

inline void census_note_implicit(int32_t slot) {
    if (slot < 0 || slot >= kSweptTypeCount) return;
    ++g_cen_implicit[slot];
    if (g_cen_remaining[slot] > 0) --g_cen_remaining[slot];
}

// ------------------------------------------------------------ item helpers

inline void* item_key(void* item) {
    if (item == nullptr || g_key_field == nullptr ||
        il2cpp::field_get_value == nullptr) {
        return nullptr;
    }
    void* key = nullptr;
    il2cpp::field_get_value(item, g_key_field, &key);
    return key;
}

inline int32_t owned_count(void* registry, void* key) {
    if (g_registry_count == nullptr || registry == nullptr || key == nullptr) {
        return -1;
    }
    // A null Nullable<> keeps the stock "any owned instance" semantics.
    alignas(8) unsigned char filter[kOwnedFilterSize] = {};
    return g_registry_count(registry, key, filter, nullptr);
}

// Is this definition offered anywhere the player can reach (shop tab, craft
// list, event list)? Returns 1 yes, 0 no, -1 unknown.
inline int32_t is_offered(void* item) {
    if (item == nullptr || g_catalog_entry == nullptr) return -1;
    return g_catalog_entry(item, nullptr) != nullptr ? 1 : 0;
}

// Weapons and wear are granted in full: the v1 behaviour, restored on purpose
// for both. Gadgets keep the catalogue filter, so definitions the player can
// already buy or craft are left alone there -- granting absolutely everything
// is what made v1 take minutes, and gadgets were not what was asked for.
//
// This predicate is also what makes the wider v5 sweep cheaper per definition
// than the filtered v4 one: a type that is granted whole needs no catalogue
// lookup, because the answer cannot change the decision.
inline bool grants_whole_type(int32_t type) {
    if (g_grant_everything) return true;
    if (kGrantEveryWeapon && type == kTypeWeapon) return true;
    if (kGrantEveryWear && is_wear_type(type)) return true;
    if (kGrantEveryRoyale && type == kTypeRoyale) return true;
    if (kGrantEveryCosmeticAndPet &&
        (type == kTypeSkin || type == kTypeWeaponSkin || type == kTypeWearSkin ||
         type == kTypeArmorSkin || type == kTypePet || type == kTypeLobbyItem ||
         type == kTypeGraffiti)) {
        return true;
    }
    return false;
}

// Human-readable form of the above, for the arm line.
inline const char* grant_scope_label() {
    if (g_grant_everything) return "every definition the build ships";
    if (kGrantEveryWeapon && kGrantEveryWear) {
        return "every weapon and every wear piece the build ships, plus gadgets"
               " no shop or craft list offers";
    }
    if (kGrantEveryWeapon) {
        return "every weapon the build ships, plus wear and gadgets no shop or"
               " craft list offers";
    }
    if (kGrantEveryWear) {
        return "every wear piece the build ships, plus weapons and gadgets no"
               " shop or craft list offers";
    }
    return "definitions no shop or craft list offers";
}

inline bool wants_grant(int32_t type, int32_t offered,
                        const std::string& name) {
    if (grants_whole_type(type)) return true;
    if (is_always_granted(name)) return true;
    return offered == 0;  // unknown (-1) is treated as offered: do nothing
}

// ------------------------------------------------------------ grant driver

inline bool grant_allowed_now() { return now_us() >= g_next_grant_us; }

// The first pass is bulk work and is budgeted for throughput; every later pass
// is a re-check over an inventory that should already be full, so it goes back
// to being invisible.
inline bool bulk_phase() { return g_pass == 0; }

inline uint64_t frame_budget_us() {
    return bulk_phase() ? kBurstBudgetUs : kGrantBudgetUs;
}

inline int32_t frame_grant_cap() {
    return bulk_phase() ? kBurstGrantsPerFrame : kGrantsPerFrameCap;
}

// True once this frame has spent its transaction budget, so the sweep must
// suspend and resume on the next frame with its cursor in place.
inline bool frame_budget_spent() {
    return g_frame_spent_us >= frame_budget_us() ||
           g_grants_this_frame >= frame_grant_cap();
}

inline void note_grant_cost(uint64_t cost_us) {
    if (cost_us > g_worst_grant_us) g_worst_grant_us = cost_us;
    g_frame_spent_us += cost_us;
    g_total_grant_us += cost_us;
    ++g_grants_this_frame;

    // Only a pathological transaction arms the backoff. An ordinary grant that
    // happens to be more expensive than one frame is normal for this API and
    // must not throttle the sweep: that mistake is what made v3 crawl.
    if (cost_us > kGrantStallUs) {
        ++g_stalled_grants;
        g_backoff_us = (g_backoff_us == 0u) ? kBackoffStartUs : g_backoff_us * 2u;
        if (g_backoff_us > kBackoffMaxUs) g_backoff_us = kBackoffMaxUs;
        g_next_grant_us = now_us() + g_backoff_us;
        return;
    }

    if (g_backoff_us > 0u) g_backoff_us /= 2u;

    // Another grant may run in this same tick for as long as
    // frame_budget_spent() still says there is room.
    g_next_grant_us = 0u;
}

// Runs the stock grant for one definition that is known to be missing, then
// re-reads the owned count to verify it registered.
//
// A grant that runs cleanly and still leaves the count at 0 is not a defect:
// it is a definition the build hands out without an inventory record. v6
// records it so no later pass pays for it again.
inline bool grant_missing(void* registry, void* key, int32_t type,
                          const std::string& name) {
    if (key == nullptr || g_registry_grant == nullptr) {
        ++g_failed;
        ++g_consecutive_failures;
        return false;
    }

    // A null obtain cause makes the stock transaction use its own default,
    // and no completion callback is needed.
    alignas(8) unsigned char cause[kObtainCauseSize] = {};
    const uint64_t started = now_us();
    if (g_sweep_started_us == 0u) g_sweep_started_us = started;
    g_registry_grant(registry, key, cause, nullptr, nullptr);
    const uint64_t cost = now_us() - started;
    note_grant_cost(cost);

    const int32_t after = owned_count(registry, key);
    if (after < 1) {
        // The transaction itself succeeded, so this is not counted as a
        // failure. The consecutive counter still moves, because a genuine
        // layout mismatch shows up as *every* grant landing here, and any
        // definition that really is owned resets it.
        ++g_consecutive_failures;
        remember_implicitly_owned(name, type, cost);
        census_note_implicit(g_slot);
        return false;
    }

    ++g_granted;
    ++g_type_granted;
    ++g_total_granted;
    g_consecutive_failures = 0;
    census_note_granted(g_slot);
    ++g_grant_log;
    if (should_log(g_grant_log)) {
        LOGI("23.1.3-hidden-items: granted %s '%s' (%" PRIu64 " us, %" PRId32
             " this tick, backoff %" PRIu64 " us)",
             type_label(type), display_name(name), cost, g_grants_this_frame,
             g_backoff_us);
    }

    // Redux v7: regular progress line and state snapshot.
    if (kProgressLogEvery > 0 && (g_total_granted % kProgressLogEvery) == 0) {
        log_progress("progress", g_slot);
        save_progress(type_label(type));
    }

    if (kRateLogEvery > 0 && (g_total_granted % kRateLogEvery) == 0) {
        const uint64_t elapsed = now_us() - g_sweep_started_us;
        LOGI("23.1.3-hidden-items: progress: %" PRId32 " granted in %" PRIu64
             " ms wall clock (%" PRIu64 " ms inside transactions, avg %" PRIu64
             " us each, %" PRId32 " stalls)",
             g_total_granted, elapsed / 1000ull, g_total_grant_us / 1000ull,
             g_total_grant_us / static_cast<uint64_t>(g_total_granted),
             g_stalled_grants);
    }
    return true;
}

// ------------------------------------------------------------ sweep driver

inline void* registry_instance() {
    if (!g_registry_instance) return nullptr;
    return reinterpret_cast<StaticObjFn>(g_registry_instance.ptr)(
        g_registry_instance.info);
}

inline bool progress_ready() {
    if (!g_progress_service) return false;
    return reinterpret_cast<StaticObjFn>(g_progress_service.ptr)(
               g_progress_service.info) != nullptr;
}

inline void begin_pass() {
    // The probe is a one-shot: after a full round it has said everything it
    // can, so later passes go straight to the sweep.
    // Redux v7: the first pass starts with the read-only census.
    if (g_pass == 0 && !g_census_done) {
        g_stage = Stage::Census;
    } else {
        g_stage = (g_pass == 0 && !g_probe_done) ? Stage::Probe : Stage::Sweep;
    }
    g_slot = 0;
    g_cursor = 0;
    g_seen = 0;
    g_granted = 0;
    g_already_owned = 0;
    g_offered_skipped = 0;
    g_candidates = 0;
    g_failed = 0;
    g_implicit_skipped = 0;
    g_type_seen = 0;
    g_type_granted = 0;
    g_type_owned = 0;
    g_type_hidden = 0;
}

inline void finish_pass() {
    ++g_pass;
    const uint64_t elapsed =
        g_sweep_started_us == 0u ? 0u : (now_us() - g_sweep_started_us);
    LOGI("23.1.3-hidden-items: pass %" PRId32 " complete (seen=%" PRId32
         " already owned=%" PRId32 " owned without a record=%" PRId32
         " wanted=%" PRId32 " granted=%" PRId32 " left to the shop=%" PRId32
         " failed=%" PRId32 ") in %" PRIu64
         " ms wall clock, %" PRIu64 " ms inside transactions, worst grant %"
         PRIu64 " us, %" PRId32 " stalls",
         g_pass, g_seen, g_already_owned, g_implicit_skipped, g_candidates,
         g_granted, g_offered_skipped, g_failed, elapsed / 1000ull,
         g_total_grant_us / 1000ull, g_worst_grant_us, g_stalled_grants);

    // Safety net: if not a single definition was selected even though the
    // build clearly ships plenty, the catalogue assumption is wrong for this
    // profile. Retry once granting everything, which is paced and no longer
    // freezes the menu, instead of silently doing nothing.
    if (!g_grant_everything && g_candidates == 0 &&
        g_seen >= kFallbackMinDefinitions) {
        LOGW("23.1.3-hidden-items: none of the %" PRId32 " definitions was"
             " selected for a grant; retrying with the full inventory sweep",
             g_seen);
        g_grant_everything = true;
        // The selection rule just changed, so the per-type completion memory
        // and the census no longer describe the work that is left.
        for (int32_t i = 0; i < kSweptTypeCount; ++i) g_type_done[i] = false;
        g_census_done = false;
        g_pass = 0;
        g_stage = Stage::Idle;
        g_next_sweep_us = now_us() + kRecheckUs;
        return;
    }

    const bool all_types_done = every_type_complete();
    const bool nothing_left = (g_granted == 0 && g_seen > 0);
    if (all_types_done || nothing_left || g_pass >= kMaxPasses) {
        LOGI("23.1.3-hidden-items: weapon, wear and gadget inventory is"
             " complete (%" PRId32 " granted in total, %" PRId32
             " already owned, %" PRId32 " owned by the build without an"
             " inventory record); the sweep is disarmed and will not re-run"
             " this session",
             g_total_granted, g_already_owned, g_implicit_found);
        g_armed = false;
        // Redux v7: final report and snapshot. "Complete" means the sweep has
        // nothing left it is allowed to grant; categories that still report
        // missing items here are ones the game refused (see the log above).
        g_complete = (progress_totals().remaining == 0);
        log_progress(g_complete ? "complete" : "finished with items the game"
                                               " did not accept",
                     -1);
        save_progress(nullptr);
        return;
    }

    g_stage = Stage::Idle;
    g_next_sweep_us = now_us() + kRecheckUs;
    save_progress(nullptr);
}

inline void advance_slot() {
    // A type walked end to end with nothing to grant is finished for good.
    // Later passes skip it without fetching its list at all.
    if (g_type_seen > 0 && g_type_granted == 0) {
        g_type_done[g_slot] = true;
    }

    if (g_type_seen > 0) {
        LOGI("23.1.3-hidden-items: %s: %" PRId32 " definitions, %" PRId32
             " already owned, %" PRId32 " wanted, %" PRId32 " granted%s",
             type_label(kSweptTypes[g_slot]), g_type_seen, g_type_owned,
             g_type_hidden, g_type_granted,
             g_type_done[g_slot] ? " (complete, not re-checked again)" : "");
        // Redux v7: category boundary -> progress line and snapshot.
        log_progress(g_cen_remaining[g_slot] == 0 ? "category complete"
                                                  : "category walked",
                     g_slot);
        save_progress(type_label(kSweptTypes[g_slot]));
    }
    g_type_seen = 0;
    g_type_granted = 0;
    g_type_owned = 0;
    g_type_hidden = 0;

    g_cursor = 0;
    ++g_slot;
    if (g_slot >= kSweptTypeCount) {
        g_slot = 0;
        finish_pass();
    }
}

// One type per frame: ask the registry directly for the ids that the per-type
// enumeration may not list (the harpoon is the reason this exists). Runs once
// per session, not once per pass.
inline void run_probe() {
    if (g_probe_done) {
        g_stage = Stage::Sweep;
        g_slot = 0;
        return;
    }

    void* registry = registry_instance();
    if (registry == nullptr || g_find_by_id == nullptr ||
        il2cpp::string_new == nullptr) {
        g_probe_done = true;
        g_stage = Stage::Sweep;
        g_slot = 0;
        return;
    }

    const int32_t type = kSweptTypes[g_slot];
    if (is_target_type(type)) {
        for (int32_t i = 0; i < kProbeIdCount; ++i) {
            void* id = il2cpp::string_new(kProbeIds[i]);
            if (id == nullptr) continue;
            void* item = g_find_by_id(registry, type, id, nullptr);
            if (item == nullptr) continue;

            const std::string name = item_name(item);
            void* key = item_key(item);
            const int32_t owned = owned_count(registry, key);
            LOGI("23.1.3-hidden-items: probe found %s id '%s' (name '%s', owned"
                 " %" PRId32 ")",
                 type_label(type), kProbeIds[i], display_name(name), owned);
            if (owned == 0 && !is_implicitly_owned(name) &&
                g_probe_grants < kMaxProbeGrants) {
                ++g_probe_grants;
                ++g_candidates;
                grant_missing(registry, key, type, name);
            }
        }
    }

    ++g_slot;
    if (g_slot >= kSweptTypeCount) {
        g_slot = 0;
        g_probe_done = true;
        g_stage = Stage::Sweep;
    }
}

// ------------------------------------------------------ Redux v7: census

// Read-only walk over every category before the first sweep: what is in scope,
// what the profile already owns, what is left. No transaction is made; the
// owned count read from the game is the only input. A category with nothing
// left is marked done, so the sweep -- and a restarted game -- goes straight to
// the first unfinished one.
inline void finish_census() {
    g_census_done = true;
    g_census_started_us = 0u;

    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (!is_target_type(kSweptTypes[i])) continue;
        if (g_cen_total[i] > 0 || g_cen_unreadable[i] > 0) {
            LOGI("23.1.3-provisioning: census %s: %" PRId32 " in scope, %" PRId32
                 " owned (%" PRId32 " without a record), %" PRId32 " remaining%s",
                 type_label(kSweptTypes[i]), g_cen_total[i],
                 g_cen_owned[i] + g_cen_implicit[i], g_cen_implicit[i],
                 g_cen_remaining[i],
                 g_cen_unreadable[i] > 0 ? " (some owned counts unreadable)" : "");
        }
        // Nothing left that the rule may grant: skip the category entirely.
        if (g_cen_remaining[i] == 0 && g_cen_unreadable[i] == 0) {
            g_type_done[i] = true;
        }
    }

    // First unfinished category, for the report and the state file.
    int32_t first_open = -1;
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (is_target_type(kSweptTypes[i]) && !g_type_done[i]) {
            first_open = i;
            break;
        }
    }
    log_progress(first_open < 0 ? "census: nothing left to grant"
                                : "census: resuming",
                 first_open);
    save_progress(first_open < 0 ? nullptr : type_label(kSweptTypes[first_open]));

    g_slot = 0;
    g_cursor = 0;
    g_stage = g_probe_done ? Stage::Sweep : Stage::Probe;
}

inline void run_census() {
    if (g_census_started_us == 0u) {
        // (Re)start: zero every counter, so a re-run never double counts.
        for (int32_t i = 0; i < kSweptTypeCount; ++i) {
            g_cen_total[i] = 0;
            g_cen_owned[i] = 0;
            g_cen_implicit[i] = 0;
            g_cen_remaining[i] = 0;
            g_cen_unreadable[i] = 0;
        }
        g_census_slot = 0;
        g_census_cursor = 0;
        g_census_started_us = now_us();
        g_progress_slot = -1;
    }

    void* registry = registry_instance();
    if (registry == nullptr) return;  // not ready yet; retried next tick

    if (g_census_slot >= kSweptTypeCount) {
        finish_census();
        return;
    }

    const int32_t slot = g_census_slot;
    const int32_t type = kSweptTypes[slot];
    if (!is_target_type(type) || g_items_of_type == nullptr) {
        ++g_census_slot;
        g_census_cursor = 0;
        return;
    }

    void* list = g_items_of_type(registry, type, nullptr);
    if (list == nullptr) {
        ++g_census_slot;
        g_census_cursor = 0;
        return;
    }
    if (!g_item_list && !resolve_list_api(list, g_item_list)) return;

    const int32_t total = reinterpret_cast<ListCountFn>(g_item_list.count_ptr)(
        list, g_item_list.count_info);
    if (total <= 0 || total > kMaxListEntries) {
        ++g_census_slot;
        g_census_cursor = 0;
        return;
    }

    const bool whole_type = grants_whole_type(type);
    int32_t checks = 0;
    while (g_census_cursor < total && checks < kCensusChecksPerTick) {
        void* item = reinterpret_cast<ListItemFn>(g_item_list.item_ptr)(
            list, g_census_cursor, g_item_list.item_info);
        ++g_census_cursor;
        ++checks;

        const int32_t owned = owned_count(registry, item_key(item));
        if (owned >= 1) {
            ++g_cen_total[slot];
            ++g_cen_owned[slot];
            continue;
        }
        if (owned < 0) {
            ++g_cen_unreadable[slot];
            continue;
        }
        const std::string name = item_name(item);
        if (is_implicitly_owned(name)) {
            ++g_cen_total[slot];
            ++g_cen_implicit[slot];
            continue;
        }
        const int32_t offered = whole_type ? -1 : is_offered(item);
        if (wants_grant(type, offered, name)) {
            ++g_cen_total[slot];
            ++g_cen_remaining[slot];
        }
        // Otherwise the selection rule leaves it to the shop: out of scope.
    }

    if (g_census_cursor >= total) {
        ++g_census_slot;
        g_census_cursor = 0;
    }
}

// ------------------------------------------- Redux v7.2: full census (read-only)
//
// The v7 census above only counts what the grant rule targets, so "1401/1401"
// said nothing about skins, pets, sold gadgets and the rest. This pass walks
// the registry's definition list for every item-like Rilisoft.OfferItemType
// (values decoded from the 23.1.3 global-metadata field defaults) and records,
// per definition, the game's own owned count and whether any shop / craft /
// event list offers it. It never grants, never writes game state and never
// touches the sweep's counters.
//
// Output: one summary line per type in logcat, the names of up to
// kFullCensusLogMissing unowned definitions per type, and the full table as
// TSV in the app's external files folder of the current Android user
// (/storage/emulated/<user>/Android/data/com.pixel.gun3d/files/), readable
// with adb for user 0 without root.
//
// Crash fuse: the registry has only ever been asked for the eight swept types.
// Before each other type is enumerated its id is written to a marker file and
// removed afterwards; a marker that survives a restart means that type killed
// the process last time, so it is skipped and reported instead of crashing the
// game on every launch.

struct FullCensusType {
    int32_t id;
    const char* label;
};

constexpr FullCensusType kFullCensusTypes[] = {
    {10, "Weapon"},       {20, "Armor"},          {30, "Mask"},
    {40, "Hat"},          {50, "Boots"},          {60, "Cape"},
    {70, "Gadget"},       {65, "Skin"},           {80, "Pet"},
    {83, "Egg"},          {85, "LobbyItem"},      {90, "FortItem"},
    {1080, "Royale"},     {1120, "GoldenSkin"},   {1150, "Module"},
    {1160, "ModuleChest"},{1170, "WeaponSkin"},   {1210, "Character"},
    {1240, "ClanPlaceable"}, {1300, "Detail"},    {1350, "ArmorSkin"},
    {1360, "ClanBuilding"},  {1390, "Chest"},     {1430, "Executable"},
    {1440, "Tank"},       {1460, "LootBox"},      {1470, "Graffiti"},
    {1510, "WearSkin"},   {1520, "Applicable"},   {1530, "CraftSet"},
};
constexpr int32_t kFullCensusTypeCount =
    static_cast<int32_t>(sizeof(kFullCensusTypes) / sizeof(kFullCensusTypes[0]));
constexpr int32_t kFullCensusChecksPerTick = 96;
constexpr int32_t kFullCensusLogMissing = 40;
constexpr uint64_t kFullCensusDelayUs = 20000000u;  // 20 s after the menu

inline bool g_fc_done = false;
inline bool g_fc_started = false;
inline int32_t g_fc_slot = 0;
inline int32_t g_fc_cursor = 0;
inline int32_t g_fc_total = 0;
inline int32_t g_fc_owned = 0;
inline int32_t g_fc_missing = 0;
inline int32_t g_fc_missing_offered = 0;
inline int32_t g_fc_unreadable = 0;
inline int32_t g_fc_logged_missing = 0;
inline int32_t g_fc_skip_type = -1;
inline int32_t g_fc_grand_total = 0;
inline int32_t g_fc_grand_owned = 0;
inline FILE* g_fc_out = nullptr;
inline std::string g_fc_dir;

inline unsigned fc_android_user() {
    return static_cast<unsigned>(getuid()) / 100000u;
}

// Types the v7 sweep already enumerates on every launch: known safe.
inline bool fc_type_is_swept(int32_t id) {
    for (int32_t i = 0; i < kSweptTypeCount; ++i) {
        if (kSweptTypes[i] == id) return is_target_type(id);
    }
    return false;
}

inline std::string fc_marker_path() { return g_fc_dir + "/redux-census.inflight"; }

inline void fc_write_marker(int32_t id) {
    FILE* f = std::fopen(fc_marker_path().c_str(), "w");
    if (f == nullptr) return;
    std::fprintf(f, "%" PRId32 "\n", id);
    std::fflush(f);
    fsync(fileno(f));
    std::fclose(f);
}

inline void fc_clear_marker() { std::remove(fc_marker_path().c_str()); }

inline void fc_start() {
    g_fc_started = true;
    g_fc_dir = "/storage/emulated/" + std::to_string(fc_android_user()) +
               "/Android/data/com.pixel.gun3d/files";

    // A marker left behind means the previous run died inside that type.
    if (FILE* m = std::fopen(fc_marker_path().c_str(), "r")) {
        int32_t id = -1;
        if (std::fscanf(m, "%" SCNd32, &id) == 1) g_fc_skip_type = id;
        std::fclose(m);
        fc_clear_marker();
        LOGW("23.1.3-census-full: type %" PRId32 " was being read when the"
             " previous run stopped (crash or exit); it is skipped this time",
             g_fc_skip_type);
    }

    const std::string path = g_fc_dir + "/redux-census.tsv";
    g_fc_out = std::fopen(path.c_str(), "w");
    if (g_fc_out != nullptr) {
        std::fprintf(g_fc_out, "type_id\ttype\tindex\tname\towned\toffered\n");
        LOGI("23.1.3-census-full: read-only census of %" PRId32
             " item types started (android user %u); table: %s",
             kFullCensusTypeCount, fc_android_user(), path.c_str());
    } else {
        LOGW("23.1.3-census-full: cannot write %s (errno %d); summary goes to"
             " logcat only",
             path.c_str(), errno);
    }
}

inline void fc_reset_type_counters() {
    g_fc_cursor = 0;
    g_fc_total = 0;
    g_fc_owned = 0;
    g_fc_missing = 0;
    g_fc_missing_offered = 0;
    g_fc_unreadable = 0;
    g_fc_logged_missing = 0;
}

inline void fc_finish_type(const FullCensusType& t, const char* note) {
    LOGI("23.1.3-census-full: %s (%" PRId32 "): %" PRId32 " definitions, %" PRId32
         " owned, %" PRId32 " not owned (%" PRId32 " of them offered by a shop,"
         " craft or event list), %" PRId32 " unreadable%s",
         t.label, t.id, g_fc_total, g_fc_owned, g_fc_missing,
         g_fc_missing_offered, g_fc_unreadable, note);
    g_fc_grand_total += g_fc_total;
    g_fc_grand_owned += g_fc_owned;
    if (!fc_type_is_swept(t.id)) fc_clear_marker();
    ++g_fc_slot;
    fc_reset_type_counters();
}

// ------------------------------- Redux v7.3: weapon tabs (read-only)
//
// The registry lists weapons without the armory tab they live in. The tab is a
// ShopNGUIController.CategoryNames value (decoded from global-metadata:
// Primary 0, Backup 1, Melee 2, Special 3, Sniper 4, Premium 5 = "Heavy") and
// is carried by each weapon's catalogue entry. A device probe (field dump of
// the entry class) showed it as <丏丗丟丄不丑丆丟丞>k__BackingField: FirstPistol
// reads 1 (Backup), FirstShotgun 0 (Primary). The probe also showed that the
// catalogue's (type, category) query does not filter -- it returns every
// weapon stamped with the requested category -- so it is not used.
//
// Once per session, after the full census: one owned-count read and one
// catalogue lookup per weapon, a per-tab histogram in logcat and the table as
// redux-weapon-tabs.tsv next to redux-census.tsv. Nothing is written to the
// game.

namespace wc {
inline const char* cls_name(void* obj) {
    if (obj == nullptr || il2cpp::object_get_class == nullptr ||
        il2cpp::class_get_name == nullptr) {
        return "<null>";
    }
    const char* n = il2cpp::class_get_name(il2cpp::object_get_class(obj));
    return n != nullptr ? n : "<?>";
}

constexpr const char* kTabNames[] = {"Primary", "Backup", "Melee",
                                     "Special", "Sniper",  "Premium/Heavy"};
inline bool g_done = false;
}  // namespace wc

inline void run_weapon_tabs() {
    using namespace wc;
    if (g_done) return;
    g_done = true;  // one attempt per session, whatever happens below
    if (g_items_of_type == nullptr || g_catalog_entry == nullptr ||
        il2cpp::class_get_field_from_name == nullptr) {
        LOGW("23.1.3-weapon-tabs: catalogue lookup unavailable; skipped");
        return;
    }
    void* registry = registry_instance();
    if (registry == nullptr) {
        g_done = false;  // not ready yet; retried next tick
        return;
    }
    void* list = g_items_of_type(registry, kTypeWeapon, nullptr);
    if (list == nullptr || !(g_item_list || resolve_list_api(list, g_item_list))) {
        LOGW("23.1.3-weapon-tabs: weapon list unavailable; skipped");
        return;
    }
    const int32_t n = reinterpret_cast<ListCountFn>(g_item_list.count_ptr)(
        list, g_item_list.count_info);

    // The armory tab is the catalogue entry's CategoryNames field (proven on
    // device by v7.3: FirstPistol -> 1 Backup, FirstShotgun -> 0 Primary). It
    // is looked up by name on the entry's own class, never by raw offset.
    constexpr const char* kEntryCategoryField = "<丏丗丟丄不丑丆丟丞>k__BackingField";
    void* category_field = nullptr;

    constexpr int32_t kTabs = 6;
    int32_t tab_total[kTabs + 1] = {};
    int32_t tab_owned[kTabs + 1] = {};
    int32_t no_entry = 0;
    const std::string path = g_fc_dir + "/redux-weapon-tabs.tsv";
    FILE* out = std::fopen(path.c_str(), "w");
    if (out != nullptr) std::fprintf(out, "index\tname\tcategory\ttab\towned\n");

    for (int32_t i = 0; i < n && i < kMaxListEntries; ++i) {
        void* item = reinterpret_cast<ListItemFn>(g_item_list.item_ptr)(
            list, i, g_item_list.item_info);
        if (item == nullptr) continue;
        const std::string name = item_name(item);
        const int32_t owned = owned_count(registry, item_key(item));
        const bool has = owned >= 1 || (owned == 0 && is_implicitly_owned(name));
        void* entry = g_catalog_entry(item, nullptr);
        int32_t category = -1;
        if (entry != nullptr) {
            if (category_field == nullptr) {
                category_field = il2cpp::class_get_field_from_name(
                    il2cpp::object_get_class(entry), kEntryCategoryField);
                if (category_field == nullptr) {
                    LOGW("23.1.3-weapon-tabs: category field not found on %s",
                         cls_name(entry));
                    break;
                }
            }
            il2cpp::field_get_value(entry, category_field, &category);
        } else {
            ++no_entry;
        }
        const int32_t slot = (category >= 0 && category < kTabs) ? category : kTabs;
        ++tab_total[slot];
        if (has) ++tab_owned[slot];
        if (out != nullptr) {
            std::fprintf(out, "%" PRId32 "\t%s\t%" PRId32 "\t%s\t%d\n", i,
                         name.c_str(), category,
                         slot < kTabs ? kTabNames[slot] : "other", has ? 1 : 0);
        }
    }
    if (out != nullptr) std::fclose(out);
    for (int32_t t = 0; t <= kTabs; ++t) {
        LOGI("23.1.3-weapon-tabs: %s: %" PRId32 " definitions, %" PRId32 " owned",
             t < kTabs ? kTabNames[t] : "other category / no entry", tab_total[t],
             tab_owned[t]);
    }
    LOGI("23.1.3-weapon-tabs: complete (%" PRId32 " weapons, %" PRId32
         " without a catalogue entry); table: %s",
         n, no_entry, path.c_str());
}

// ------------------------------- Redux v7.9: item levels (probe + one test)
//
// Levelled registry items implement the interface 丛丒丙上丑上丝一丏 with two
// int getters (丗不丕丂丂上丌丘丛 / 丛丂世业且丂丂七东: current and max level,
// order to be confirmed here). Pets (丗万七业与丆丌丅丏) and the class
// 专东丞且万丁丙与丁 also expose "key of the next level" (下丟世丝丏丗一下万 /
// 七七三且东丆丐丌丕): each level is its own registry definition, so an upgrade
// should be the stock grant of that key. Once per session this logs, per type,
// the class and both getters of the first owned item, and performs ONE test
// upgrade (one item of each class with a next-level getter) through the same
// stock grant the sweep uses, re-reading the level afterwards.

namespace lv {
using IntGetterFn = int32_t (*)(void* self, void* method);
using KeyGetterFn = void* (*)(void* self, void* method);
constexpr const char* kLevelA = "丗不丕丂丂上丌丘丛";
constexpr const char* kLevelB = "丛丂世业且丂丂七东";
constexpr const char* kNextKeyNames[] = {"七七三且东丆丐丌丕", "下丟世丝丏丗一下万"};
constexpr int32_t kProbeTypes[] = {10, 20, 30, 40, 50, 60, 70, 80};
inline bool g_done = false;
inline int32_t g_tests = 0;

inline void* method_ptr(void* obj, const char* name, int argc, void** info_out) {
    if (obj == nullptr || il2cpp::class_get_method_from_name == nullptr) return nullptr;
    void* klass = il2cpp::object_get_class(obj);
    void* info = klass != nullptr ? il2cpp::class_get_method_from_name(klass, name, argc)
                                  : nullptr;
    if (info == nullptr) return nullptr;
    *info_out = info;
    return il2cpp::method_pointer(info);
}

inline bool read_levels(void* item, int32_t* a, int32_t* b) {
    void* ia = nullptr;
    void* ib = nullptr;
    void* pa = method_ptr(item, kLevelA, 0, &ia);
    void* pb = method_ptr(item, kLevelB, 0, &ib);
    if (pa == nullptr || pb == nullptr) return false;
    *a = reinterpret_cast<IntGetterFn>(pa)(item, ia);
    *b = reinterpret_cast<IntGetterFn>(pb)(item, ib);
    return true;
}
}  // namespace lv

// Redux v8.1: item levels through the Progress service (persistent path).
//
// v8.0 wrote the gadget level store directly; that changed the live value but
// was gone after a restart. The only caller of that store's setter is the
// Progress service (东丝丂丄业丕且丙丑, singleton 0x1B3BA40), which also records
// the change: gadget level 0x1B46DB8 (id, level, reason). It has two sibling
// setters for other stores: 0x1B30F28 -> store 丘丒东丗丏丙丟三丂 (get 0x17B0B08)
// and 0x1B45590 -> store 丗且丁丟与丝专丏丘 (get 0x4D738B8). Per type, the store
// whose getter equals the item's own level (decoded id at item+0x18) is used.
// Every owned item whose store matches is raised to its max (v8.2).
namespace lv2 {
inline uintptr_t g_base = 0u;
using StaticObjFn0 = void* (*)(void* method);
using DecodeIdFn = int32_t (*)(void* id_struct, void* method);
using StoreGetFn = int32_t (*)(void* self, int32_t id, void* method);
using ProgressSetFn = void (*)(void* self, int32_t id, int32_t level, void* reason, void* method);
template <typename T> T at(uintptr_t rva) { return reinterpret_cast<T>(g_base + rva); }
struct Store {
    const char* label;
    uintptr_t instance_rva;
    uintptr_t get_rva;
    uintptr_t progress_set_rva;
    void* self;
};
}  // namespace lv2

inline void run_level_probe() {
    using namespace lv;
    using namespace lv2;
    if (g_done) return;
    void* registry = registry_instance();
    if (g_base == 0u || registry == nullptr || g_items_of_type == nullptr ||
        !progress_ready() || il2cpp::string_new == nullptr) {
        return;
    }
    g_done = true;
    void* progress = at<StaticObjFn0>(0x1B3BA40u)(nullptr);
    void* reason = il2cpp::string_new("");
    Store stores[] = {
        {"gadget", 0x26FD57Cu, 0x4D7B72Cu, 0x1B46DB8u, nullptr},
        {"storeW", 0x26FE714u, 0x17B0B08u, 0x1B30F28u, nullptr},
        {"storeX", 0x26FDBDCu, 0x4D738B8u, 0x1B45590u, nullptr},
    };
    for (Store& st : stores) st.self = at<StaticObjFn0>(st.instance_rva)(nullptr);
    LOGI("23.1.3-levels: progress %p stores %p %p %p", progress, stores[0].self,
         stores[1].self, stores[2].self);
    if (progress == nullptr) return;

    int32_t raised = 0;
    for (int32_t type : kProbeTypes) {
        void* list = g_items_of_type(registry, type, nullptr);
        if (list == nullptr || !(g_item_list || resolve_list_api(list, g_item_list))) continue;
        const int32_t n = reinterpret_cast<ListCountFn>(g_item_list.count_ptr)(
            list, g_item_list.count_info);
        bool logged = false;
        for (int32_t i = 0; i < n && i < kMaxListEntries; ++i) {
            void* item = reinterpret_cast<ListItemFn>(g_item_list.item_ptr)(
                list, i, g_item_list.item_info);
            if (item == nullptr || owned_count(registry, item_key(item)) < 1) continue;
            int32_t a = 0, b = 0;
            if (!read_levels(item, &a, &b)) break;
            if (a >= b) continue;
            const std::string name = item_name(item);
            const int32_t id = at<DecodeIdFn>(0x3F9DAC8u)(
                reinterpret_cast<char*>(item) + 0x18, nullptr);
            int32_t v[3];
            int match = -1;
            for (int k = 0; k < 3; ++k) {
                v[k] = stores[k].self != nullptr
                           ? at<StoreGetFn>(stores[k].get_rva)(stores[k].self, id, nullptr)
                           : -1;
                if (match < 0 && v[k] == a && a >= 1) match = k;
            }
            if (!logged) {
                logged = true;
                LOGI("23.1.3-levels: type %" PRId32 " '%s' level %" PRId32 "/%" PRId32
                     " id %" PRId32 " gadget=%" PRId32 " storeW=%" PRId32
                     " storeX=%" PRId32 " -> %s",
                     type, name.c_str(), a, b, id, v[0], v[1], v[2],
                     match < 0 ? "no store" : stores[match].label);
            }
            if (match < 0 && type == kTypePet) {
                // v8.4: Progress pet level setter 0x1B56F58 (id, level, cause),
                // identified on device by the v8.3 test (pet 1 -> 2). Every
                // owned pet below its max goes to its max.
                using PetSetFn = void (*)(void* self, int32_t id, int32_t value,
                                          int32_t cause, void* method);
                at<PetSetFn>(0x1B56F58u)(progress, id, b, 0, nullptr);
                int32_t a2 = 0, b2 = 0;
                read_levels(item, &a2, &b2);
                ++raised;
                if (raised <= 3 || a2 != b) {
                    LOGI("23.1.3-levels: pet '%s' %" PRId32 " -> %" PRId32 " (max %" PRId32
                         ", via progress pet setter)",
                         name.c_str(), a, a2, b2);
                }
                continue;
            }
            if (match < 0) break;
            // v8.2: proven persistent on device (gadgets and armor kept their
            // new level across a force-stop), so every matched type goes to max.
            const bool all_to_max = true;
            const int32_t target = all_to_max ? b : a + 1;
            at<ProgressSetFn>(stores[match].progress_set_rva)(progress, id, target,
                                                              reason, nullptr);
            int32_t a2 = 0, b2 = 0;
            read_levels(item, &a2, &b2);
            ++raised;
            if (!all_to_max || raised <= 3 || a2 != target) {
                LOGI("23.1.3-levels: '%s' %" PRId32 " -> %" PRId32 " (target %" PRId32
                     ", max %" PRId32 ", via progress/%s)",
                     name.c_str(), a, a2, target, b2, stores[match].label);
            }
            if (!all_to_max) break;  // other types: one test item only
        }
    }
    LOGI("23.1.3-levels: complete (%" PRId32 " item(s) raised through the Progress"
         " service)",
         raised);
}

inline void fc_finish() {
    g_fc_done = true;
    if (g_fc_out != nullptr) {
        std::fclose(g_fc_out);
        g_fc_out = nullptr;
    }
    LOGI("23.1.3-census-full: complete | %" PRId32 " definitions over %" PRId32
         " types, %" PRId32 " owned, %" PRId32 " not owned",
         g_fc_grand_total, kFullCensusTypeCount, g_fc_grand_owned,
         g_fc_grand_total - g_fc_grand_owned);
}

inline void run_full_census() {
    if (!g_menu_seen) return;
    if (g_fc_done) {
        run_weapon_tabs();  // Redux v7.3, read-only, once per session
        run_level_probe();  // Redux v7.9
        return;
    }
    if (now_us() - g_first_menu_us < kFullCensusDelayUs) return;
    void* registry = registry_instance();
    if (registry == nullptr || g_items_of_type == nullptr) return;
    if (!g_fc_started) fc_start();

    if (g_fc_slot >= kFullCensusTypeCount) {
        fc_finish();
        return;
    }
    const FullCensusType& t = kFullCensusTypes[g_fc_slot];
    if (t.id == g_fc_skip_type) {
        fc_finish_type(t, " (skipped: the previous run stopped while reading it)");
        return;
    }

    if (g_fc_cursor == 0 && !fc_type_is_swept(t.id)) fc_write_marker(t.id);
    void* list = g_items_of_type(registry, t.id, nullptr);
    if (list == nullptr) {
        fc_finish_type(t, " (the registry returned no list)");
        return;
    }
    if (!g_item_list && !resolve_list_api(list, g_item_list)) return;
    const int32_t count = reinterpret_cast<ListCountFn>(g_item_list.count_ptr)(
        list, g_item_list.count_info);
    if (count <= 0 || count > kMaxListEntries) {
        fc_finish_type(t, count <= 0 ? "" : " (list too long, not read)");
        return;
    }

    int32_t checks = 0;
    while (g_fc_cursor < count && checks < kFullCensusChecksPerTick) {
        void* item = reinterpret_cast<ListItemFn>(g_item_list.item_ptr)(
            list, g_fc_cursor, g_item_list.item_info);
        const int32_t index = g_fc_cursor;
        ++g_fc_cursor;
        ++checks;
        if (item == nullptr) {
            ++g_fc_unreadable;
            continue;
        }
        ++g_fc_total;
        const std::string name = item_name(item);
        const int32_t owned = owned_count(registry, item_key(item));
        const int32_t offered = is_offered(item);
        if (owned >= 1 || (owned == 0 && is_implicitly_owned(name))) {
            ++g_fc_owned;
        } else if (owned < 0) {
            ++g_fc_unreadable;
        } else {
            ++g_fc_missing;
            if (offered == 1) ++g_fc_missing_offered;
            if (g_fc_logged_missing < kFullCensusLogMissing) {
                ++g_fc_logged_missing;
                LOGI("23.1.3-census-full: %s not owned: '%s'%s", t.label,
                     display_name(name), offered == 1 ? " (offered)" : "");
            }
        }
        if (g_fc_out != nullptr) {
            std::fprintf(g_fc_out, "%" PRId32 "\t%s\t%" PRId32 "\t%s\t%" PRId32
                         "\t%" PRId32 "\n",
                         t.id, t.label, index, name.c_str(), owned, offered);
        }
    }
    if (g_fc_cursor >= count) {
        if (g_fc_out != nullptr) std::fflush(g_fc_out);
        fc_finish_type(t, "");
    }
}

inline void run_sweep() {
    if (!g_armed) return;
    // Redux v7: wall-clock warm-up from the first main-menu tick.
    if (!g_menu_seen || now_us() - g_first_menu_us < kWarmupUs) return;

    if (g_stage == Stage::Idle) {
        if (now_us() < g_next_sweep_us) return;
        begin_pass();
    }

    // The stock grant transaction notifies the Progress service, so it has to
    // be alive before the first write.
    if (!progress_ready()) return;

    if (g_stage == Stage::Census) {
        run_census();
        return;
    }

    if (g_stage == Stage::Probe) {
        run_probe();
        return;
    }

    void* registry = registry_instance();
    if (registry == nullptr) return;

    const int32_t type = kSweptTypes[g_slot];
    // A finished type costs nothing now: no list fetch, no owned checks.
    if (!is_target_type(type) || g_items_of_type == nullptr ||
        g_type_done[g_slot]) {
        advance_slot();
        return;
    }

    void* list = g_items_of_type(registry, type, nullptr);
    if (list == nullptr) {
        advance_slot();
        return;
    }
    if (!g_item_list && !resolve_list_api(list, g_item_list)) return;

    const int32_t total = reinterpret_cast<ListCountFn>(g_item_list.count_ptr)(
        list, g_item_list.count_info);
    if (total <= 0 || total > kMaxListEntries) {
        if (total > kMaxListEntries) {
            LOGW("23.1.3-hidden-items: registry list for %s reports %" PRId32
                 " entries; skipped as implausible",
                 type_label(type), total);
        }
        advance_slot();
        return;
    }

    // Redux v7: announce the category once when the sweep starts working on it.
    if (g_cursor == 0 && g_progress_slot != g_slot) {
        g_progress_slot = g_slot;
        log_progress("now granting", g_slot);
        save_progress(type_label(type));
    }

    const bool dump_type = kDumpGadgetIds && type == kTypeGadget;
    // A type that is granted whole needs no catalogue lookup at all: the
    // answer cannot change the decision.
    const bool whole_type = grants_whole_type(type);
    int32_t checks = 0;

    while (g_cursor < total && checks < kChecksPerTick) {
        void* item = reinterpret_cast<ListItemFn>(g_item_list.item_ptr)(
            list, g_cursor, g_item_list.item_info);
        void* key = item_key(item);
        const int32_t owned = owned_count(registry, key);

        const bool need_name = dump_type || owned == 0;
        const std::string name = need_name ? item_name(item) : std::string();
        const int32_t offered =
            (need_name && (dump_type || !whole_type)) ? is_offered(item) : -1;

        // Already proven to be owned without an inventory record: never pay
        // for it a second time.
        const bool implicit = (owned == 0) && is_implicitly_owned(name);
        const bool grant_it =
            (owned == 0) && !implicit && wants_grant(type, offered, name);

        // A grant is the only expensive step, so it waits for its budget. The
        // cursor stays put, and this definition is retried on a later frame.
        if (grant_it && (!grant_allowed_now() || frame_budget_spent())) return;

        ++g_seen;
        ++g_type_seen;
        ++g_cursor;
        ++checks;

        if (dump_type && g_dumped < kDumpLimit) {
            ++g_dumped;
            LOGI("23.1.3-hidden-items: gadget definition '%s' (%s, owned %"
                 PRId32 ")",
                 display_name(name),
                 offered == 1 ? "offered" : (offered == 0 ? "not offered"
                                                          : "catalogue unknown"),
                 owned);
        }

        if (owned >= 1) {
            ++g_already_owned;
            ++g_type_owned;
            g_consecutive_failures = 0;
            continue;
        }
        if (implicit) {
            // Present and usable in game, so it counts as owned.
            ++g_already_owned;
            ++g_type_owned;
            ++g_implicit_skipped;
            continue;
        }
        if (owned < 0) {
            ++g_failed;
            ++g_consecutive_failures;
            if (g_consecutive_failures >= kMaxConsecutiveFailures) break;
            continue;
        }
        if (!grant_it) {
            ++g_offered_skipped;
            continue;
        }

        ++g_candidates;
        ++g_type_hidden;
        grant_missing(registry, key, type, name);

        if (g_consecutive_failures >= kMaxConsecutiveFailures) break;

        // Cheap grants keep going inside this frame; the moment the frame
        // budget is gone the sweep suspends here and resumes next frame.
        if (frame_budget_spent()) return;
    }

    if (g_consecutive_failures >= kMaxConsecutiveFailures) {
        LOGW("23.1.3-hidden-items: %" PRId32 " consecutive grants left the"
             " owned count unchanged; disarming (granted=%" PRId32 " total)",
             g_consecutive_failures, g_total_granted);
        g_armed = false;
        // Redux v7: keep what was achieved; the next launch re-counts from the
        // game's records and resumes.
        log_progress("disarmed after repeated unregistered grants", g_slot);
        save_progress(type_label(type));
        return;
    }

    if (g_cursor >= total) advance_slot();
}

// ------------------------------------------------------------- installation

// Proves that `base` really is the verified 23.1.3 libil2cpp.so image: an
// unambiguous target resolved through metadata must land on its recorded RVA.
// Only then may the overloaded registry entry points be taken by RVA.
inline bool verify_image(uintptr_t base, const Managed& target, uintptr_t rva,
                         const char* label) {
    const auto expected = reinterpret_cast<void*>(base + rva);
    if (target.ptr == expected) return true;
    LOGE("23.1.3-hidden-items: %s is at %p but RVA 0x%08" PRIxPTR " maps to"
         " %p; this is not the verified 23.1.3 ARM64 image",
         label, target.ptr, rva, expected);
    return false;
}

inline bool install(uintptr_t il2cpp_base) {
    if (g_installed) return true;

    bool resolved = true;
    resolved &= bind(g_registry_instance, kNamespace, kRegistryClass,
                     kRegistryInstance, 0);
    resolved &= bind(g_progress_service, kProgressNs, kProgressService,
                     kProgressInstance, 0);
    resolved &= bind(g_category_items, kNamespace, kCatalogClass,
                     kCatalogByCategory, 2);
    resolved &= bind(g_entry_key, kNamespace, kCatalogClass, kEntryKey, 1);
    resolved &= bind(g_category_type, kNamespace, kCatalogClass, kCategoryType,
                     1);
    if (!resolved) {
        LOGE("23.1.3-hidden-items: metadata does not match the expected 23.1.3"
             " build; nothing was armed");
        return false;
    }

    g_key_field = il2cpp::find_field(kNamespace, kItemBaseClass, kItemKeyField);
    g_name_field =
        il2cpp::find_field(kNamespace, kItemBaseClass, kItemNameField);
    if (g_key_field == nullptr) {
        LOGE("23.1.3-hidden-items: the base item key field is missing; nothing"
             " was armed");
        return false;
    }

    lv2::g_base = il2cpp_base;
    if (il2cpp_base == 0u) {
        LOGE("23.1.3-hidden-items: libil2cpp.so base address is unknown; the"
             " inventory grant cannot be armed");
        return false;
    }
    if (!verify_image(il2cpp_base, g_registry_instance, kRegistryInstanceRva,
                      "the item registry singleton") ||
        !verify_image(il2cpp_base, g_category_items, kCatalogByCategoryRva,
                      "the category catalogue getter") ||
        !verify_image(il2cpp_base, g_entry_key, kEntryKeyRva,
                      "the catalogue entry key accessor") ||
        !verify_image(il2cpp_base, g_category_type, kCategoryTypeRva,
                      "the category type mapper")) {
        return false;
    }

    g_items_of_type = reinterpret_cast<RegistryItemsOfTypeFn>(
        reinterpret_cast<void*>(il2cpp_base + kRegistryItemsOfTypeRva));
    g_registry_count = reinterpret_cast<RegistryCountFn>(
        reinterpret_cast<void*>(il2cpp_base + kRegistryCountRva));
    g_registry_grant = reinterpret_cast<RegistryGrantFn>(
        reinterpret_cast<void*>(il2cpp_base + kRegistryGrantRva));
    g_find_by_id = reinterpret_cast<RegistryFindByIdFn>(
        reinterpret_cast<void*>(il2cpp_base + kRegistryFindByIdRva));
    g_catalog_entry = reinterpret_cast<CatalogEntryForItemFn>(
        reinterpret_cast<void*>(il2cpp_base + kCatalogEntryForItemRva));

    // Redux v7: continue from the previous sessions' record. Only counters and
    // the "owned without a record" names are carried over; what the player
    // owns is always re-read from the game by the census.
    provisioning_state_2313::load();
    g_lifetime_base = provisioning_state_2313::get_int("lifetime_granted", 0);
    provisioning_state_2313::set_int(
        "sessions", provisioning_state_2313::get_int("sessions", 0) + 1);
    for (const std::string& name : provisioning_state_2313::implicit_names()) {
        if (!is_implicitly_owned(name) &&
            static_cast<int32_t>(g_implicit_owned.size()) < kMaxImplicitOwned) {
            g_implicit_owned.push_back(name);
        }
    }

    begin_pass();
    g_armed = true;
    g_installed = true;
    LOGI("23.1.3-hidden-items: armed: %s are granted through the stock item"
         " inventory, starting %" PRIu64 " ms after the main menu is first"
         " reached (bulk budget %" PRIu64 " us and max %" PRId32
         " transactions per tick, steady state %" PRIu64 " us and %" PRId32
         ", backoff only above %" PRIu64 " us, skins %s); a definition the"
         " build owns without an inventory record is remembered and never"
         " re-attempted, and a type with nothing left to grant is not walked"
         " again",
         grant_scope_label(), static_cast<uint64_t>(kWarmupUs / 1000u), kBurstBudgetUs,
         kBurstGrantsPerFrame, kGrantBudgetUs, kGrantsPerFrameCap,
         kGrantStallUs, kIncludeSkins ? "included" : "excluded");
    LOGI("23.1.3-provisioning: v7 armed (session %" PRId64 ", lifetime granted"
         " so far %" PRId64 ", %zu definitions known to be owned without a"
         " record); ticks from the main menu and, through FriendsController,"
         " from every other menu screen; idle while a match is joined or"
         " played",
         provisioning_state_2313::get_int("sessions", 1), g_lifetime_base,
         g_implicit_owned.size());
    return true;
}

inline void pump() {
    if (!g_installed) return;
    ++g_frames;
    g_frame_spent_us = 0u;
    g_grants_this_frame = 0;
    run_sweep();
    run_full_census();  // Redux v7.2: read-only, independent of the sweep
}

// PUN ClientState values (PUN 1.91) in which the client is on its way to, in,
// or leaving a game-server room, i.e. a match: ConnectingToGameserver (6),
// ConnectedToGameserver (7), Joining (8), Joined (9), Leaving (10),
// DisconnectingFromGameserver (11), QueuedComingFromGameserver (13).
inline bool in_match_state(int32_t state) {
    return (state >= 6 && state <= 11) || state == 13;
}

inline void tick_from_main_menu() {
    if (!g_installed) return;
    const uint64_t now = now_us();
    if (!g_menu_seen) {
        g_menu_seen = true;
        g_first_menu_us = now;
    }
    g_last_menu_tick_us = now;
    ++g_menu_ticks;
    if (g_paused_for_match) {
        g_paused_for_match = false;
        LOGI("23.1.3-provisioning: back on the main menu; provisioning resumed");
    }
    pump();
}

// Redux v7: any-screen driver, fed by FriendsController.Update through
// redux_tick_bus. It never runs before the main menu has been reached once
// (the game is fully initialised by then), never in the same frame as the
// main-menu driver, and never while a match is being joined or played.
inline void tick_from_any_screen(int32_t photon_state) {
    if (!g_installed || !g_armed || !g_menu_seen) return;
    const uint64_t now = now_us();
    if (now - g_last_menu_tick_us < kSecondaryMenuQuietUs) return;

    if (in_match_state(photon_state)) {
        if (!g_paused_for_match) {
            g_paused_for_match = true;
            log_progress("paused for a match", g_slot);
            save_progress(nullptr);
        }
        return;
    }
    if (g_paused_for_match) {
        g_paused_for_match = false;
        LOGI("23.1.3-provisioning: match over (state %" PRId32 "); provisioning"
             " resumed",
             photon_state);
    }
    ++g_secondary_ticks;
    if (g_secondary_ticks == 1u) {
        LOGI("23.1.3-provisioning: ticking from a menu screen other than the"
             " main menu (photon state %" PRId32 ")",
             photon_state);
    }
    pump();
}

}  // namespace detail

// Arms the hidden weapon / wear / gadget unlock. `il2cpp_base` is the load
// address of libil2cpp.so.
inline bool install_hooks(uintptr_t il2cpp_base) {
    const bool ok = detail::install(il2cpp_base);
    // Redux v7: lend the sweep the FriendsController tick (every screen).
    if (ok) redux_tick_bus::set_secondary(&detail::tick_from_any_screen);
    return ok;
}

// Driven once per main-menu frame from progression_2313's MainMenuController
// .Update hook. Since Redux v7 the sweep additionally ticks from every other
// menu screen through redux_tick_bus (see tick_from_any_screen).
inline void pump_from_main_menu() { detail::tick_from_main_menu(); }

}  // namespace hidden_items_2313
