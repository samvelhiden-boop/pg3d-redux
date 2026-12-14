#pragma once

#include <dlfcn.h>
#include <unistd.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "exception_trace_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"

// v11.46: bots get their own random loadout and a sharper AI.
//
// Why every bot carried the same guns: PlayerBotEntity.Initialize (0x3C6DC50)
// equips, one by one, every weapon of AIBotController.<weapons>() (0x2147E40),
// which is the "weapons" list of the AILevelSettings row of the bot's AI tier
// (<aiConfig>.<weapons>(int) 0x4558168). bots_trace_2313 forces every bot to
// tier 3, so every bot got the very same list. (Only when that list is empty
// does the stock code roll six random "Weapon<N>" prefabs.)
//
// Fix: the getter is hooked and answers a fresh List<string> per bot: one
// random weapon per armory tab (Primary, Backup, Melee, Special, Sniper,
// Heavy), drawn from every ItemRecord (static list getter 0x1ECDCBC). The list
// holds prefab names (ItemRecord._prefabName), because the stock consumer
// resolves them through the prefab-name dictionary (0x1ECEE88, statics +0x30).
// Mode-only and Royale weapons are left out (see excluded()).
//
// The AI: every AILevelSettings row of both config dictionaries (config +0x10
// and +0x18, picked by a GameConnect flag in 0x4555600) gets the switches that
// make a bot fight like a player (dodge, jump, switch targets, grenades, pick
// up bonuses, melee up close) and a tighter aim. The aim spread of a shot is
// Random.Range(-k*d, k*d) with k = maxRandomValueForAim / (2*const) (see
// AIBotController 0x214541C / 0x2146880), so a smaller value aims better.
//
// Every value can be changed without a rebuild in
//   /storage/emulated/<user>/Android/data/com.pixel.gun3d/files/redux-bots.txt
// one "key=value" per line, '#' starts a comment:
//   loadout=random | stock        random per bot (default) or the stock list
//   aim=0.5                       multiplier for maxRandomValueForAim
//   turn=1.5                      multiplier for rotationSpeedMin/MaxSkirmish
//   <AILevelSettings field>=value float fields are set; int fields are chances
//                                 in percent, raised to at least the value,
//                                 e.g. throwGrenade=50; "=0!" forces exactly 0
// The file is read when the first bot of a session spawns.
namespace bots_loadout_2313 {
namespace detail {

using MethodInfo = void;
using WeaponsFn = void* (*)(void*, const MethodInfo*);

inline constexpr uintptr_t kWeaponsRva = 0x2147E40u;
inline constexpr uintptr_t kRecordsRva = 0x1ECDCBCu;
inline constexpr uintptr_t kConfigRva = 0x4555588u;
inline constexpr const char* kBotNs = "PlayerBot";
inline constexpr const char* kAiBotController = "AIBotController";
inline constexpr const char* kWeapons = u8"丛丂丘不专丘上丈一";
inline constexpr const char* kRecordsClass = u8"丆丛专丙丄不丌且丈";
inline constexpr const char* kRecords = u8"专丕下世丆下丞丒丛";
inline constexpr const char* kConfigClass = u8"丘丄丅丞丘东业且七";
inline constexpr const char* kConfig = u8"下丌丑丁下丟丛丘上";

inline constexpr int kTabs = 6;
// il2cpp type kinds
inline constexpr int kBool = 0x02, kI4 = 0x08, kR4 = 0x0c, kString = 0x0e,
                     kValueType = 0x11;

inline WeaponsFn g_weapons = nullptr;
inline void* g_records_info = nullptr;
inline void* g_config_info = nullptr;

inline const void* (*g_field_get_type)(void*) = nullptr;
inline size_t (*g_field_get_offset)(void*) = nullptr;
inline int (*g_type_get_type)(const void*) = nullptr;
inline void* (*g_array_new)(void*, uintptr_t) = nullptr;
inline void (*g_wbarrier)(void*, void**, void*) = nullptr;

// ------------------------------------------------------------------ settings
struct Settings {
    bool random_loadout = true;
    float aim = 0.5f;
    float turn = 1.5f;
    std::vector<std::pair<std::string, std::string>> fields;
};

inline void default_fields(Settings& s) {
    // The behaviour "switches" of AILevelSettings are int chances in percent:
    // the stock getters (e.g. 0x45578AC) answer Random.Range(0, 101) <= value.
    // Int values here are minimums: a stock row that already has more keeps it.
    static const std::pair<const char*, const char*> kChances[] = {
        {"dodge", "80"},          {"dodgeWithMelee", "80"},
        {"jumpOnDodje", "60"},    {"jumpOnDodjeWithMelee", "60"},
        {"switchOnTarget", "70"}, {"switchOnTargetWhenHaveTarget", "40"},
        {"takeMeleeWeapon", "80"}, {"goForBonus", "60"},
        {"rotateWhenStand", "100"}, {"doDamageOnShoot", "60"},
        {"changeWeaponOnReload", "70"}, {"throwGrenade", "30"},
    };
    for (const auto& kv : kChances) s.fields.emplace_back(kv.first, kv.second);
}

inline std::string trim(const std::string& v) {
    const size_t a = v.find_first_not_of(" \t\r\n");
    const size_t b = v.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}

inline Settings load_settings() {
    Settings s;
    default_fields(s);
    char path[160];
    std::snprintf(path, sizeof(path),
                  "/storage/emulated/%u/Android/data/com.pixel.gun3d/files/redux-bots.txt",
                  static_cast<unsigned>(getuid()) / 100000u);
    FILE* f = std::fopen(path, "r");
    if (f == nullptr) {
        LOGI("23.1.3-bot-loadout: no %s; built-in settings", path);
        return s;
    }
    char line[256];
    int applied = 0;
    while (std::fgets(line, sizeof(line), f) != nullptr) {
        std::string l = line;
        const size_t hash = l.find('#');
        if (hash != std::string::npos) l.resize(hash);
        const size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(l.substr(0, eq));
        const std::string value = trim(l.substr(eq + 1));
        if (key.empty() || value.empty()) continue;
        ++applied;
        if (key == "loadout") {
            s.random_loadout = value != "stock";
        } else if (key == "aim") {
            s.aim = std::strtof(value.c_str(), nullptr);
        } else if (key == "turn") {
            s.turn = std::strtof(value.c_str(), nullptr);
        } else {
            bool replaced = false;
            for (auto& kv : s.fields) {
                if (kv.first == key) { kv.second = value; replaced = true; }
            }
            if (!replaced) s.fields.emplace_back(key, value);
        }
    }
    std::fclose(f);
    LOGI("23.1.3-bot-loadout: %s read, %d setting(s)", path, applied);
    return s;
}

inline Settings g_settings;
inline bool g_settings_loaded = false;

// ------------------------------------------------------------------ helpers
inline std::string utf8(void* s) { return il2cpp::to_utf8(s, 96u); }

inline const char* class_name(void* obj) {
    if (obj == nullptr) return "<null>";
    const char* n = il2cpp::class_get_name(il2cpp::object_get_class(obj));
    return n != nullptr ? n : "?";
}

struct Field {
    void* field = nullptr;
    size_t offset = 0;
    int kind = 0;
    explicit operator bool() const { return field != nullptr; }
};

inline Field field_of(void* obj, const char* name) {
    Field f;
    if (obj == nullptr) return f;
    f.field = il2cpp::class_get_field_from_name(il2cpp::object_get_class(obj), name);
    if (f.field == nullptr) return f;
    f.offset = g_field_get_offset(f.field);
    f.kind = g_type_get_type(g_field_get_type(f.field));
    return f;
}

template <typename T>
inline T& at(void* obj, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<char*>(obj) + offset);
}

inline bool read_bool(void* obj, const Field& f) {
    return f && f.kind == kBool && at<uint8_t>(obj, f.offset) != 0u;
}

// ------------------------------------------------------------------ the pool
struct Pool {
    bool built = false;
    std::vector<void*> tab[kTabs];  // managed prefab-name strings
};
inline Pool g_pool;

inline bool excluded(const std::string& tag) {
    // Mode-only weapons (Monster Hunting mech, mutants, tanks, Block Crash) and
    // Royale shovels: they belong to their own modes.
    for (const char* bad : {"shovel", "MechBody", "tank_turret", "mutant",
                            "monster_hand", "zombie_head", "block_"}) {
        if (tag.find(bad) != std::string::npos) return true;
    }
    return false;
}

inline std::string files_dir() {
    char dir[96];
    std::snprintf(dir, sizeof(dir), "/storage/emulated/%u/Android/data/com.pixel.gun3d/files",
                  static_cast<unsigned>(getuid()) / 100000u);
    return dir;
}

// tag -> armory tab from redux-weapon-tabs.tsv (written by hidden_items_2313
// from the catalogue entries, proven on the device: "index name category tab
// owned"). Empty when the file is missing.
inline std::unordered_map<std::string, int32_t> read_tabs() {
    std::unordered_map<std::string, int32_t> tabs;
    FILE* f = std::fopen((files_dir() + "/redux-weapon-tabs.tsv").c_str(), "r");
    if (f == nullptr) {  // public builds do not write it
        static constexpr char kTabsText[] =
#include "weapon-tabs.tsv.inc"
            ;
        for (const char* p = kTabsText; *p != '\0';) {
            const char* tab = std::strchr(p, '\t');
            if (tab == nullptr) break;
            tabs[std::string(p, tab)] = static_cast<int32_t>(std::strtol(tab + 1, nullptr, 10));
            const char* end = std::strchr(tab, '\n');
            if (end == nullptr) break;
            p = end + 1;
        }
        return tabs;
    }
    char line[256];
    while (std::fgets(line, sizeof(line), f) != nullptr) {
        char* name = std::strchr(line, '\t');
        if (name == nullptr) continue;
        ++name;
        char* cat = std::strchr(name, '\t');
        if (cat == nullptr) continue;
        *cat++ = '\0';
        char* end = nullptr;
        const long c = std::strtol(cat, &end, 10);
        if (end != cat) tabs[name] = static_cast<int32_t>(c);
    }
    std::fclose(f);
    return tabs;
}

inline void build_pool() {
    g_pool.built = true;
    void* list = nullptr;
    if (!exception_trace_2313::invoke(g_records_info, nullptr, nullptr,
                                      "bot-loadout records", &list) ||
        list == nullptr) {
        LOGE("23.1.3-bot-loadout: weapon records unavailable; stock loadouts");
        return;
    }
    void* items = at<void*>(list, 0x10);
    const int32_t size = at<int32_t>(list, 0x18);
    if (items == nullptr || size <= 0) {
        LOGE("23.1.3-bot-loadout: weapon records empty; stock loadouts");
        return;
    }
    void* first = at<void*>(items, 0x20);
    const Field category = field_of(first, "categoryNabor");
    const Field prefab = field_of(first, "_prefabName");
    const Field tag = field_of(first, "_tag");
    const Field royale = field_of(first, "isRoyale");
    const Field spleef = field_of(first, "isSpleef");
    const Field campaign = field_of(first, "campaignOnly");
    const Field grenade = field_of(first, "isGrenadeWeapon");
    const auto tabs = read_tabs();
    const bool record_category =
        category && (category.kind == kI4 || category.kind == kValueType);
    if (!prefab || !tag || prefab.kind != kString ||
        (tabs.empty() && !record_category)) {
        LOGE("23.1.3-bot-loadout: no weapon tabs (tsv %zu rows, categoryNabor "
             "kind %d, prefab kind %d); stock loadouts",
             tabs.size(), category.kind, prefab.kind);
        return;
    }
    int skipped = 0, bad_category = 0, disagree = 0;
    for (int32_t i = 0; i < size; ++i) {
        void* r = at<void*>(items, 0x20 + 8u * static_cast<size_t>(i));
        if (r == nullptr) continue;
        void* name = at<void*>(r, prefab.offset);
        const std::string t = utf8(at<void*>(r, tag.offset));
        if (name == nullptr || il2cpp::string_length(name) <= 0 ||
            read_bool(r, royale) || read_bool(r, spleef) ||
            read_bool(r, campaign) || read_bool(r, grenade) || excluded(t)) {
            ++skipped;
            continue;
        }
        int32_t c = -1;
        const int32_t own = record_category ? at<int32_t>(r, category.offset) : -1;
        const auto it = tabs.find(t);
        if (it != tabs.end()) {
            c = it->second;
            if (record_category && own != c) ++disagree;
        } else if (tabs.empty()) {
            c = own;
        }
        if (c < 0 || c >= kTabs) { ++bad_category; continue; }
        g_pool.tab[c].push_back(name);  // the records are statically rooted
    }
    LOGI("23.1.3-bot-loadout: tabs from %s (%zu tsv rows, categoryNabor "
         "disagrees on %d)", tabs.empty() ? "categoryNabor" : "tsv",
         tabs.size(), disagree);
    LOGI("23.1.3-bot-loadout: %" PRId32 " records, %d left out, %d without a "
         "tab; pool Primary %zu Backup %zu Melee %zu Special %zu Sniper %zu "
         "Heavy %zu",
         size, skipped, bad_category, g_pool.tab[0].size(),
         g_pool.tab[1].size(), g_pool.tab[2].size(), g_pool.tab[3].size(),
         g_pool.tab[4].size(), g_pool.tab[5].size());
}

inline std::mt19937& rng() {
    static std::mt19937 r(static_cast<uint32_t>(std::time(nullptr)) ^
                          static_cast<uint32_t>(getpid()));
    return r;
}

// A fresh List<string> of the same class as the stock list, or nullptr.
inline void* random_list(void* stock) {
    void* list_class = il2cpp::object_get_class(stock);
    const Field items_field = field_of(stock, "_items");
    const Field size_field = field_of(stock, "_size");
    void* string_class = il2cpp::find_class("System", "String");
    if (!items_field || !size_field || string_class == nullptr) {
        static bool told = false;
        if (!told) {
            told = true;
            LOGE("23.1.3-bot-loadout: List<string> layout unknown "
                 "(items=%d size=%d string=%d); stock loadouts",
                 items_field ? 1 : 0, size_field ? 1 : 0,
                 string_class != nullptr ? 1 : 0);
        }
        return nullptr;
    }
    std::vector<void*> picks;
    for (int t = 0; t < kTabs; ++t) {
        const auto& pool = g_pool.tab[t];
        if (pool.empty()) continue;
        std::uniform_int_distribution<size_t> d(0, pool.size() - 1);
        picks.push_back(pool[d(rng())]);
    }
    if (picks.empty()) return nullptr;
    void* array = g_array_new(string_class, picks.size());
    void* list = il2cpp::object_new(list_class);
    if (array == nullptr || list == nullptr) return nullptr;
    for (size_t i = 0; i < picks.size(); ++i) {
        void** slot = reinterpret_cast<void**>(static_cast<char*>(array) + 0x20 + 8u * i);
        if (g_wbarrier != nullptr) g_wbarrier(array, slot, picks[i]);
        else *slot = picks[i];
    }
    void** items_slot = &at<void*>(list, items_field.offset);
    if (g_wbarrier != nullptr) g_wbarrier(list, items_slot, array);
    else *items_slot = array;
    at<int32_t>(list, size_field.offset) = static_cast<int32_t>(picks.size());
    return list;
}

// ------------------------------------------------------------------ the AI
inline std::unordered_set<void*> g_tuned;

inline void set_field(void* obj, const Field& f, const std::string& value) {
    if (f.kind == kBool) {
        at<uint8_t>(obj, f.offset) = (value == "1" || value == "true") ? 1u : 0u;
    } else if (f.kind == kI4) {
        // A chance in percent: raise to at least the value ("=N!" forces N).
        const int32_t v = static_cast<int32_t>(std::strtol(value.c_str(), nullptr, 10));
        int32_t& cur = at<int32_t>(obj, f.offset);
        cur = (!value.empty() && value.back() == '!') ? v : (cur > v ? cur : v);
    } else if (f.kind == kR4) {
        at<float>(obj, f.offset) = std::strtof(value.c_str(), nullptr);
    }
}

inline float read_float(void* obj, const Field& f) {
    return f && f.kind == kR4 ? at<float>(obj, f.offset) : -1.0f;
}

inline void tune_row(int32_t level, void* row) {
    if (!g_tuned.insert(row).second) return;
    const Field aim = field_of(row, "maxRandomValueForAim");
    const Field aim_min = field_of(row, "minRandomValueForAim");
    const Field turn_min = field_of(row, "rotationSpeedMinSkirmish");
    const Field turn_max = field_of(row, "rotationSpeedMaxSkirmish");
    const Field range = field_of(row, "attackRange");
    char before[160];
    std::snprintf(before, sizeof(before),
                  "aim %.2f..%.2f turn %.1f..%.1f range %.1f",
                  read_float(row, aim_min), read_float(row, aim),
                  read_float(row, turn_min), read_float(row, turn_max),
                  read_float(row, range));
    if (aim && aim.kind == kR4 && g_settings.aim > 0.0f) {
        at<float>(row, aim.offset) *= g_settings.aim;
    }
    for (const Field* t : {&turn_min, &turn_max}) {
        if (*t && t->kind == kR4 && g_settings.turn > 0.0f) {
            at<float>(row, t->offset) *= g_settings.turn;
        }
    }
    std::string was;
    for (const auto& kv : g_settings.fields) {
        const Field f = field_of(row, kv.first.c_str());
        if (!f) {
            if (level == 0) {
                LOGW("23.1.3-bot-loadout: AILevelSettings has no field %s",
                     kv.first.c_str());
            }
            continue;
        }
        char one[48];
        if (f.kind == kI4) {
            const int32_t old = at<int32_t>(row, f.offset);
            set_field(row, f, kv.second);
            std::snprintf(one, sizeof(one), "%s%d>%d", was.empty() ? "" : " ",
                          old, at<int32_t>(row, f.offset));
        } else {
            std::snprintf(one, sizeof(one), "%s<kind %d>", was.empty() ? "" : " ", f.kind);
            set_field(row, f, kv.second);
        }
        was += one;
    }
    LOGI("23.1.3-bot-loadout: AI tier %" PRId32 " tuned (was %s, switches %s; "
         "aim x%.2f turn x%.2f)",
         level, before, was.c_str(), g_settings.aim, g_settings.turn);
}

inline void tune_dictionary(void* dict) {
    Field entries = field_of(dict, "_entries");
    if (!entries) entries = field_of(dict, "entries");
    Field count = field_of(dict, "_count");
    if (!count) count = field_of(dict, "count");
    if (!entries || !count) {
        static bool told = false;
        if (!told) {
            told = true;
            LOGW("23.1.3-bot-loadout: %s has no entries/count field; AI stock",
                 class_name(dict));
        }
        return;
    }
    void* array = at<void*>(dict, entries.offset);
    const int32_t n = at<int32_t>(dict, count.offset);
    if (array == nullptr) return;
    const uint64_t length = at<uint64_t>(array, 0x18);
    // Entry<int, ref> = {int hashCode; int next; int key; ref value}: 24 bytes.
    for (int32_t i = 0; i < n && static_cast<uint64_t>(i) < length; ++i) {
        char* e = static_cast<char*>(array) + 0x20 + 24u * static_cast<size_t>(i);
        void* row = *reinterpret_cast<void**>(e + 16);
        if (row == nullptr || std::strcmp(class_name(row), "AILevelSettings") != 0) {
            continue;
        }
        tune_row(*reinterpret_cast<int32_t*>(e + 8), row);
    }
}

inline void tune_ai() {
    void* config = nullptr;
    if (!exception_trace_2313::invoke(g_config_info, nullptr, nullptr,
                                      "bot-loadout config", &config) ||
        config == nullptr) {
        return;
    }
    // Both dictionaries: 0x4555600 picks +0x10 or +0x18 by a GameConnect flag.
    for (size_t off : {size_t{0x10}, size_t{0x18}}) {
        void* dict = at<void*>(config, off);
        if (dict != nullptr &&
            std::strncmp(class_name(dict), "Dictionary", 10) == 0) {
            tune_dictionary(dict);
        }
    }
}

// ------------------------------------------------------------------ the hook
inline uint32_t g_calls = 0;

void* weapons_hook(void* self, const MethodInfo* method) {
    void* stock = g_weapons(self, method);
    if (!g_settings_loaded) {
        g_settings_loaded = true;
        g_settings = load_settings();
    }
    tune_ai();  // rows already tuned are skipped
    if (stock == nullptr || !g_settings.random_loadout) return stock;
    if (!g_pool.built) build_pool();
    void* list = random_list(stock);
    if (list == nullptr) return stock;
    ++g_calls;
    if (g_calls <= 24u) {
        std::string names;
        void* array = at<void*>(list, 0x10);
        const int32_t n = at<int32_t>(list, 0x18);
        for (int32_t i = 0; i < n; ++i) {
            if (i != 0) names += ", ";
            names += utf8(at<void*>(array, 0x20 + 8u * static_cast<size_t>(i)));
        }
        LOGI("23.1.3-bot-loadout: bot #%" PRIu32 " gets %s", g_calls,
             names.c_str());
    }
    return list;
}

template <typename Fn>
inline void bind(void* lib, Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(dlsym(lib, name));
}

}  // namespace detail

// Installs the random-loadout hook and the AI tuning. Call after
// exception_trace_2313::install (it needs il2cpp_runtime_invoke).
inline bool install(uintptr_t base) {
    using namespace detail;
    void* lib = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
    if (lib != nullptr) {
        bind(lib, g_field_get_type, "il2cpp_field_get_type");
        bind(lib, g_field_get_offset, "il2cpp_field_get_offset");
        bind(lib, g_type_get_type, "il2cpp_type_get_type");
        bind(lib, g_array_new, "il2cpp_array_new");
        bind(lib, g_wbarrier, "il2cpp_gc_wbarrier_set_field");
    }
    void* weapons = il2cpp::find_method_info(kBotNs, kAiBotController, kWeapons, 0);
    g_records_info = il2cpp::find_method_info("", kRecordsClass, kRecords, 0);
    g_config_info = il2cpp::find_method_info("", kConfigClass, kConfig, 0);
    const bool apis = g_field_get_type != nullptr && g_field_get_offset != nullptr &&
                      g_type_get_type != nullptr && g_array_new != nullptr &&
                      exception_trace_2313::g_invoke != nullptr;
    const bool found = base != 0u && weapons != nullptr && g_records_info != nullptr &&
                       g_config_info != nullptr &&
                       il2cpp::method_pointer(weapons) ==
                           reinterpret_cast<void*>(base + kWeaponsRva) &&
                       il2cpp::method_pointer(g_records_info) ==
                           reinterpret_cast<void*>(base + kRecordsRva) &&
                       il2cpp::method_pointer(g_config_info) ==
                           reinterpret_cast<void*>(base + kConfigRva);
    if (!apis || !found) {
        LOGE("23.1.3-bot-loadout: %s; bots left stock",
             !apis ? "il2cpp exports missing" : "targets not found or moved");
        return false;
    }
    const bool ok = hook::install({kBotNs, kAiBotController, kWeapons, 0},
                                  reinterpret_cast<void*>(&weapons_hook),
                                  reinterpret_cast<void**>(&g_weapons), false);
    LOGI("23.1.3-bot-loadout: random loadouts + AI tuning %s",
         ok ? "hooked" : "NOT hooked");
    return ok;
}

}  // namespace bots_loadout_2313
