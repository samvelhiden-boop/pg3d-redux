#pragma once

// -----------------------------------------------------------------------------
// Redux v11.47: in-process answers for the game's socket.io requests.
//
// Why
// ---
// Clans, friends and other social features of 23.1.3 are socket.io requests
// sent through Rilisoft.WebSocket.WebSocketManager, not HTTP. Redux never
// connects that socket (the official server is blocked and auth_v2 is never
// answered), so the in-library HTTP backend (backend_emu) never sees them: every
// request fails inside the game and the clan screens stay empty or refuse.
//
// How a request travels in the stock code (RVAs of this build)
// -------------------------------------------------------------
//   request core 丝七丛丅丅一丒不专            0x35C2D4C
//     args["req_id"] = ++counter, then
//     emit 且丅丒专世丈丑丝丞(event, args, bytes) 0x35C31E8
//       -> false while the socket is not connected (0x35C1D7C), and the core
//          then fails the request; on true the core registers a
//          TaskCompletionSource (this+0x30) / callback (this+0x20) by req_id.
//
// A reply from the server arrives in 丂丁与丛丕丑丅丁业 0x35C396C, which hands
// (reply Dictionary<string,object>, request args Dictionary<object,object>,
// attachments) to three consumers, in this order:
//   * the static event bus Publish 丈丒下丘世丅与七丆.丅丕丙丌丕世丄丞丘 0x35BA5E0
//     (subscribers by event name; this is how most clan screens listen);
//   * callbacks by req_id 丌丗七与丘丄丌丞万 0x35C4028;
//   * tasks by req_id 丞丛业上丗专丏丄三 0x35C4170.
// A push (subscription topic) is the same with no request args.
//
// What this module does
// ---------------------
// Hooks emit. When a registered local handler claims the event, emit answers
// true (as if sent) and the handler's replies are queued. On the next
// main-thread tick (FriendsController.Update, via redux_tick_bus) every queued
// reply is parsed with the game's own BestHTTP JSON decoder (the decoder the
// socket uses for real replies) and handed to the three consumers above, with
// the original request args. Unclaimed events keep the stock behaviour.
//
// Every managed call goes through il2cpp_runtime_invoke (exception_trace_2313),
// so a managed exception is contained and logged.
// -----------------------------------------------------------------------------

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "elf_sym.h"
#include "exception_trace_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"
#include "mini_json.h"
#include "redux_tick_bus.h"
#include "social_bridge_2313.h"

namespace sio_local_2313 {

// One message a handler wants delivered to the game.
struct Outgoing {
    std::string event;   // event name the game sees (request name, or push topic)
    mini_json::Value body;
    bool reply = true;   // true: a reply to the request (req_id + request args)
};

// Returns true when it owns `event`; then fills `out` (may stay empty).
using Handler = bool (*)(const std::string& event, const mini_json::Value& args,
                         std::vector<Outgoing>& out);

namespace detail {

constexpr uintptr_t kEmitRva = 0x35C31E8u;
constexpr uintptr_t kPublishRva = 0x35BA5E0u;
constexpr uintptr_t kCallbacksRva = 0x35C4028u;
constexpr uintptr_t kTasksRva = 0x35C4170u;
constexpr uintptr_t kJsonDecodeRva = 0x3ED9F04u;  // object Decode(string)
constexpr uintptr_t kJsonEncodeRva = 0x3ED9F28u;  // string Encode(object)

using EmitFn = bool (*)(void* self, void* event, void* args, void* bytes, const void* method);

inline EmitFn g_orig_emit = nullptr;

// WebSocketManager "connected and authorized" check. Request wrappers test it before they
// build a request; with no socket it is false, so a request never reaches emit. It is opened
// only for the call sites a local service registered (by return address).
constexpr uintptr_t kReadyRva = 0x35C1CFCu;
using ReadyFn = bool (*)(void* self, const void* method);
inline ReadyFn g_orig_ready = nullptr;
inline std::vector<uintptr_t> g_ready_sites;  // return-address RVAs
inline std::vector<uintptr_t> g_ready_logged;

// Socket authorization getter (一丁世与东丏业丌丙 +0x58 == Authorized). Subscription helpers
// check it directly; opened the same way, for registered call sites only.
constexpr uintptr_t kAuthorizedRva = 0x3C11760u;
inline ReadyFn g_orig_authorized = nullptr;
inline std::vector<uintptr_t> g_auth_sites;
inline uintptr_t g_base = 0;
inline std::vector<Handler> g_handlers;

inline const void* g_publish = nullptr;
inline const void* g_callbacks = nullptr;
inline const void* g_tasks = nullptr;
inline const void* g_decode = nullptr;
inline const void* g_encode = nullptr;

inline uint32_t (*g_handle_new)(void*, bool) = nullptr;
inline void* (*g_handle_target)(uint32_t) = nullptr;
inline void (*g_handle_free)(uint32_t) = nullptr;

struct Pending {
    uint32_t self = 0;  // gchandle of the WebSocketManager (0 for none)
    uint32_t args = 0;  // gchandle of the request args (0 for a push)
    std::string event;
    std::string json;
};

inline std::mutex g_mutex;
inline std::deque<Pending> g_queue;
inline std::atomic<uint32_t> g_logged_events{0};
inline std::atomic<uint32_t> g_delivered{0};

inline const void* find_by_address(std::initializer_list<const char*> namespaces,
                                   const char* klass, uintptr_t rva) {
    void* address = reinterpret_cast<void*>(g_base + rva);
    for (const char* ns : namespaces) {
        if (il2cpp::find_class(ns, klass) == nullptr) continue;
        if (void* info = il2cpp::find_method_by_address(ns, klass, address)) return info;
    }
    return nullptr;
}

inline std::string encode(void* object) {
    if (object == nullptr || g_encode == nullptr) return std::string();
    void* params[] = {object};
    void* text = nullptr;
    if (!exception_trace_2313::invoke(g_encode, nullptr, params, "sio-local Json.Encode", &text)) {
        return std::string();
    }
    return text != nullptr ? il2cpp::to_utf8(text, 1u << 20) : std::string();
}

inline void* decode(const std::string& json) {
    if (g_decode == nullptr || il2cpp::string_new == nullptr) return nullptr;
    void* text = il2cpp::string_new(json.c_str());
    if (text == nullptr) return nullptr;
    void* params[] = {text};
    void* object = nullptr;
    if (!exception_trace_2313::invoke(g_decode, nullptr, params, "sio-local Json.Decode", &object)) {
        return nullptr;
    }
    return object;
}

inline uint32_t hold(void* object) {
    return object != nullptr && g_handle_new != nullptr ? g_handle_new(object, false) : 0u;
}

inline void* target(uint32_t handle) {
    return handle != 0u && g_handle_target != nullptr ? g_handle_target(handle) : nullptr;
}

inline void release(uint32_t handle) {
    if (handle != 0u && g_handle_free != nullptr) g_handle_free(handle);
}

inline bool interesting(const std::string& event) {
    return event.find("clan") != std::string::npos || event == "subscribe" ||
           event == "unsubscribe" || event.find("war") != std::string::npos;
}

inline bool emit_hook(void* self, void* event_string, void* args, void* bytes,
                      const void* method) {
    const std::string event = il2cpp::to_utf8(event_string, 128u);
    std::string args_json;
    mini_json::Value parsed;
    bool parsed_ok = false;
    std::vector<Outgoing> out;
    bool claimed = false;
    if (!event.empty() && !g_handlers.empty()) {
        args_json = encode(args);
        parsed_ok = mini_json::parse(args_json, parsed);
        if (!parsed_ok) parsed = mini_json::Value::object();
        for (Handler handler : g_handlers) {
            if (handler(event, parsed, out)) {
                claimed = true;
                break;
            }
        }
    }
    const uint32_t seen = g_logged_events.fetch_add(1u) + 1u;
    if (seen <= 400u || interesting(event)) {
        // Never log the clan logo (base64 PNG) or chat text in full.
        std::string shown = args_json.size() > 300u ? args_json.substr(0, 300) + "..." : args_json;
        LOGI("sio-local: emit #%u '%s' %s args=%s", seen, event.c_str(),
             claimed ? "answered locally" : "left stock", shown.c_str());
    }
    if (!claimed) {
        return g_orig_emit != nullptr ? g_orig_emit(self, event_string, args, bytes, method)
                                      : false;
    }
    const int64_t req_id = parsed.integer("req_id", 0);
    std::lock_guard<std::mutex> lock(g_mutex);
    for (Outgoing& message : out) {
        Pending pending;
        pending.event = message.event.empty() ? event : message.event;
        if (message.reply) {
            if (!message.body.is_object()) message.body = mini_json::Value::object();
            message.body.set("req_id", mini_json::Value::number(static_cast<double>(req_id)));
            pending.self = hold(self);
            pending.args = hold(args);
        }
        pending.json = mini_json::dump(message.body);
        g_queue.push_back(std::move(pending));
    }
    return true;
}

inline void deliver_one(const Pending& pending) {
    void* reply = decode(pending.json);
    if (reply == nullptr) {
        LOGE("sio-local: could not decode the reply for '%s'", pending.event.c_str());
        return;
    }
    void* self = target(pending.self);
    void* args = target(pending.args);
    void* name = il2cpp::string_new != nullptr ? il2cpp::string_new(pending.event.c_str()) : nullptr;
    {
        void* params[] = {name, reply, args, nullptr};
        exception_trace_2313::invoke(g_publish, nullptr, params, "sio-local publish");
    }
    if (self != nullptr && args != nullptr) {
        void* params[] = {reply, args, nullptr};
        exception_trace_2313::invoke(g_callbacks, self, params, "sio-local callbacks");
        exception_trace_2313::invoke(g_tasks, self, params, "sio-local tasks");
    }
    const uint32_t n = g_delivered.fetch_add(1u) + 1u;
    std::string shown = pending.json.size() > 300u ? pending.json.substr(0, 300) + "..." : pending.json;
    LOGI("sio-local: delivered #%u '%s'%s %s", n, pending.event.c_str(),
         args != nullptr ? " (reply)" : " (push)", shown.c_str());
}

inline bool g_probed = false;

inline void tick(int32_t) {
    if (!g_probed) {
        g_probed = true;
        void* probe = decode("{\"a\":1}");
        const char* probe_class = probe != nullptr && il2cpp::object_get_class != nullptr
                                      ? il2cpp::class_get_name(il2cpp::object_get_class(probe))
                                      : nullptr;
        LOGI("sio-local: decoder probe on the main thread -> %s",
             probe_class != nullptr ? probe_class : "null");
    }
    std::deque<Pending> batch;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_queue.empty()) return;
        batch.swap(g_queue);
    }
    for (const Pending& pending : batch) {
        deliver_one(pending);
        release(pending.self);
        release(pending.args);
    }
}

}  // namespace detail

// Handlers are consulted in registration order; register before the game
// sends anything (from install time).
inline void add_handler(Handler handler) { detail::g_handlers.push_back(handler); }

// Queues a push that is not tied to a request (e.g. a state change).
inline void push(const std::string& topic, const mini_json::Value& body) {
    std::lock_guard<std::mutex> lock(detail::g_mutex);
    detail::Pending pending;
    pending.event = topic;
    pending.json = mini_json::dump(body);
    detail::g_queue.push_back(std::move(pending));
}

namespace detail {

inline bool open_ready_site(uintptr_t rva) {
    for (uintptr_t site : g_ready_sites) {
        if (site != rva) continue;
        bool seen = false;
        for (uintptr_t done : g_ready_logged) seen = seen || done == rva;
        if (!seen) {
            g_ready_logged.push_back(rva);
            LOGI("sio-local: ready check opened for local request site 0x%lx",
                 static_cast<unsigned long>(rva));
        }
        return true;
    }
    return false;
}

inline bool ready_hook(void* self, const void* method) {
    const bool stock = g_orig_ready != nullptr && g_orig_ready(self, method);
    if (stock) return true;
    const uintptr_t ret = reinterpret_cast<uintptr_t>(
        __builtin_extract_return_addr(__builtin_return_address(0)));
    return open_ready_site(ret - g_base);
}

// v11.49: called from social_bridge_2313's ready hook with the game's
// return-address RVA, when the friends bridge owns that hook.
inline bool chained_ready(void*, void*, uintptr_t ret_rva) {
    return open_ready_site(ret_rva);
}

inline bool site_listed(const std::vector<uintptr_t>& sites, uintptr_t rva) {
    for (uintptr_t site : sites) if (site == rva) return true;
    return false;
}

inline bool authorized_hook(void* self, const void* method) {
    if (g_orig_authorized != nullptr && g_orig_authorized(self, method)) return true;
    const uintptr_t rva = reinterpret_cast<uintptr_t>(
        __builtin_extract_return_addr(__builtin_return_address(0))) - g_base;
    if (!site_listed(g_auth_sites, rva)) return false;
    if (!site_listed(g_ready_logged, rva)) {
        g_ready_logged.push_back(rva);
        LOGI("sio-local: authorization check opened for local site 0x%lx",
             static_cast<unsigned long>(rva));
    }
    return true;
}

}  // namespace detail

// Registers call sites (return-address RVAs) of the socket authorization getter.
inline void add_auth_sites(const uintptr_t* rvas, size_t count) {
    for (size_t i = 0; i < count; ++i) detail::g_auth_sites.push_back(rvas[i]);
}

// Registers request call sites (return-address RVAs of their WebSocketManager ready check)
// whose requests a local handler answers.
inline void add_ready_sites(const uintptr_t* rvas, size_t count) {
    for (size_t i = 0; i < count; ++i) detail::g_ready_sites.push_back(rvas[i]);
}

inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    if (base == 0u) return false;
    g_base = base;
    if (exception_trace_2313::g_invoke == nullptr) {
        LOGE("sio-local: no il2cpp_runtime_invoke; not installed");
        return false;
    }
    g_handle_new = reinterpret_cast<uint32_t (*)(void*, bool)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_new"));
    g_handle_target = reinterpret_cast<void* (*)(uint32_t)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_get_target"));
    g_handle_free = reinterpret_cast<void (*)(uint32_t)>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_gchandle_free"));
    const auto ws = {"Rilisoft.WebSocket"};
    g_callbacks = find_by_address(ws, "WebSocketManager", kCallbacksRva);
    g_tasks = find_by_address(ws, "WebSocketManager", kTasksRva);
    g_publish = find_by_address({"Rilisoft.WebSocket", "", "Rilisoft", "PGCompany"},
                                "\xE4\xB8\x88\xE4\xB8\x92\xE4\xB8\x8B\xE4\xB8\x98\xE4\xB8\x96"
                                "\xE4\xB8\x85\xE4\xB8\x8E\xE4\xB8\x83\xE4\xB8\x86",  // 丈丒下丘世丅与七丆
                                kPublishRva);
    const auto json_ns = {"BestHTTP.JSON", "BestHTTP.SocketIO.JsonEncoders", "BestHTTP.SocketIO",
                          "BestHTTP", ""};
    g_decode = find_by_address(json_ns, "Json", kJsonDecodeRva);
    g_encode = find_by_address(json_ns, "Json", kJsonEncodeRva);
    LOGI("sio-local: publish=%d callbacks=%d tasks=%d decode=%d encode=%d gchandle=%d",
         g_publish != nullptr, g_callbacks != nullptr, g_tasks != nullptr,
         g_decode != nullptr, g_encode != nullptr,
         g_handle_new != nullptr && g_handle_target != nullptr && g_handle_free != nullptr);
    if (g_publish == nullptr || g_callbacks == nullptr || g_tasks == nullptr ||
        g_decode == nullptr || g_encode == nullptr || g_handle_new == nullptr ||
        g_handle_target == nullptr || g_handle_free == nullptr) {
        LOGE("sio-local: a managed entry point is missing; not installed");
        return false;
    }
    // v11.49: shadowhook runs in UNIQUE mode, so when the friends bridge
    // (social_bridge_2313, installed earlier) already owns emit/send and the
    // ready check, chain behind it instead of hooking the same address:
    //   game -> bridge send (friend events) -> emit_hook (clans) -> stock.
    namespace sb = social_bridge_2313::detail;
    if (sb::g_orig_send != nullptr) {
        g_orig_emit = reinterpret_cast<EmitFn>(sb::g_orig_send);
        sb::g_orig_send = reinterpret_cast<sb::SendFn>(&emit_hook);
        LOGI("sio-local: emit chained behind the friends bridge");
    } else if (!hook::install_address("WebSocketManager.emit",
                                      reinterpret_cast<void*>(base + kEmitRva),
                                      reinterpret_cast<void*>(&emit_hook),
                                      reinterpret_cast<void**>(&g_orig_emit))) {
        LOGE("sio-local: emit not hooked");
        return false;
    }
    if (!g_ready_sites.empty() && sb::g_orig_ready != nullptr) {
        sb::g_extra_ready = &chained_ready;
        LOGI("sio-local: ready check chained behind the friends bridge");
    } else if (!g_ready_sites.empty() &&
        !hook::install_address("WebSocketManager.ready", reinterpret_cast<void*>(base + kReadyRva),
                               reinterpret_cast<void*>(&ready_hook),
                               reinterpret_cast<void**>(&g_orig_ready))) {
        LOGE("sio-local: ready check not hooked; local requests stay gated");
    }
    if (!g_auth_sites.empty() &&
        !hook::install_address("Authorization.is_authorized",
                               reinterpret_cast<void*>(base + kAuthorizedRva),
                               reinterpret_cast<void*>(&authorized_hook),
                               reinterpret_cast<void**>(&g_orig_authorized))) {
        LOGE("sio-local: authorization getter not hooked; local subscriptions stay gated");
    }
    redux_tick_bus::set_tertiary(&tick);
    LOGI("sio-local: armed (%zu handler(s))", g_handlers.size());
    return true;
}

}  // namespace sio_local_2313
