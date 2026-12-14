#pragma once

// -----------------------------------------------------------------------------
// 23.1.3 (ARM64) -- game modes (v11.43).
//
// With few people online every mode but Team Fight and Deathmatch waited for players
// for ever. Bots now also enter the other shooting modes, and the modes bots cannot
// play start without opponents. All modes connect as one Photon application version
// (the stock one per mode exhausts the cloud's limit); the matchmaking lobby carries
// the mode instead.
// -----------------------------------------------------------------------------

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <set>
#include <string>

#include "arena_2313.h"
#include "il2cpp.h"
#include "log.h"
#include "photon_2313.h"
#include "shadowhook.h"

namespace game_modes_2313 {
namespace detail {

// "<scene>_<mode>" of the bot path prefabs in the client.
inline const char* const kPaths[] = {
    "alien_planet2_teamfight",
    "ants_deathmatch",
    "ants_teamfight",
    "aqua_park_deathmatch",
    "aqua_park_teamfight",
    "area52labs_capturepoints",
    "area52labs_deathmatch",
    "area52labs_teamfight",
    "assault2_deathmatch",
    "assault2_teamfight",
    "aztec3_deathmatch",
    "aztec3_teamduel",
    "aztec3_teamfight",
    "aztec_old_teamfight",
    "barge_teamduel",
    "biohazard_deathmatch",
    "candyland2_deathmatch",
    "candyland2_teamfight",
    "checkmate_deathmatch",
    "checkmate_teamfight",
    "china_town_teamfight",
    "christmas_town_22_deathmatch",
    "christmas_town_22_teamfight",
    "clan_fortress01_siege",
    "colapsed_city_deathmatch",
    "colapsed_city_teamfight",
    "coliseum_mp_deathmatch",
    "cube_portals_z_deathmatch",
    "cube_portals_z_teamfight",
    "cube_z_deathmatch",
    "cube_z_teamfight",
    "day_d2_teamfight",
    "developer_scene_teamfight",
    "duel_ghost_town_duel",
    "duelarenaspace_duel",
    "dust_entering_teamfight",
    "dust_teamfight",
    "emperors_palace2_capturepoints",
    "emperors_palace2_flagcapture",
    "emperors_palace2_teamfight",
    "estate_deathmatch",
    "estate_teamfight",
    "facility_teamduel",
    "four_seasons_teamfight",
    "four_seasons_updated_teamfight",
    "ghost_town2_deathmatch",
    "ghost_town2_teamfight",
    "heaven_teamfight",
    "hill_deathmatch",
    "hurricane_shrine_teamfight",
    "ice_palace_christmas_deathmatch",
    "ice_palace_christmas_teamfight",
    "ice_palace_deathmatch",
    "ice_palace_duel_duel",
    "infernal_forge_deathmatch",
    "infernal_forge_teamfight",
    "knife2_deathmatch",
    "knife2_teamfight",
    "mars_station_capturepoints",
    "mars_station_teamduel",
    "mars_station_teamfight",
    "mine_capturepoints",
    "mine_new_teamfight",
    "monster_hunter_deathmatch",
    "monster_hunter_monsterhunter",
    "new_hangar_deathmatch",
    "new_hangar_teamfight",
    "new_tutor_deathmatch",
    "north_pole_deathmatch",
    "nuclearcity_deathmatch",
    "nuclearcity_entering_teamfight",
    "nuclearcity_teamfight",
    "office_capturepoints",
    "office_christmas_teamfight",
    "office_teamfight",
    "office_z_deathmatch",
    "office_z_teamfight",
    "olympus_teamfight",
    "orbital_station_teamfight",
    "paradise_capturepoints",
    "paradise_deathmatch",
    "paradise_teamfight",
    "parkour_deathmatch",
    "parkour_teamfight",
    "parkour_timebattle",
    "pg_gold_teamfight",
    "pool2_deathmatch",
    "pool2_teamfight",
    "pool_deathmatch",
    "pool_entering_teamfight",
    "pool_night_duel",
    "pool_teamfight",
    "portal2_deathmatch",
    "portal2_teamfight",
    "pumpkins2_deathmatch",
    "pumpkins2_teamfight",
    "red_light_team_fight_teamfight",
    "rust_teamfight",
    "sawmill_teamfight",
    "school_deathmatch",
    "shipped_teamfight",
    "ships_night_teamfight",
    "ships_teamfight",
    "sky_islands2_deathmatch",
    "sky_islands2_teamfight",
    "sky_islands_teamfight",
    "sky_islands_updated_teamfight",
    "slender_multy2_deathmatch",
    "slender_multy2_teamfight",
    "sniper_teamfight",
    "space_ships_teamfight",
    "space_teamfight",
    "space_updated_teamfight",
    "spooky_lunapark3_deathmatch",
    "spooky_lunapark3_teamfight",
    "supermarket_2_deathmatch",
    "supermarket_2_teamfight",
    "templ4_winter_teamfight",
    "temple4_teamfight",
    "tokyo_3019_deathmatch",
    "tokyo_3019_flagcapture",
    "tokyo_3019_teamfight",
    "toy_factory_christmas_teamfight",
    "toy_story_deathmatch",
    "toy_story_teamfight",
    "toyfactory3_teamfight",
    "train_robbery_teamfight",
    "train_teamduel",
    "training_deathmatch",
    "two_castles_flagcapture",
    "underwater2_deathmatch",
    "underwater2_flagcapture",
    "underwater2_teamfight",
    "walkingfortress_flagcapture",
    "white_house_deathmatch",
    "white_house_teamfight",
};

inline uintptr_t g_base = 0u;
inline void* g_connect = nullptr;  // GameConnect class

template <typename T>
inline T& at(void* p, size_t o) { return *reinterpret_cast<T*>(static_cast<char*>(p) + o); }

inline int32_t mode() {
    if (g_connect == nullptr) return -1;
    char* st = at<char*>(g_connect, 0xB8);
    return st == nullptr ? -1 : at<int32_t>(st, 0x48);
}

inline int64_t now_ms() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

// How many players, bots included, a mode is filled up to; 0: no bots.
inline int32_t fill(int32_t m) {
    switch (m) {
        case 3: return 8;    // Deadly Games
        case 4: return 10;   // Flag Capture
        case 5: return 10;   // Point Capture
        case 8: return 2;    // Duel
        case 16: return 6;   // Team Strike
        case 17: return 10;  // Escort
        case 19: return 8;   // Sniper Tournament
        case 29: return 6;   // Monster Hunting
        default: return 0;
    }
}

// Modes played without opponents when nobody comes.
inline bool solo(int32_t m) {
    switch (m) {
        case 1: case 9: case 10: case 13: case 14: case 21: case 23: case 38: return true;
        default: return false;
    }
}

inline bool (*o_bots_allowed)(void*) = nullptr;
bool h_bots_allowed(void* mi) { return o_bots_allowed(mi) || fill(mode()) > 0; }

inline int32_t (*o_bot_count)(void*, void*) = nullptr;
int32_t h_bot_count(void* self, void* mi) {
    const int32_t n = o_bot_count(self, mi);
    return n > 0 ? n : fill(mode());
}

// PlayerBotsManager's fill step. The stock one leaves a seat free, so a duel gets no bot.
inline void (*o_bot_fill)(void*, void*) = nullptr;
inline void* g_controller = nullptr;  // GameController class
inline int32_t tables() {             // players with a score table, bots included
    char* st = g_controller == nullptr ? nullptr : at<char*>(g_controller, 0xB8);
    void* c = st == nullptr ? nullptr : at<void*>(st, 0x10);
    void* list = c == nullptr ? nullptr : at<void*>(c, 0x1B8);
    return list == nullptr ? 0 : at<int32_t>(list, 0x18);
}
inline std::set<void*> g_lived;
void h_bot_fill(void* self, void* mi) {
    static void* match = nullptr;
    if (self != match) g_lived.clear();
    match = self;
    if (mode() != 8) return o_bot_fill(self, mi);
    static int64_t alone_since = 0;
    void* bots = at<void*>(self, 0x20);
    if (bots == nullptr || at<int32_t>(bots, 0x18) > 0 || tables() != 1) {
        alone_since = 0;
        return;
    }
    const int64_t now = now_ms();
    if (alone_since == 0) alone_since = now;
    if (now - alone_since < 8000) return;
    alone_since = now;
    void* data = reinterpret_cast<void* (*)(void*, void*)>(g_base + 0x239E1DCu)(self, nullptr);
    if (data != nullptr) {
        reinterpret_cast<void* (*)(void*, void*, void*)>(g_base + 0x239E53Cu)(self, data, nullptr);
        LOGI("23.1.3-modes: duel bot added");
    }
}

// Bots walk along prefab paths named by scene and mode; borrow those of another mode.
inline void* (*o_paths)(void*, void*) = nullptr;
inline bool has_paths(const std::string& key) {
    return std::any_of(std::begin(kPaths), std::end(kPaths),
                       [&](const char* p) { return key == p; });
}
void* h_paths(void* a, void* b) {
    void* name = o_paths(a, b);
    if (name == nullptr || fill(mode()) == 0) return name;
    const std::string s = il2cpp::to_utf8(name);
    constexpr const char* kHead = "PlayerBotPaths_";
    const size_t head = 15, cut = s.rfind('_');
    if (s.compare(0, head, kHead) != 0 || cut == std::string::npos || cut <= head) return name;
    auto low = [](std::string t) {
        for (char& c : t) if (c >= 'A' && c <= 'Z') c += 32;
        return t;
    };
    const std::string scene = s.substr(head, cut - head);
    if (has_paths(low(s.substr(head)))) return name;
    for (const char* m : {"_TeamFight", "_Deathmatch"}) {
        if (!has_paths(low(scene + m))) continue;
        LOGI("23.1.3-modes: bot paths %s -> %s%s", s.c_str(), scene.c_str(), m);
        return il2cpp::string_new((kHead + scene + m).c_str());
    }
    LOGW("23.1.3-modes: no bot paths for %s", s.c_str());
    return name;
}

// RedLightController.FillAllValues: the retired server's numbers, whose absence broke the
// rest of Awake. The map carries good ones.
inline void (*o_red)(void*, void*) = nullptr;
void h_red(void*, void*) {}

// PlayerCountStartCondition.Update: +0x41 starts only when full, +0x44 minimum players.
inline void (*o_start)(void*, void*) = nullptr;
void h_start(void* self, void* mi) {
    static void* last = nullptr;
    const int32_t m = mode();
    if (self != last) {
        last = self;
        LOGI("23.1.3-modes: start condition mode=%d min=%d time=%.0f full=%d byRoom=%d", m,
             at<int32_t>(self, 0x44), at<float>(self, 0x48), at<uint8_t>(self, 0x41),
             at<uint8_t>(self, 0x42));
    }
    if (fill(m) > 0 || solo(m)) {
        at<uint8_t>(self, 0x41) = 0;
        at<int32_t>(self, 0x44) = fill(m) > 0 ? 2 : 1;
    }
    o_start(self, mi);
}

// MiniGamesController.Update: +0x3C is the minimum, stock 3 or 4 in most mini-games.
inline void (*o_mini)(void*, void*) = nullptr;
void h_mini(void* self, void* mi) {
    const int32_t m = mode();
    if (fill(m) > 0 || solo(m)) at<int32_t>(self, 0x3C) = fill(m) > 0 ? 2 : 1;
    o_mini(self, mi);
}

// Team Strike and Escort start with full teams: after a wait, one on each side will do.
struct Wait { void* self = nullptr; int64_t since = 0; };
inline bool waited(Wait& w, void* self, int64_t ms) {
    const int64_t now = now_ms();
    if (w.self != self) w = {self, now};
    return now - w.since >= ms;
}
inline int32_t count(void* self, size_t list) {
    void* l = at<void*>(self, list);
    return l == nullptr ? 0 : at<int32_t>(l, 0x18);
}
inline bool (*o_duel_full)(void*, void*) = nullptr;
bool h_duel_full(void* self, void* mi) {
    static Wait w;
    return o_duel_full(self, mi) ||
           (waited(w, self, 25000) && count(self, 0x48) > 0 && count(self, 0x50) > 0);
}
inline bool (*o_siege_full)(void*, void*) = nullptr;
bool h_siege_full(void* self, void* mi) {
    static Wait w;
    const bool soon = waited(w, self, 30000);
    return o_siege_full(self, mi) ||
           (soon && count(self, 0x40) > 0 && count(self, 0x48) > 0) || waited(w, self, 45000);
}

// Every mode connects with the version string of Team Fight.
void* one_version(void* stock) {
    char* st = g_connect == nullptr ? nullptr : at<char*>(g_connect, 0xB8);
    if (st == nullptr) return stock;
    const int32_t m = at<int32_t>(st, 0x48);
    at<int32_t>(st, 0x48) = 2;
    void* v = reinterpret_cast<void* (*)(void*)>(g_base + 0x14D0AB8u)(nullptr);
    at<int32_t>(st, 0x48) = m;
    static int32_t last = -1;
    if (m != last) {
        last = m;
        LOGI("23.1.3-modes: photon version mode=%d '%s' -> '%s'", m,
             stock ? il2cpp::to_utf8(stock).c_str() : "", v ? il2cpp::to_utf8(v).c_str() : "");
    }
    return v != nullptr ? v : stock;
}

// A bot's table belongs to the room, not to a player: the bets of a duel and the
// character of an Escort seat ask for its owner and throw.
inline void (*o_bets)(void*, void*) = nullptr;
void h_bets(void* self, void* mi) {
    void* opp = at<void*>(self, 0x80);
    if (opp != nullptr && at<uint8_t>(opp, 0x165) != 0) {
        at<uint8_t>(self, 0x8F) = at<uint8_t>(self, 0x90) = 0;
        return;
    }
    o_bets(self, mi);
}
inline void (*o_seat)(void*, void*, void*) = nullptr;
void h_seat(void* self, void* table, void* mi) {
    if (table != nullptr && at<uint8_t>(table, 0x165) != 0) return;
    o_seat(self, table, mi);
}

// Bots spawn while a match runs, told by the common match clock; these modes keep
// their own.
inline void* instance(const char* klass, size_t field) {
    void* k = il2cpp::find_class("", klass);
    char* st = k == nullptr ? nullptr : at<char*>(k, 0xB8);
    return st == nullptr ? nullptr : at<void*>(st, field);
}
inline bool (*o_running)(void*, void*) = nullptr;
bool h_running(void* self, void* mi) {
    if (o_running(self, mi)) return true;
    static void* o = nullptr;
    static int64_t next = 0;
    const int32_t m = mode();
    const char* k = m == 3 ? "MiniGamesController" : m == 8 ? "DuelController"
                  : m == 16 ? "TeamDuelController" : m == 17 ? "SiegeController" : nullptr;
    if (k == nullptr) return false;
    if (now_ms() >= next) {
        next = now_ms() + 500;
        o = instance(k, m == 3 || m == 8 ? 8 : 0);
    }
    if (o == nullptr) return false;
    // Deadly Games: the players get time to reach the chests, as bots come armed.
    if (m == 3) return at<uint8_t>(o, 0x1B) != 0 && at<float>(o, 0x2C) > 20.0f;
    if (m == 8) return at<int32_t>(o, 0x78) == 4;
    const int32_t st = at<int32_t>(o, m == 16 ? 0x18 : 0x20);
    return m == 16 ? st == 2 || st == 4 : st == 4 || st == 6;
}

// Escort's countdown waits for both teams' forts (+0xE8, +0xF0) to be shown, which does
// not end for a team of bots; no fort means nothing to wait for.
inline void (*o_siege)(void*, void*) = nullptr;
void h_siege(void* self, void* mi) {
    static Wait w;
    if (at<float>(self, 0x74) <= 0.0f) w.self = nullptr;
    else if (waited(w, self, 6000)) {
        for (size_t f : {0xE8u, 0xF0u}) {
            at<void*>(self, f) = nullptr;
        }
    }
    // Escort counts a table into its team once its +0x74 is set; a bot's never is.
    char* st = g_controller == nullptr ? nullptr : at<char*>(g_controller, 0xB8);
    void* c = st == nullptr ? nullptr : at<void*>(st, 0x10);
    void* list = c == nullptr ? nullptr : at<void*>(c, 0x1B8);
    for (int32_t i = 0; list != nullptr && i < at<int32_t>(list, 0x18); ++i) {
        void* nt = at<void*>(at<void*>(list, 0x10), 0x20 + 8 * i);
        if (nt != nullptr && at<uint8_t>(nt, 0x165) != 0) at<uint8_t>(nt, 0x74) = 1;
    }
    o_siege(self, mi);
}

// The button that enters a match is gray without the game's own web socket.
inline void (*o_button)(void*, void*) = nullptr;
void h_button(void* self, void* mi) {
    arena_2313::detail::g_enter_button = true;
    o_button(self, mi);
    arena_2313::detail::g_enter_button = false;
}

// The same for "Again" after a mini-game.
inline void (*o_again)(void*, void*) = nullptr;
void h_again(void* self, void* mi) {
    arena_2313::detail::g_enter_button = true;
    o_again(self, mi);
    arena_2313::detail::g_enter_button = false;
}

// TypedLobby(name, type): the mode's version string names the matchmaking lobby.
inline void (*o_lobby)(void*, void*, uint8_t, void*) = nullptr;
void h_lobby(void* self, void* name, uint8_t type, void* mi) {
    if (mode() != 2 && type == 2u && name != nullptr && il2cpp::to_utf8(name) == "PixelGun3D") {
        void* v = reinterpret_cast<void* (*)(void*)>(g_base + 0x14D0AB8u)(nullptr);
        if (v != nullptr) name = v;
    }
    o_lobby(self, name, type, mi);
}

// The first spawn point in Deadly Games goes by the owner of the table, which a bot's
// lacks: pick one as for a respawn. A sniper's is the seat (+0x2DC) the room gave the
// player, none to a bot: take one of its team's that no other table has.
inline void* (*o_point)(void*, bool, void*) = nullptr;
void seat_bot(void* table) {
    void* b = instance("BattleSpawnController", 0);
    const int32_t team = at<int32_t>(table, 0x1A8);
    void* points = b == nullptr ? nullptr : at<void*>(b, team == 1 ? 0x80 : 0x88);
    const int32_t n = points == nullptr ? 0 : at<int32_t>(points, 0x18);
    char* st = g_controller == nullptr ? nullptr : at<char*>(g_controller, 0xB8);
    void* c = st == nullptr ? nullptr : at<void*>(st, 0x10);
    void* list = c == nullptr ? nullptr : at<void*>(c, 0x1B8);
    if (n <= 0 || list == nullptr) return;
    auto taken = [&](int32_t seat) {
        for (int32_t i = 0; i < at<int32_t>(list, 0x18); ++i) {
            void* t = at<void*>(at<void*>(list, 0x10), 0x20 + 8 * i);
            if (t != nullptr && t != table && at<int32_t>(t, 0x1A8) == team &&
                at<int32_t>(t, 0x2DC) == seat) return true;
        }
        return false;
    };
    int32_t seat = at<int32_t>(table, 0x2DC);
    if (seat >= 0 && seat < n && !taken(seat)) return;
    seat = static_cast<int32_t>(now_ms() % n);
    for (int32_t i = 0; i < n && taken(seat); ++i) seat = (seat + 1) % n;
    LOGI("23.1.3-modes: sniper bot seat %d of %d, team %d", seat, n, team);
    at<int32_t>(table, 0x2DC) = seat;
}
void* h_point(void* self, bool first, void* mi) {
    const int32_t m = mode();
    if ((m == 3 || m == 19) && at<uint8_t>(self, 0x165) != 0) {
        if (m == 3) first = false;
        else seat_bot(self);
    }
    return o_point(self, first, mi);
}

// Deadly Games: one life for a bot too, and no winner before the bots are in.
inline void (*o_spawn)(void*, void*) = nullptr;
void h_spawn(void* self, void* mi) {
    if (mode() != 3) g_lived.clear();
    else if (!g_lived.insert(self).second) return;
    o_spawn(self, mi);
}
inline void (*o_winner)(void*, void*) = nullptr;
void h_winner(void* self, void* mi) {
    if (mode() == 3 && tables() > 1 && at<float>(self, 0x2C) < 30.0f) return;
    o_winner(self, mi);
}

// Parkour offers checkpoints for a video before it starts, in a window whose buttons do
// nothing: no videos to offer.
inline bool (*o_video)(void*, void*) = nullptr;
bool h_video(void*, void*) { return false; }

// Sniper Tournament's teams face each other across the water, farther than bots see and
// shoot. AIBotTargetDetector: +0x60 sight, +0x64/68/6C ahead, aside, around, +0x7C loses.
inline void (*o_eyes)(void*, void*) = nullptr;
void h_eyes(void* self, void* mi) {
    if (mode() == 19) {
        at<float>(self, 0x60) = at<float>(self, 0x7C) = 1000.0f;
        for (size_t f : {0x64u, 0x68u, 0x6Cu}) at<float>(self, f) = 1.0e6f;  // squared
    }
    o_eyes(self, mi);
}
inline float (*o_range)(void*, void*) = nullptr;
float h_range(void* self, void* mi) {
    return mode() == 19 ? 1000.0f : o_range(self, mi);
}

// Sniper Tournament's results always gave the cup to the rivals. RanksTable: winner 1 is the
// left, own team, 2 the rival; +0x264 blue score, +0x268 red. NetworkStartTable: +0xA0 own team.
inline void (*o_cup)(void*, bool, int32_t, void*) = nullptr;
void h_cup(void* self, bool show, int32_t winner, void* mi) {
    if (mode() == 19 && show && winner != 0) {
        void* wm = instance("WeaponManager", 0x230);
        void* table = wm != nullptr ? at<void*>(wm, 0x60) : nullptr;
        const int32_t own = table != nullptr ? at<int32_t>(table, 0xA0) : 0;
        const int32_t blue = at<int32_t>(self, 0x264), red = at<int32_t>(self, 0x268);
        if (own == 1 || own == 2) winner = blue == red ? 0 : (blue > red) == (own == 1) ? 1 : 2;
        LOGI("23.1.3-modes: cup %d own %d score %d:%d", winner, own, blue, red);
    }
    o_cup(self, show, winner, mi);
}

// Monster Hunting is left at once when the match's end (TimeGameController +0x28) is over
// 1500 s away, as when it was set before the clock's sync: stay, and end it in four minutes
// (0x2B3E384 moves the end).
inline void (*o_leave)(void*, void*, void*) = nullptr;
void h_leave(void* self, void* why, void* mi) {
    void* t = mode() == 29 && why != nullptr ? instance("TimeGameController", 0) : nullptr;
    if (t != nullptr && at<double>(t, 0x28) > at<double>(t, 0x38) + 1500.0) {
        static double next = 0.0;
        const double end = at<double>(t, 0x28), now = at<double>(t, 0x38);
        if (now > next || now < next - 3.0) {
            next = now + 3.0;
            LOGI("23.1.3-modes: far end %.1f now %.1f", end, now);
            reinterpret_cast<void (*)(void*, float, void*)>(g_base + 0x2B3E384u)(
                t, static_cast<float>(now + 240.0 - end), nullptr);
        }
        return;
    }
    o_leave(self, why, mi);
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    g_base = base;
    g_connect = il2cpp::find_class("", "GameConnect");
    g_controller = il2cpp::find_class("", "GameController");
    struct { uintptr_t rva; void* hook; void** orig; } hooks[] = {
        {0x14D8464u, (void*)&h_bots_allowed, (void**)&o_bots_allowed},
        {0x239FF0Cu, (void*)&h_bot_count, (void**)&o_bot_count},
        {0x239F17Cu, (void*)&h_bot_fill, (void**)&o_bot_fill},
        {0x3C6C2ACu, (void*)&h_paths, (void**)&o_paths},
        {0x2CD4990u, (void*)&h_start, (void**)&o_start},
        {0x483EB90u, (void*)&h_mini, (void**)&o_mini},
        {0x20ED29Cu, (void*)&h_bets, (void**)&o_bets},
        {0x50868B0u, (void*)&h_seat, (void**)&o_seat},
        {0x2EDADD4u, (void*)&h_running, (void**)&o_running},
        {0x5089974u, (void*)&h_siege, (void**)&o_siege},
        {0x21774C0u, (void*)&h_button, (void**)&o_button},
        {0x1F2F6CCu, (void*)&h_duel_full, (void**)&o_duel_full},
        {0x508B5F4u, (void*)&h_siege_full, (void**)&o_siege_full},
        {0x4B1F3BCu, (void*)&h_lobby, (void**)&o_lobby},
        {0x2396DA4u, (void*)&h_spawn, (void**)&o_spawn},
        {0x1A155C8u, (void*)&h_winner, (void**)&o_winner},
        {0x3D4A26Cu, (void*)&h_red, (void**)&o_red},
        {0x26B53A4u, (void*)&h_video, (void**)&o_video},
        {0x2148E20u, (void*)&h_eyes, (void**)&o_eyes},
        {0x2147604u, (void*)&h_range, (void**)&o_range},
        {0x1A159A0u, (void*)&h_again, (void**)&o_again},
        {0x36D2240u, (void*)&h_cup, (void**)&o_cup},
        {0x2B3F3F4u, (void*)&h_leave, (void**)&o_leave},
        {0x4756594u, (void*)&h_point, (void**)&o_point},
    };
    photon_2313::detail::g_one_version = &one_version;
    int n = 0;
    for (const auto& h : hooks) {
        if (shadowhook_hook_func_addr(reinterpret_cast<void*>(base + h.rva), h.hook, h.orig) == nullptr) {
            LOGE("23.1.3-modes: hook %lx failed", static_cast<unsigned long>(h.rva));
            continue;
        }
        ++n;
    }
    LOGI("23.1.3-modes: hooks %d/24 classes %d%d", n, g_connect != nullptr, g_controller != nullptr);
    return n == 24 && g_connect != nullptr;
}

}  // namespace game_modes_2313
