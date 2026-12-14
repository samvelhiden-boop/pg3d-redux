#pragma once

// -----------------------------------------------------------------------------
// Redux v11.47: the clan service, answered on the device.
//
// The 23.1.3 clan screens talk to the clan service over socket.io (see
// sio_local_2313.h for the transport). This module is that service for one
// device: the player can create a clan, see it with its members (the player is
// the leader), edit it, chat in it, use the fort / tank / building requests,
// leave or dissolve it, and the clan survives restarts. There are no other
// players to search for or join without a shared server; searches return the
// player's own clan, joining anything else is refused with the stock codes.
//
// Wire shapes follow the stock parsers as measured by the upstream open backend
// (SMH01 open-pixel-gun-3d-backend, docs/CLANS_23_1_3.md, GPL-3.0); no code of
// it is copied. Ids travel as strings; success omits err_code; failure sets
// error:1, err_code and result.
//
// Also serves the ClanCommon (69) and ClanBuildings (84) remote configs, which
// Redux's backend leaves empty, through boosters_config_2313::g_config_provider.
// Store prices are in ClanSilver: nothing is handed out for free.
//
// State: <files>/redux-clan.json (per Android user).
// -----------------------------------------------------------------------------

#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "backend_emu_store.h"
#include "boosters_config_2313.h"
#include "il2cpp.h"
#include "log.h"
#include "mini_json.h"
#include "progression_2313.h"
#include "sio_local_2313.h"

namespace clans_local_2313 {
namespace detail {

using mini_json::Value;
using sio_local_2313::Outgoing;

constexpr uintptr_t kOwnIdRva = 0x4394994u;  // 下丞丆丛丌丛丘丘丂::丕丌丂丗丆一三下丁 (static string)
constexpr int32_t kConfigClanCommon = 69;
constexpr int32_t kConfigClanBuildings = 84;

constexpr int kErrGeneric = 1;
constexpr int kErrInvalid = 1400;
constexpr int kErrMember = 1705;
constexpr int kErrNameTaken = 1708;
constexpr int kErrUpgrade = 1711;
constexpr int kErrRefused = 1740;

constexpr int kRoleLeader = 1;

inline uintptr_t g_base = 0;
inline Value g_state;  // {"clan": {...} | null}
inline bool g_loaded = false;

// Subscriptions the game opened (topic -> state).
struct Subscription {
    std::string topic;
    bool initialized = false;
    std::string clan_id;
    int64_t after_message = 0;  // microseconds
};
inline std::vector<Subscription> g_subs;

// ------------------------------------------------------------------ helpers

inline int64_t now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}
inline int64_t now_micros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}

inline std::string state_path() {
    char path[128];
    std::snprintf(path, sizeof(path),
                  "/storage/emulated/%u/Android/data/com.pixel.gun3d/files/redux-clan.json",
                  static_cast<unsigned>(getuid()) / 100000u);
    return path;
}

inline void load() {
    if (g_loaded) return;
    g_loaded = true;
    g_state = Value::object();
    FILE* f = std::fopen(state_path().c_str(), "rb");
    if (f == nullptr) {
        LOGI("clans-local: no saved clan (%s)", state_path().c_str());
        return;
    }
    std::string text;
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    std::fclose(f);
    Value parsed;
    if (mini_json::parse(text, parsed) && parsed.is_object()) {
        g_state = parsed;
        const Value* clan = g_state.get("clan");
        LOGI("clans-local: loaded %s", clan != nullptr && clan->is_object()
                                           ? ("clan " + clan->text("id") + " '" + clan->text("name") + "'").c_str()
                                           : "no clan");
    } else {
        LOGE("clans-local: %s is not valid JSON; starting without a clan", state_path().c_str());
    }
}

inline void save() {
    const std::string path = state_path();
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        LOGE("clans-local: cannot write %s", tmp.c_str());
        return;
    }
    const std::string text = mini_json::dump(g_state);
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    std::rename(tmp.c_str(), path.c_str());
}

inline Value* clan() {
    load();
    Value* c = g_state.get("clan");
    return c != nullptr && c->is_object() ? c : nullptr;
}

inline std::string own_id() {
    using GetIdFn = void* (*)(const void*);
    void* id = g_base != 0u ? reinterpret_cast<GetIdFn>(g_base + kOwnIdRva)(nullptr) : nullptr;
    std::string text = id != nullptr ? il2cpp::to_utf8(id, 32u) : std::string();
    if (text.empty()) {
        const char* local = backend_emu_store::player_id();
        if (local != nullptr) text = local;
    }
    return text;
}

inline int32_t own_level() {
    if (progression_2313::detail::g_level) return progression_2313::detail::current_level();
    return 1;
}

inline std::string logo_hash(const std::string& logo) {
    if (logo.empty()) return std::string();
    // FNV-1a 128-bit-ish: two 64-bit lanes are plenty to notice a changed logo.
    uint64_t a = 1469598103934665603ull, b = 1099511628211ull ^ logo.size();
    for (unsigned char c : logo) {
        a = (a ^ c) * 1099511628211ull;
        b = (b ^ c) * 14029467366897019727ull + 1;
    }
    char out[33];
    std::snprintf(out, sizeof(out), "%016llx%016llx", static_cast<unsigned long long>(a),
                  static_cast<unsigned long long>(b));
    return out;
}

inline Value ok() {
    Value v = Value::object();
    v.set("result", Value::string("ok"));
    v.set("error", Value::number(0));
    return v;
}

inline Value failure(int code, const char* result) {
    Value v = Value::object();
    v.set("error", Value::number(1));
    v.set("err_code", Value::number(code));
    v.set("result", Value::string(result));
    return v;
}

inline Value num(double n) { return Value::number(n); }
inline Value str(const std::string& s) { return Value::string(s); }

inline Value array_or_empty(const Value* v) {
    return v != nullptr && v->is_array() ? *v : Value::array();
}

// --------------------------------------------------------------- projections

inline Value member_rows(const Value& c, bool compact) {
    Value rows = Value::array();
    const Value* members = c.get("members");
    if (members == nullptr || !members->is_array()) return rows;
    const std::string me = own_id();
    for (const Value& m : members->items) {
        const std::string id = m.text("id");
        const std::string nick = id == me ? backend_emu_store::nickname() : m.text("nick", "Player");
        const int64_t rank = id == me ? own_level() : m.integer("rank", 1);
        Value row = Value::object();
        row.set("id", str(id));
        if (compact) {
            row.set("nc", str(nick));
            row.set("rl", num(static_cast<double>(m.integer("role", 0))));
            row.set("dt", num(0));
            row.set("ws", num(0));
            row.set("rn", num(static_cast<double>(rank)));
            row.set("cr", num(0));
            row.set("gu", num(0));
            row.set("jt", num(static_cast<double>(m.integer("join", 0))));
            const int64_t online = now_seconds();
            row.set("lo", num(static_cast<double>(online - online % 60)));
            row.set("re", num(0));
        } else {
            row.set("nick", str(nick));
            row.set("role", num(static_cast<double>(m.integer("role", 0))));
            row.set("details", num(0));
            row.set("war_score", num(0));
            row.set("rank", num(static_cast<double>(rank)));
            row.set("clan_rank", num(0));
            row.set("gems_up", num(0));
            row.set("join_time", num(static_cast<double>(m.integer("join", 0))));
            row.set("re", num(0));
        }
        rows.push(row);
    }
    return rows;
}

inline int64_t promo(const Value& c) {
    const int64_t until = c.integer("promo_until", 0);
    return until > now_seconds() ? until : 0;
}

inline Value core_full(const Value& c) {
    Value v = Value::object();
    const Value* members = c.get("members");
    v.set("id", str(c.text("id")));
    v.set("type", num(static_cast<double>(c.integer("type", 1))));
    v.set("name", str(c.text("name")));
    v.set("creator_id", str(c.text("creator")));
    v.set("sieges_won", num(0));
    v.set("siege_party", Value::boolean(false));
    v.set("shields", num(0));
    v.set("division", num(0));
    v.set("members_cnt", num(members != nullptr ? static_cast<double>(members->items.size()) : 0));
    v.set("slogan", str(c.text("slogan")));
    v.set("logo", str(c.text("logo")));
    v.set("logo_hash", str(c.text("logo_hash")));
    v.set("leader_message", str(c.text("leader_message")));
    v.set("clan_war_wins", num(0));
    v.set("continent", str(c.text("continent")));
    v.set("min_rank", num(static_cast<double>(c.integer("min_rank", 0))));
    v.set("pr", num(static_cast<double>(promo(c))));
    return v;
}

inline Value core_compact(const Value& c, bool with_logo) {
    Value v = Value::object();
    v.set("id", str(c.text("id")));
    v.set("ty", num(static_cast<double>(c.integer("type", 1))));
    v.set("na", str(c.text("name")));
    v.set("cr", str(c.text("creator")));
    v.set("sw", num(0));
    v.set("sp", Value::boolean(false));
    v.set("sh", num(0));
    v.set("dv", num(0));
    v.set("sl", str(c.text("slogan")));
    v.set("lh", str(c.text("logo_hash")));
    v.set("lm", str(c.text("leader_message")));
    v.set("cw", num(0));
    v.set("cn", str(c.text("continent")));
    v.set("mr", num(static_cast<double>(c.integer("min_rank", 0))));
    v.set("fp", num(static_cast<double>(c.integer("field_power", 0))));
    v.set("fe", num(0));
    v.set("tp", num(static_cast<double>(c.integer("tank_power", 0))));
    v.set("te", num(0));
    v.set("pr", num(static_cast<double>(promo(c))));
    if (with_logo) v.set("lg", str(c.text("logo")));
    return v;
}

inline Value items_rows(const Value& c) { return array_or_empty(c.get("items")); }

inline Value levels(const Value& c) {
    Value v = Value::object();
    v.set("tl", num(static_cast<double>(c.integer("tank_level", 0))));
    v.set("tp", num(static_cast<double>(c.integer("tank_points", 0))));
    v.set("fl", num(static_cast<double>(c.integer("field_level", 0))));
    v.set("fp", num(static_cast<double>(c.integer("field_points", 0))));
    return v;
}

inline Value upgrades_rows(const Value& c) {
    Value rows = Value::array();
    const Value* ups = c.get("upgrades");
    if (ups == nullptr || !ups->is_array()) return rows;
    for (const Value& u : ups->items) {
        Value row = Value::object();
        row.set("i", num(static_cast<double>(u.integer("item", 0))));
        row.set("f", num(static_cast<double>(u.integer("from", 0))));
        row.set("fl", num(static_cast<double>(u.integer("finish_at", 0))));
        rows.push(row);
    }
    return rows;
}

inline Value buildings_rows(const Value& c) { return array_or_empty(c.get("buildings")); }

inline std::string stamp_text(int64_t micros) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%lld.%06lld", static_cast<long long>(micros / 1000000),
                  static_cast<long long>(micros % 1000000));
    return buf;
}

// Chat lines newer than `after`; `skip` omits that author's lines (the game
// shows its own lines optimistically).
inline Value messages_section(const Value& c, int64_t after, const std::string& skip,
                              int64_t* newest) {
    Value people = Value::array();
    const Value* lines = c.get("messages");
    if (lines != nullptr && lines->is_array()) {
        const size_t first = lines->items.size() > 50u ? lines->items.size() - 50u : 0u;
        for (size_t i = first; i < lines->items.size(); ++i) {
            const Value& m = lines->items[i];
            const int64_t at = m.integer("t", 0);
            if (at <= after) continue;
            if (newest != nullptr && at > *newest) *newest = at;
            if (!skip.empty() && m.text("from") == skip) continue;
            Value body = Value::object();
            body.set("from", str(m.text("from")));
            body.set("text", str(m.text("text")));
            Value entry = Value::object();
            entry.set(stamp_text(at), body);
            people.push(entry);
        }
    }
    Value v = Value::object();
    v.set("people_messages", people);
    v.set("service_messages", Value::array());
    return v;
}

inline Value sections(const Value& c, const std::vector<std::string>& names, bool member) {
    Value out = Value::object();
    for (const std::string& name : names) {
        if (name == "cr") out.set(name, core_compact(c, true));
        else if (name == "mb") out.set(name, member_rows(c, true));
        else if (name == "it") { Value v = Value::object(); v.set("it", items_rows(c)); out.set(name, v); }
        else if (name == "fl") out.set(name, array_or_empty(c.get("field")));
        else if (name == "fd") out.set(name, array_or_empty(c.get("decor")));
        else if (name == "tn") out.set(name, array_or_empty(c.get("tank")));
        else if (name == "bl") out.set(name, levels(c));
        else if (name == "up") { Value v = Value::object(); v.set("it", upgrades_rows(c)); out.set(name, v); }
        else if (name == "wm") out.set(name, Value::array());
        else if (name == "bn") {
            Value v = Value::object();
            v.set("delta", Value::boolean(false));
            v.set("bu", buildings_rows(c));
            out.set(name, v);
        } else if ((name == "ir" || name == "or") && member) out.set(name, Value::array());
        else if (name == "ms" && member) out.set(name, messages_section(c, 0, std::string(), nullptr));
    }
    return out;
}

inline Value list_item(const Value& c) {
    Value v = Value::object();
    v.set("clan_core", core_full(c));
    v.set("clan_members", member_rows(c, false));
    v.set("clan_items", items_rows(c));
    v.set("clan_field", array_or_empty(c.get("field")));
    v.set("clan_field_decor", array_or_empty(c.get("decor")));
    v.set("clan_tank", array_or_empty(c.get("tank")));
    v.set("has_request", num(0));
    return v;
}

inline const std::vector<std::string>& topic_sections(const std::string& topic) {
    static const std::vector<std::string> lobby{"cr", "mb"};
    static const std::vector<std::string> start{"cr", "mb", "ir", "or", "it", "wm", "ms"};
    static const std::vector<std::string> builds{"fl", "fd", "tn", "bl", "up", "bn", "it"};
    static const std::vector<std::string> none;
    if (topic == "get_lobby_clan") return lobby;
    if (topic == "get_start_clan") return start;
    if (topic == "get_clan_builds") return builds;
    return none;
}

inline bool is_clan_topic(const std::string& t) {
    return t == "change_clan_state" || t == "get_lobby_clan" || t == "get_start_clan" ||
           t == "get_clan_builds" || t == "get_invites_from_clans" || t == "get_clans_core";
}

// ------------------------------------------------------------------- pushes

inline void push_topic(Subscription& sub, const Value* args, std::vector<Outgoing>& out) {
    Value* c = clan();
    const std::string current = c != nullptr ? c->text("id") : std::string();
    Outgoing o;
    o.event = sub.topic;
    o.reply = false;
    if (sub.topic == "change_clan_state") {
        Value body = Value::object();
        if (!sub.initialized) {
            body.set("existed_clan", num(current.empty() ? 0 : 1));
            if (!current.empty()) body.set("clan_id", str(current));
            sub.initialized = true;
            sub.clan_id = current;
        } else if (current != sub.clan_id) {
            if (!sub.clan_id.empty()) {
                Value removed = Value::object();
                removed.set("removed_clan", str(sub.clan_id));
                Outgoing r = o;
                r.body = removed;
                out.push_back(r);
            }
            sub.clan_id = current;
            if (current.empty()) return;
            body.set("added_clan", str(current));
        } else {
            return;
        }
        o.body = body;
        out.push_back(o);
        return;
    }
    if (sub.topic == "get_invites_from_clans") {
        Value body = Value::object();
        body.set("invites", Value::array());
        o.body = body;
        out.push_back(o);
        sub.initialized = true;
        return;
    }
    if (sub.topic == "get_clans_core") {
        if (c == nullptr || args == nullptr) return;
        const Value* list = args->get("list");
        bool wanted = false;
        if (list != nullptr && list->is_array()) {
            for (const Value& id : list->items) wanted |= id.as_text() == current;
        }
        if (!wanted) return;
        Value body = Value::object();
        body.set(current, sections(*c, {"cr", "mb", "fl", "fd", "tn", "bl"}, false));
        o.body = body;
        out.push_back(o);
        return;
    }
    // Section topics: bound to the clan they were opened for.
    if (!sub.initialized) {
        sub.clan_id = current;
    }
    if (c == nullptr || sub.clan_id.empty() || sub.clan_id != current) return;
    Value body = Value::object();
    for (const std::string& name : topic_sections(sub.topic)) {
        if (name == "ms") {
            int64_t newest = sub.after_message;
            Value ms = messages_section(*c, sub.after_message,
                                        sub.initialized ? own_id() : std::string(), &newest);
            sub.after_message = newest;
            const bool any = !ms.get("people_messages")->items.empty();
            if (any) body.set(name, ms);
            continue;
        }
        if (name == "cr") {
            body.set(name, core_compact(*c, true));
            continue;
        }
        if (name == "ir" || name == "or") {
            if (!sub.initialized) body.set(name, Value::array());
            continue;
        }
        Value one = sections(*c, {name}, true);
        if (Value* v = one.get(name)) body.set(name, *v);
    }
    sub.initialized = true;
    if (body.fields.empty()) return;
    o.body = body;
    out.push_back(o);
}

inline Subscription* find_sub(const std::string& topic) {
    for (Subscription& s : g_subs) if (s.topic == topic) return &s;
    return nullptr;
}

// After a change: change_clan_state first (it makes the game re-subscribe),
// then the section topics.
inline void refresh(std::vector<Outgoing>& out) {
    if (Subscription* s = find_sub("change_clan_state")) push_topic(*s, nullptr, out);
    for (Subscription& s : g_subs) {
        if (s.topic == "change_clan_state" || s.topic == "get_clans_core" ||
            s.topic == "get_invites_from_clans") continue;
        push_topic(s, nullptr, out);
    }
}

// Announces the current clan on change_clan_state without waiting for a socket subscription:
// the game's bus listener for that topic is registered statically, but its socket subscribe
// (且丌与丕丁三下业且 0x29561E0, from MainMenuMainPanel.OnEnable) is skipped with no socket.
inline void announce_state() {
    Subscription* s = find_sub("change_clan_state");
    if (s == nullptr) {
        g_subs.push_back(Subscription{});
        s = &g_subs.back();
    }
    *s = Subscription{};
    s->topic = "change_clan_state";
    std::vector<Outgoing> pushes;
    push_topic(*s, nullptr, pushes);
    for (const Outgoing& o : pushes) sio_local_2313::push(o.event, o.body);
}

constexpr uintptr_t kStateRegisterRva = 0x29561E0u;
using StaticFn = void (*)(const void* method);
inline StaticFn g_orig_state_register = nullptr;

inline void state_register_hook(const void* method) {
    if (g_orig_state_register != nullptr) g_orig_state_register(method);
    {
        // Diagnostics: the two gates the clan subscription helpers test.
        using Getter = void* (*)(const void*);
        void* conn = reinterpret_cast<Getter>(g_base + 0x294CDB0u)(nullptr);
        void* auth = reinterpret_cast<Getter>(g_base + 0x3C116B0u)(nullptr);
        LOGI("clans-local: gates: connection state=%d auth state=%d",
             conn != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(conn) + 0x18) : -1,
             auth != nullptr ? *reinterpret_cast<int32_t*>(static_cast<char*>(auth) + 0x58) : -1);
    }
    announce_state();
    Value* c = clan();
    LOGI("clans-local: lobby clan state announced (%s)",
         c != nullptr ? c->text("id").c_str() : "no clan");
}

inline void reply(std::vector<Outgoing>& out, const Value& body) {
    Outgoing o;
    o.body = body;
    o.reply = true;
    out.push_back(o);
}

inline std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

inline std::string lower(std::string s) {
    for (char& ch : s) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return s;
}

inline std::string new_clan_id() {
    std::random_device rd;
    std::mt19937 rng(rd());
    std::uniform_int_distribution<int> dist(10000000, 99999999);
    return std::to_string(dist(rng));
}

inline int clan_type(const Value* v) {
    if (v == nullptr) return 1;
    const std::string t = lower(v->as_text("1"));
    if (t == "private" || t == "closed" || t == "2") return 2;
    return 1;
}

// ------------------------------------------------------------------ handlers

inline void set_if_text(Value& c, const Value& args, const char* key, const char* field) {
    const Value* v = args.get(key);
    if (v != nullptr && !v->is_null()) c.set(field, str(v->as_text()));
}

inline bool handle(const std::string& event, const Value& args, std::vector<Outgoing>& out) {
    if (event == "subscribe" || event == "unsubscribe") {
        const std::string topic = args.text("type");
        if (!is_clan_topic(topic)) return false;
        Value body = ok();
        body.set("type", str(topic));
        reply(out, body);
        if (event == "unsubscribe") {
            for (size_t i = 0; i < g_subs.size(); ++i) {
                if (g_subs[i].topic == topic) { g_subs.erase(g_subs.begin() + static_cast<long>(i)); break; }
            }
            return true;
        }
        Subscription* sub = find_sub(topic);
        if (sub == nullptr) {
            g_subs.push_back(Subscription{});
            sub = &g_subs.back();
            sub->topic = topic;
        } else {
            *sub = Subscription{};
            sub->topic = topic;
        }
        push_topic(*sub, &args, out);
        return true;
    }

    // Clan wars: no season exists on this server.
    if (event == "get_info_clan_war" || event == "get_info_clan_warV2") {
        Value body = ok();
        if (event == "get_info_clan_warV2") body.set("enable", Value::boolean(false));
        for (const char* k : {"war", "seed", "start", "end", "pad", "room_id", "season_id"}) body.set(k, num(0));
        body.set("reg", Value::boolean(false));
        body.set("clans", Value::array());
        reply(out, body);
        return true;
    }
    if (event == "get_tribute" || event == "get_auto_tribute" || event == "log_war") {
        reply(out, ok());
        return true;
    }
    if (event == "register_clan_war" || event == "register_clan_warV2" || event == "start_event" ||
        event == "warV2_event_start" || event == "update_progress_fort_raid" ||
        event == "finish_event_fort_raid" || event == "update_progress_monster_siege" ||
        event == "update_war_progress_v2" || event == "clear_war_reward" ||
        event == "clear_warV2_reward") {
        reply(out, failure(kErrGeneric, "clan_war_unavailable"));
        return true;
    }

    if (event == "get_clan_status") {
        Value body = ok();
        body.set("err_code", num(0));
        body.set("clan_status", num(1));
        body.set("clan_war_status", num(1));
        body.set("clan_timeout", num(60));
        body.set("clan_war_timout", num(60));
        body.set("clan_war_timeout", num(60));
        reply(out, body);
        return true;
    }
    if (event == "get_leader_clan") {
        Value body = ok();
        body.set("clan_id", str(args.text("clan_id")));
        body.set("leader_id", str("0"));
        body.set("leader", Value::object());
        reply(out, body);
        return true;
    }

    if (event.find("clan") == std::string::npos && event != "activate_clan_promo" &&
        event != "add_upgrading_item" && event != "finish_upgrading_item") {
        return false;
    }

    Value* c = clan();
    const std::string me = own_id();
    const std::string my_clan = c != nullptr ? c->text("id") : std::string();

    if (event == "create_clan_v2") {
        if (c != nullptr) {
            reply(out, failure(kErrMember, "already_in_clan"));
            return true;
        }
        const std::string name = trimmed(args.text("name"));
        if (name.empty() || name.size() > 64u) {
            reply(out, failure(kErrInvalid, "invalid_clan_request"));
            return true;
        }
        Value n = Value::object();
        const std::string id = new_clan_id();
        n.set("id", str(id));
        n.set("name", str(name));
        n.set("slogan", str(args.text("slogan")));
        const std::string logo = args.text("logo");
        n.set("logo", str(logo));
        n.set("logo_hash", str(logo_hash(logo)));
        n.set("type", num(clan_type(args.get("type"))));
        n.set("continent", str(args.text("continent")));
        n.set("min_rank", num(static_cast<double>(args.integer("min_rank", 0))));
        n.set("leader_message", str(""));
        n.set("creator", str(me));
        n.set("created", num(static_cast<double>(now_seconds())));
        Value members = Value::array();
        Value m = Value::object();
        m.set("id", str(me));
        m.set("role", num(kRoleLeader));
        m.set("join", num(static_cast<double>(now_seconds())));
        members.push(m);
        n.set("members", members);
        for (const char* k : {"messages", "items", "field", "decor", "tank", "upgrades", "buildings"}) {
            n.set(k, Value::array());
        }
        g_state.set("clan", n);
        save();
        LOGI("clans-local: created clan %s '%s' (leader %s)", id.c_str(), name.c_str(), me.c_str());
        Value body = ok();
        Value data = Value::object();
        data.set("clan_id", str(id));
        body.set("data", data);
        body.set("clan_id", str(id));
        reply(out, body);
        refresh(out);
        return true;
    }

    if (event == "get_possible_clans" || event == "get_clan_info_by_param" ||
        event == "get_clan_info_v2") {
        Value data = Value::array();
        if (c != nullptr) {
            bool match = event == "get_possible_clans";
            if (event == "get_clan_info_by_param") {
                const std::string param = lower(trimmed(args.text("param")));
                match = param.empty() || param == my_clan ||
                        lower(c->text("name")).find(param) != std::string::npos;
            } else if (event == "get_clan_info_v2") {
                match = args.text("clan_id") == my_clan;
                if (const Value* ids = args.get("clan_ids")) {
                    for (const Value& id : ids->items) match |= id.as_text() == my_clan;
                }
            }
            if (match) data.push(list_item(*c));
        }
        Value body = ok();
        body.set("data", data);
        reply(out, body);
        return true;
    }

    if (event == "get_clan_data") {
        std::string id = args.text("clan_id");
        if (id.empty()) id = my_clan;
        if (c == nullptr || id != my_clan) {
            reply(out, failure(kErrInvalid, "invalid_clan_request"));
            return true;
        }
        std::vector<std::string> names;
        const Value* params = args.get("params");
        if (params != nullptr && params->is_array()) {
            for (const Value& p : params->items) names.push_back(p.as_text());
        } else {
            names = {"cr", "mb", "ms", "ir", "or", "it", "fl", "fd", "tn", "bl", "up", "wm", "bn"};
        }
        Value body = ok();
        Value secs = sections(*c, names, true);
        for (auto& f : secs.fields) body.set(f.first, f.second);
        body.set("clan_id", str(my_clan));
        reply(out, body);
        return true;
    }

    if (event == "join_clan" || event == "accept_invite_to_join_clan") {
        reply(out, c != nullptr ? failure(kErrMember, "already_in_clan")
                                : failure(kErrInvalid, "invalid_clan_request"));
        return true;
    }
    if (event == "ask_to_join_clan") {
        reply(out, c != nullptr ? failure(kErrMember, "already_in_clan")
                                : failure(kErrRefused, "clan_request_refused"));
        return true;
    }
    if (event == "reject_invite_to_join_clan" || event == "reject_request_to_join_clan" ||
        event == "reject_request_to_join_clan_all" || event == "invite_to_clan") {
        Value body = ok();
        body.set("clan_id", str(args.text("clan_id", my_clan)));
        if (args.get("receiver_id") != nullptr) body.set("receiver_id", str(args.text("receiver_id")));
        reply(out, body);
        return true;
    }
    if (event == "accept_request_to_join_clan") {
        reply(out, failure(kErrInvalid, "invalid_clan_request"));
        return true;
    }
    if (event == "change_clan_role" || event == "kick_from_clan") {
        reply(out, failure(kErrGeneric, "clan_forbidden"));
        return true;
    }

    if (event == "leave_clan" || event == "delete_clan") {
        if (c == nullptr) {
            reply(out, failure(kErrInvalid, "invalid_clan_request"));
            return true;
        }
        const std::string id = my_clan;
        // The player is the only member: leaving dissolves the clan.
        g_state.set("clan", Value());
        save();
        LOGI("clans-local: %s clan %s", event == "leave_clan" ? "left (dissolved)" : "deleted", id.c_str());
        Value body = ok();
        body.set("clan_id", str(id));
        if (event == "delete_clan") body.set("player_id", str(me));
        reply(out, body);
        refresh(out);
        return true;
    }

    if (event == "send_clan_chat_event") {
        reply(out, ok());
        return true;
    }

    // Everything below edits the player's own clan.
    if (c == nullptr) {
        if (event == "send_clan_message" || event == "change_clan_params" ||
            event.rfind("update_clan", 0) == 0 || event == "set_clan_building_levels" ||
            event == "add_upgrading_item" || event == "finish_upgrading_item" ||
            event == "create_clan_building" || event == "activate_clan_promo") {
            reply(out, failure(kErrGeneric, "clan_forbidden"));
            return true;
        }
        return false;
    }

    if (event == "change_clan_params") {
        const std::string name = trimmed(args.text("name"));
        if (args.get("name") != nullptr && !args.get("name")->is_null() && name.empty()) {
            reply(out, failure(kErrNameTaken, "clan_name_taken"));
            return true;
        }
        if (!name.empty()) c->set("name", str(name));
        set_if_text(*c, args, "slogan", "slogan");
        set_if_text(*c, args, "leader_message", "leader_message");
        set_if_text(*c, args, "continent", "continent");
        if (const Value* logo = args.get("logo"); logo != nullptr && !logo->is_null()) {
            c->set("logo", str(logo->as_text()));
            c->set("logo_hash", str(logo_hash(logo->as_text())));
        }
        if (args.get("min_rank") != nullptr) c->set("min_rank", num(static_cast<double>(args.integer("min_rank", 0))));
        if (args.get("type") != nullptr && !args.get("type")->is_null()) c->set("type", num(clan_type(args.get("type"))));
        if (args.get("limit") != nullptr) c->set("limit", num(static_cast<double>(args.integer("limit", 20))));
        save();
        Value body = ok();
        body.set("clan_id", str(my_clan));
        if (args.get("limit") != nullptr) body.set("limit", num(static_cast<double>(args.integer("limit", 20))));
        reply(out, body);
        refresh(out);
        return true;
    }

    if (event == "send_clan_message") {
        const std::string text = args.text("text");
        const std::string token = args.text("timeStamp");
        Value* lines = c->get("messages");
        if (lines == nullptr || !lines->is_array()) lines = &c->set("messages", Value::array());
        const int64_t at = now_micros();
        Value m = Value::object();
        m.set("t", num(static_cast<double>(at)));
        m.set("from", str(me));
        m.set("text", str(text));
        lines->push(m);
        while (lines->items.size() > 200u) lines->items.erase(lines->items.begin());
        save();
        Value body = ok();
        body.set("timestamp", str(stamp_text(at)));
        body.set("client_timestamp", str(token));
        reply(out, body);
        refresh(out);
        return true;
    }

    auto edited = [&](Value extra = Value::object()) {
        save();
        Value body = ok();
        body.set("clan_id", str(my_clan));
        for (auto& f : extra.fields) body.set(f.first, f.second);
        reply(out, body);
        refresh(out);
    };

    if (event == "update_clan_field") {
        c->set("field", array_or_empty(args.get("field_cells")));
        if (args.get("power") != nullptr) c->set("field_power", num(static_cast<double>(args.integer("power", 0))));
        edited();
        return true;
    }
    if (event == "update_clan_field_decor") {
        c->set("decor", array_or_empty(args.get("field_decor")));
        edited();
        return true;
    }
    if (event == "update_clan_tank") {
        c->set("tank", array_or_empty(args.get("clan_tank")));
        if (args.get("power") != nullptr) c->set("tank_power", num(static_cast<double>(args.integer("power", 0))));
        edited();
        return true;
    }
    if (event == "set_clan_building_levels") {
        for (const char* k : {"field_level", "field_points", "tank_level", "tank_points"}) {
            const Value* v = args.get(k);
            if (v != nullptr && !v->is_null()) c->set(k, num(static_cast<double>(v->as_int(0))));
        }
        edited();
        return true;
    }
    if (event == "add_upgrading_item") {
        Value* ups = c->get("upgrades");
        if (ups == nullptr || !ups->is_array()) ups = &c->set("upgrades", Value::array());
        const int64_t item = args.integer("item_index", -1);
        for (size_t i = 0; i < ups->items.size(); ++i) {
            if (ups->items[i].integer("item", -2) == item) { ups->items.erase(ups->items.begin() + static_cast<long>(i)); break; }
        }
        Value u = Value::object();
        u.set("item", num(static_cast<double>(item)));
        u.set("from", num(static_cast<double>(args.integer("from_level", 0))));
        u.set("to", num(static_cast<double>(args.integer("to_level", 0))));
        int64_t finish = args.integer("finish_at", 0);
        if (finish < now_seconds()) finish = now_seconds();
        u.set("finish_at", num(static_cast<double>(finish)));
        ups->push(u);
        edited();
        return true;
    }
    if (event == "finish_upgrading_item") {
        Value* ups = c->get("upgrades");
        const int64_t item = args.integer("item_index", -1);
        const int64_t to = args.integer("to_level", 0);
        const bool paid = args.integer("price", 0) > 0;
        bool found = false;
        if (ups != nullptr && ups->is_array()) {
            for (size_t i = 0; i < ups->items.size(); ++i) {
                const Value& u = ups->items[i];
                if (u.integer("item", -2) != item) continue;
                if (!paid && u.integer("finish_at", 0) > now_seconds() + 5) break;
                ups->items.erase(ups->items.begin() + static_cast<long>(i));
                found = true;
                break;
            }
        }
        if (!found) {
            reply(out, failure(kErrUpgrade, "clan_upgrade_mismatch"));
            return true;
        }
        Value* items = c->get("items");
        if (items != nullptr && items->is_array()) {
            for (Value& it : items->items) {
                if (it.integer("i", -2) == item) it.set("l", num(static_cast<double>(to)));
            }
        }
        Value extra = Value::object();
        if (const Value* d = args.get("upgrade_data"); d != nullptr && d->is_object()) extra.set("upgrade_data", *d);
        extra.set("current_level", num(static_cast<double>(to)));
        edited(extra);
        return true;
    }
    if (event == "create_clan_building") {
        Value* rows = c->get("buildings");
        if (rows == nullptr || !rows->is_array()) rows = &c->set("buildings", Value::array());
        const int64_t building = args.integer("building_id", 0);
        bool exists = false;
        for (const Value& b : rows->items) exists |= b.integer("i", -1) == building;
        if (!exists) {
            Value info = Value::object();
            info.set("c", num(0));
            info.set("l", num(static_cast<double>(args.integer("up", 0))));
            info.set("bc", num(0));
            info.set("pp", Value::object());
            Value b = Value::object();
            b.set("i", num(static_cast<double>(building)));
            b.set("if", info);
            rows->push(b);
        }
        Value extra = Value::object();
        extra.set("building_id", num(static_cast<double>(building)));
        edited(extra);
        return true;
    }
    if (event == "update_clan_war_mark") {
        edited();
        return true;
    }
    if (event == "activate_clan_promo") {
        const int64_t until = now_seconds() + 24 * 3600;
        c->set("promo_until", num(static_cast<double>(until)));
        Value extra = Value::object();
        extra.set("player_id", str(me));
        extra.set("pr", num(static_cast<double>(until)));
        edited(extra);
        return true;
    }
    return false;
}

// --------------------------------------------------------------- configs

// Values authored by the upstream open backend (content/sio-configs), not
// recovered originals. Clan store rows priced in ClanSilver (8015).
constexpr const char* kClanCommonJson =
    R"({"p":[],"tsi":{"Clothes":[)"
    R"({"ip":"143002:1","d":-1,"pp":"8015:500","cd":0,"ups":{}},)"
    R"({"ip":"145002:1","d":-1,"pp":"8015:1500","cd":0,"ups":{}},)"
    R"({"ip":"144002:1","d":-1,"pp":"8015:3000","cd":0,"ups":{}},)"
    R"({"ip":"160002:1","d":-1,"pp":"8015:5000","cd":0,"ups":{}},)"
    R"({"ip":"135004:1","d":-1,"pp":"8015:1000","cd":0,"ups":{}},)"
    R"({"ip":"134004:1","d":-1,"pp":"8015:2000","cd":0,"ups":{}},)"
    R"({"ip":"133004:1","d":-1,"pp":"8015:3000","cd":0,"ups":{}}],)"
    R"("Weapon":[{"ip":"800001:1","d":-1,"pp":"8015:2500","cd":0,"ups":{}}]},)"
    R"("o":{"ver":1,"pci":0,"id":0,"d_common":0,"d_uncommon":0,"d_rare":0,"d_epic":0,)"
    R"("d_legendary":0,"d_mythic":0,"d_module":0,"sls":[],"sts":[],"pgs":[]},)"
    R"("cs":{"krs":[],"krp":[],"grs":[],"grp":[],"rch":86400,"ge":false},"tsp":{},"rs":{}})";

constexpr const char* kClanBuildingsJson =
    R"({"102015":{"s":[{"fl":0,"tl":0,"p":50,"pr":"8015:250"},)"
    R"({"fl":1,"tl":1,"p":150,"pr":"8015:750"},{"fl":2,"tl":2,"p":300,"pr":"8015:1500"},)"
    R"({"fl":3,"tl":3,"p":500,"pr":"8015:2500"},{"fl":4,"tl":4,"p":800,"pr":"8015:4000"}],)"
    R"("pbp":{"8015":10}}})";

inline void* (*g_prev_provider)(int32_t, void*) = nullptr;
inline int g_config_logged = 0;

inline void* config_provider(int32_t id, void* stock) {
    if (id == kConfigClanCommon || id == kConfigClanBuildings) {
        const bool empty = stock == nullptr || il2cpp::to_utf8(stock, 8u).size() < 3u;
        if (empty && il2cpp::string_new != nullptr) {
            void* answer = il2cpp::string_new(id == kConfigClanCommon ? kClanCommonJson : kClanBuildingsJson);
            if (g_config_logged < 6) {
                ++g_config_logged;
                LOGI("clans-local: served the local %s config", id == kConfigClanCommon ? "ClanCommon" : "ClanBuildings");
            }
            if (answer != nullptr) return answer;
        }
    }
    return g_prev_provider != nullptr ? g_prev_provider(id, stock) : nullptr;
}

}  // namespace detail

inline bool install_hooks(uintptr_t base) {
    detail::g_base = base;
    detail::load();
    detail::g_prev_provider = boosters_config_2313::g_config_provider;
    boosters_config_2313::g_config_provider = &detail::config_provider;
    sio_local_2313::add_handler(&detail::handle);
    // Return addresses of the socket "ready" check in the clan request wrappers (create,
    // search, info, invites, requests, roles, lobby log). Found by walking the callers of
    // WebSocketManager 0x35C1CFC up to the Clan* GUI classes; friends, squads, profile and
    // the subscription manager are left gated.
    static const uintptr_t kClanReadySites[] = {
        0x283e6e4u, 0x283f5acu, 0x2840430u, 0x2840768u, 0x2841a48u, 0x28434dcu,
        0x28448f0u, 0x284538cu, 0x3c2845cu, 0x40f1658u, 0x40f17e8u, 0x40f2cecu,
        0x40f3c60u, 0x40f5274u, 0x40f5554u, 0x40f5720u,
    };
    sio_local_2313::add_ready_sites(kClanReadySites,
                                    sizeof(kClanReadySites) / sizeof(kClanReadySites[0]));
    // Return addresses of the authorization check in the clan subscription helpers:
    // change_clan_state (且丌与丕丁三下业且), lobby (丞业七丞丙东丐丘且), start (丟丞丄丝丈一丟且上),
    // buildings (丌且三丝丛丐丐丈丝).
    static const uintptr_t kClanAuthSites[] = {0x2956288u, 0x3c1b49cu, 0x3da8314u, 0x2955954u};
    sio_local_2313::add_auth_sites(kClanAuthSites,
                                   sizeof(kClanAuthSites) / sizeof(kClanAuthSites[0]));
    if (!hook::install_address("clans.state_register",
                               reinterpret_cast<void*>(base + detail::kStateRegisterRva),
                               reinterpret_cast<void*>(&detail::state_register_hook),
                               reinterpret_cast<void**>(&detail::g_orig_state_register))) {
        LOGE("clans-local: clan state registration not hooked; the lobby will not learn the clan");
    }
    LOGI("clans-local: clan service registered (state %s)", detail::state_path().c_str());
    return true;
}

}  // namespace clans_local_2313
