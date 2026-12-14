#pragma once

// -----------------------------------------------------------------------------
// Redux v11.48 -- friends through the Redux bridge (backend ADR 0012).
//
// The friend screens talk to Rilisoft.WebSocket.WebSocketManager, whose
// socket.io channel this build never opens (the game signs in through the
// local route). Every emit therefore failed inside the manager's send
// (RVA 0x35C31E8: false unless connected), so a search showed "Nothing found"
// and every list stayed empty.
//
// With files/redux-social.txt holding "127.0.0.1:port" (reached through
// `adb reverse tcp:port tcp:port`) this module:
//
//   * hooks that send. For the social events in kEvents it records the
//     arguments in the manager's reply cache (what the stock send does after a
//     successful emit), serialises them with BestHTTP Json.Encode and queues
//     {"e":name,"a":args} for a worker thread, then reports success. Any other
//     event goes to the stock send unchanged;
//   * keeps one TCP connection to PrivateShooterBackend's bridge listener on
//     that worker thread: newline-terminated JSON both ways. It signs in first
//     (auth_v2 with this device's id and nickname) and subscribes to
//     friends_list and friend_invites itself, with req_ids from 900000000 that
//     never reach the game;
//   * hands every other line to the game on the main thread
//     (redux_tick_bus): Json.Decode, the reply's timeout is cancelled, then
//     the same three deliveries as the manager's own OnEvent (RVA 0x35C396C):
//     the static event bus, the callback and the task waiting for that req_id.
//
// Without the file the module only logs which socket events the game tries to
// send and which bus events it listens to. Managed code is only ever called
// through il2cpp_runtime_invoke (exception_trace_2313::invoke), so a managed
// exception cannot unwind through these frames.
// -----------------------------------------------------------------------------

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "backend_emu_store.h"
#include "exception_trace_2313.h"
#include "hook.h"
#include "il2cpp.h"
#include "log.h"
#include "redux_tick_bus.h"

namespace social_bridge_2313 {
namespace detail {

constexpr const char* kNs = "Rilisoft.WebSocket";
constexpr const char* kManager = "WebSocketManager";
constexpr const char* kBus = "\xE4\xB8\x88\xE4\xB8\x92\xE4\xB8\x8B\xE4\xB8\x98\xE4\xB8\x96\xE4\xB8\x85\xE4\xB8\x8E\xE4\xB8\x83\xE4\xB8\x86";
constexpr const char* kTracker = "\xE4\xB8\x95\xE4\xB8\x98\xE4\xB8\x85\xE4\xB8\x98\xE4\xB8\x91\xE4\xB8\x8D\xE4\xB8\x90\xE4\xB8\x86\xE4\xB8\x97";

constexpr uintptr_t kSendRva = 0x35C31E8;      // bool send(this, string name, object args, byte[] bytes)
constexpr uintptr_t kCacheRva = 0x35C33D8;     // void cache(this, object args)
constexpr uintptr_t kConvRva = 0x35C3E54;      // object cached_args(this, object data)
constexpr uintptr_t kCallbackRva = 0x35C4028;  // void deliver_callback(this, data, conv, List<byte[]>)
constexpr uintptr_t kTaskRva = 0x35C4170;      // void deliver_task(this, data, conv, List<byte[]>)
constexpr uintptr_t kDispatchRva = 0x35BA5E0;  // static void dispatch(string name, data, conv, List<byte[]>)
constexpr uintptr_t kListenRva = 0x35C1818;    // static void add_listener(string name, delegate)
constexpr uintptr_t kUntrackRva = 0x35B82D4;   // tracker.remove(int req)
constexpr uintptr_t kDecodeRva = 0x3ED9F04;    // static object Json.Decode(string)
constexpr uintptr_t kEncodeRva = 0x3ED9F28;    // static string Json.Encode(object)
constexpr uintptr_t kReadyRva = 0x35C1CFC;     // bool ready(this): connected && signed in
constexpr size_t kTrackerField = 0x28;

// Friend call sites of the ready check (RVA of the bl): accept/decline/remove/add,
// friend requests, clear inbox, profile add/remove, short info, online status.
// Only these see "ready" while the bridge is signed in; clans, squads, likes and
// everything else keep the stock answer.
constexpr uintptr_t kFriendReadySites[] = {
    0x1E1A3E8, 0x20F34E4, 0x235C69C, 0x235D850, 0x235F51C, 0x2360B48,
    0x2362038, 0x23639F0, 0x2364628, 0x23647D8, 0x2369218,
    0x23AC568, 0x23AC68C, 0x23AC88C, 0x2500674, 0x25009D0, 0x2500BB8,
    0x250CE28, 0x250CFD8, 0x4135634, 0x41357E4,
};         // WebSocketManager: request timeout tracker

constexpr int32_t kOwnReqBase = 900000000;
constexpr int32_t kOwnAuthReq = kOwnReqBase + 1;
constexpr size_t kMaxLine = 60000u;
constexpr size_t kMaxQueue = 256u;
constexpr int kMaxDeliveriesPerTick = 16;

// Events the bridge carries; everything else stays on the stock path.
constexpr const char* kEvents[] = {
    "get_users_info_by_param_v3", "friend_request", "accept_friend",
    "reject_invite_friendship", "reject_friendship", "delete_friend_invites",
    "get_all_short_info_by_id_v3", "get_info_by_id_v3",
};
// subscribe / unsubscribe are carried for these types only.
constexpr const char* kTopics[] = {
    "friends_list", "friend_invites", "player_online", "all_short_info_by_id_v3", "info_by_id_v3",
};

using SendFn = bool (*)(void* self, void* name, void* args, void* bytes, void* method);
using ListenFn = void (*)(void* name, void* callback, void* method);
using ReadyFn = bool (*)(void* self, void* method);
inline ReadyFn g_orig_ready = nullptr;
// v11.49: set by sio_local_2313 (clans) when it chains into these hooks
// instead of hooking the same addresses (shadowhook runs in UNIQUE mode).
using ExtraReadyFn = bool (*)(void* self, void* method, uintptr_t ret_rva);
inline ExtraReadyFn g_extra_ready = nullptr;

// The stock args cache (0x35C33D8) and its lookup (0x35C3E54) key on the Socket
// object (manager+0x50), which never exists here: the lookup throws and every
// reply would reach its handler without the request's arguments. The bridge
// keeps them itself, pinned by a GC handle, per req_id (main thread only).
inline uint32_t (*g_gchandle_new)(void* object, bool pinned) = nullptr;
inline void* (*g_gchandle_target)(uint32_t handle) = nullptr;
inline void (*g_gchandle_free)(uint32_t handle) = nullptr;
inline std::map<int32_t, uint32_t> g_args;
constexpr size_t kMaxArgs = 128u;

inline void keep_args(int32_t req, void* args) {
    if (g_gchandle_new == nullptr || req <= 0) return;
    if (g_args.size() >= kMaxArgs) {  // oldest first: replies that never came
        g_gchandle_free(g_args.begin()->second);
        g_args.erase(g_args.begin());
    }
    auto found = g_args.find(req);
    if (found != g_args.end()) g_gchandle_free(found->second);
    g_args[req] = g_gchandle_new(args, false);
}

inline void* take_args(int32_t req) {
    auto found = g_args.find(req);
    if (found == g_args.end()) return nullptr;
    void* args = g_gchandle_target(found->second);
    g_gchandle_free(found->second);
    g_args.erase(found);
    return args;
}
inline std::atomic<bool> g_signed_in{false};
inline uint32_t g_ready_logged = 0u;

inline SendFn g_orig_send = nullptr;
inline ListenFn g_orig_listen = nullptr;

inline const void* g_cache = nullptr;
inline const void* g_conv = nullptr;
inline const void* g_callback = nullptr;
inline const void* g_task = nullptr;
inline const void* g_dispatch = nullptr;
inline const void* g_untrack = nullptr;
inline const void* g_decode = nullptr;
inline const void* g_encode = nullptr;
inline const void* g_get_pref = nullptr;
inline uintptr_t g_base = 0u;

inline bool g_enabled = false;
inline uint16_t g_port = 0u;

// Main thread only.
inline void* g_manager = nullptr;
inline uint32_t g_sends_logged = 0u;
inline uint32_t g_listens_logged = 0u;
inline uint32_t g_delivered = 0u;
inline uint32_t g_failed = 0u;

// Shared with the worker.
inline std::mutex g_lock;
inline std::deque<std::string> g_outbox;  // lines to the backend
inline std::deque<std::string> g_inbox;   // lines for the game
inline std::string g_hello;               // the auth_v2 line; empty until the nickname is known
inline std::atomic<bool> g_worker_started{false};

// ------------------------------------------------------------------ text helpers

inline bool one_of(const std::string& text, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (text == list[i]) return true;
    return false;
}

inline std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8u);
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buffer[8];
                    snprintf(buffer, sizeof(buffer), "\\u%04x", c);
                    out += buffer;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

// The string value of a top-level-looking "key":"value" (first occurrence); empty if absent.
inline std::string string_field(const std::string& json, const char* key) {
    const std::string needle = std::string("\"") + key + "\":\"";
    const size_t at = json.find(needle);
    if (at == std::string::npos) return std::string();
    const size_t start = at + needle.size();
    const size_t end = json.find('"', start);
    return end == std::string::npos ? std::string() : json.substr(start, end - start);
}

// The integer value of "key":n (first occurrence); fallback if absent.
inline int64_t number_field(const std::string& json, const char* key, int64_t fallback) {
    const std::string needle = std::string("\"") + key + "\":";
    const size_t at = json.find(needle);
    if (at == std::string::npos) return fallback;
    const char* p = json.c_str() + at + needle.size();
    if (*p == '"') ++p;
    char* end = nullptr;
    const long long value = strtoll(p, &end, 10);
    return end == p ? fallback : static_cast<int64_t>(value);
}

// Splits a bridge line {"e":"name","a":{...}} as the backend writes it.
inline bool split_line(const std::string& line, std::string* name, std::string* args) {
    static const char kHead[] = "{\"e\":\"";
    static const char kMid[] = "\",\"a\":";
    if (line.compare(0, sizeof(kHead) - 1u, kHead) != 0 || line.empty() || line.back() != '}') return false;
    const size_t mid = line.find(kMid, sizeof(kHead) - 1u);
    if (mid == std::string::npos) return false;
    *name = line.substr(sizeof(kHead) - 1u, mid - (sizeof(kHead) - 1u));
    const size_t start = mid + sizeof(kMid) - 1u;
    *args = line.substr(start, line.size() - 1u - start);
    return !name->empty() && name->size() <= 64u && !args->empty() && (*args)[0] == '{';
}

inline std::string managed_text(void* managed, size_t max_units = 64u) {
    return managed == nullptr ? std::string() : il2cpp::to_utf8(managed, max_units);
}

inline bool call(const void* info, void* self, void** params, const char* label, void** result = nullptr) {
    return info != nullptr && exception_trace_2313::invoke(info, self, params, label, result);
}

// ------------------------------------------------------------------ worker (no managed code)

inline bool send_all(int fd, const std::string& line) {
    size_t sent = 0u;
    while (sent < line.size()) {
        const ssize_t n = ::send(fd, line.data() + sent, line.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline int connect_backend() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(g_port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        ::close(fd);
        return -1;
    }
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return fd;
}

inline void own_subscriptions(int fd) {
    send_all(fd, "{\"e\":\"subscribe\",\"a\":{\"type\":\"friends_list\",\"req_id\":900000002}}\n");
    send_all(fd, "{\"e\":\"subscribe\",\"a\":{\"type\":\"friend_invites\",\"req_id\":900000003}}\n");
}

// One connection: sign in, then pump both directions until it breaks.
inline void serve(int fd, const std::string& hello) {
    if (!send_all(fd, hello)) return;
    bool signed_in = false;
    std::string pending;
    char buffer[8192];
    for (;;) {
        if (signed_in) {
            std::deque<std::string> lines;
            {
                std::lock_guard<std::mutex> guard(g_lock);
                lines.swap(g_outbox);
            }
            for (const std::string& line : lines)
                if (!send_all(fd, line)) return;  // the lines are lost; their requests time out in the game
        }
        pollfd p{fd, POLLIN, 0};
        const int ready = ::poll(&p, 1, 50);
        if (ready < 0 && errno != EINTR) return;
        if (ready <= 0) continue;
        const ssize_t n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) return;
        pending.append(buffer, static_cast<size_t>(n));
        size_t newline;
        while ((newline = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, newline);
            pending.erase(0, newline + 1u);
            const int64_t req = number_field(line, "req_id", -1);
            if (req >= kOwnReqBase) {
                const std::string result = string_field(line, "result");
                if (req == kOwnAuthReq) {
                    signed_in = result == "ok";
                    g_signed_in.store(signed_in, std::memory_order_release);
                    LOGI("redux-social: bridge sign-in %s", signed_in ? "ok" : result.c_str());
                    if (!signed_in) return;
                    own_subscriptions(fd);
                } else {
                    LOGI("redux-social: own request %" PRId64 " -> %s", req, result.c_str());
                }
                continue;
            }
            std::lock_guard<std::mutex> guard(g_lock);
            if (g_inbox.size() < kMaxQueue) g_inbox.push_back(std::move(line));
        }
        if (pending.size() > kMaxLine) return;
    }
}

inline void worker() {
    uint32_t failures = 0u;
    for (;;) {
        std::string hello;
        {
            std::lock_guard<std::mutex> guard(g_lock);
            hello = g_hello;
        }
        if (hello.empty()) {
            usleep(200000);
            continue;
        }
        const int fd = connect_backend();
        if (fd < 0) {
            ++failures;
            if (failures <= 3u || failures % 20u == 0u)
                LOGW("redux-social: bridge 127.0.0.1:%u unreachable (errno %d, try %" PRIu32 ")", g_port, errno, failures);
            sleep(3);
            continue;
        }
        LOGI("redux-social: bridge connected to 127.0.0.1:%u", g_port);
        failures = 0u;
        serve(fd, hello);
        g_signed_in.store(false, std::memory_order_release);
        ::close(fd);
        LOGW("redux-social: bridge connection closed; reconnecting");
        sleep(2);
    }
}

// ------------------------------------------------------------------ main thread

inline std::string nickname() {
    if (g_get_pref != nullptr && il2cpp::string_new != nullptr) {
        void* params[2] = {il2cpp::string_new("NamePlayer"), nullptr};
        void* value = nullptr;
        if (call(g_get_pref, nullptr, params, "PlayerPrefs.GetString", &value)) {
            std::string nick = managed_text(value, 32u);
            if (!nick.empty()) return nick;
        }
    }
    return backend_emu_store::nickname();
}

inline void prepare_hello() {
    const std::string id = backend_emu_store::player_id();
    const std::string nick = nickname();
    std::string line = "{\"e\":\"auth_v2\",\"a\":{\"req_id\":" + std::to_string(kOwnAuthReq) +
                       ",\"uniq_id\":\"" + json_escape(id) + "\",\"device\":\"redux-" + json_escape(id) +
                       "\",\"nick\":\"" + json_escape(nick) + "\"}}\n";
    LOGI("redux-social: signing in as %s (nick %zu chars)", id.c_str(), nick.size());
    std::lock_guard<std::mutex> guard(g_lock);
    g_hello = std::move(line);
}

// Hands one backend line to the game, the way WebSocketManager's OnEvent does.
inline void deliver(const std::string& line) {
    std::string name, args;
    if (!split_line(line, &name, &args)) {
        ++g_failed;
        LOGW("redux-social: malformed bridge line (%zu bytes)", line.size());
        return;
    }
    const int64_t req64 = number_field(args, "req_id", 0);
    int32_t req = static_cast<int32_t>(req64);
    void* decode_params[1] = {il2cpp::string_new(args.c_str())};
    void* data = nullptr;
    if (!call(g_decode, nullptr, decode_params, "Json.Decode", &data) || data == nullptr) {
        ++g_failed;
        return;
    }
    if (req != 0) {
        void* tracker = *reinterpret_cast<void**>(static_cast<char*>(g_manager) + kTrackerField);
        if (tracker != nullptr && g_untrack == nullptr && il2cpp::object_get_class != nullptr)
            g_untrack = il2cpp::find_method_by_address(il2cpp::object_get_class(tracker),
                                                       reinterpret_cast<void*>(g_base + kUntrackRva));
        if (tracker != nullptr && g_untrack != nullptr) {
            void* params[1] = {&req};
            call(g_untrack, tracker, params, "socket timeout remove");
        }
    }
    void* conv = req != 0 ? take_args(req) : nullptr;
    void* dispatch_params[4] = {il2cpp::string_new(name.c_str()), data, conv, nullptr};
    call(g_dispatch, nullptr, dispatch_params, "socket bus dispatch");
    void* reply_params[3] = {data, conv, nullptr};
    if (req != 0) {
        call(g_callback, g_manager, reply_params, "socket callback");
        call(g_task, g_manager, reply_params, "socket task");
    }
    ++g_delivered;
    if (g_delivered <= 40u || g_delivered % 50u == 0u)
        LOGI("redux-social: delivered %s req=%d (%zu bytes) #%" PRIu32, name.c_str(), req, args.size(), g_delivered);
}

inline void tick(int32_t /*photon_state*/) {
    if (!g_enabled) return;
    if (!g_worker_started.load(std::memory_order_acquire)) {
        prepare_hello();
        g_worker_started.store(true, std::memory_order_release);
        std::thread(worker).detach();
    }
    if (g_manager == nullptr) return;  // replies wait until the game has used the manager once
    for (int i = 0; i < kMaxDeliveriesPerTick; ++i) {
        std::string line;
        {
            std::lock_guard<std::mutex> guard(g_lock);
            if (g_inbox.empty()) return;
            line = std::move(g_inbox.front());
            g_inbox.pop_front();
        }
        deliver(line);
    }
}

// ------------------------------------------------------------------ hooks

inline bool bridge_send(void* self, const std::string& event, void* args) {
    void* encode_params[1] = {args};
    void* encoded = nullptr;
    if (!call(g_encode, nullptr, encode_params, "Json.Encode", &encoded) || encoded == nullptr) return false;
    std::string body = managed_text(encoded, kMaxLine);
    if (body.empty() || body[0] != '{') return false;
    if (event == "subscribe" || event == "unsubscribe") {
        const std::string type = string_field(body, "type");
        if (!one_of(type, kTopics, sizeof(kTopics) / sizeof(kTopics[0]))) return false;
    }
    keep_args(static_cast<int32_t>(number_field(body, "req_id", 0)), args);
    g_manager = self;
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_outbox.size() >= kMaxQueue) return false;
    g_outbox.push_back("{\"e\":\"" + event + "\",\"a\":" + body + "}\n");
    return true;
}

inline bool send_hook(void* self, void* name, void* args, void* bytes, void* method) {
    const std::string event = managed_text(name);
    bool bridged = false;
    if (g_enabled && self != nullptr && args != nullptr && bytes == nullptr &&
        (one_of(event, kEvents, sizeof(kEvents) / sizeof(kEvents[0])) || event == "subscribe" || event == "unsubscribe")) {
        bridged = bridge_send(self, event, args);
    }
    if (g_sends_logged < 200u) {
        ++g_sends_logged;
        LOGI("redux-social: send %s -> %s", event.c_str(), bridged ? "bridge" : "stock");
    }
    if (bridged) return true;
    return g_orig_send != nullptr && g_orig_send(self, name, args, bytes, method);
}

__attribute__((noinline)) inline bool ready_hook(void* self, void* method) {
    const uintptr_t site = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_base - 4u;
    if (g_signed_in.load(std::memory_order_acquire)) {
        for (uintptr_t friend_site : kFriendReadySites) {
            if (site != friend_site) continue;
            if (g_ready_logged < 40u) {
                ++g_ready_logged;
                LOGI("redux-social: ready for friend site 0x%" PRIxPTR, site);
            }
            return true;
        }
    }
    // v11.49: sio_local_2313 (clans) shares this hook and answers for its own
    // call sites; it is given the return-address RVA of the game's call.
    if (g_extra_ready != nullptr && g_extra_ready(self, method, site + 4u)) return true;
    return g_orig_ready != nullptr && g_orig_ready(self, method);
}

inline void listen_hook(void* name, void* callback, void* method) {
    if (g_listens_logged < 120u) {
        ++g_listens_logged;
        LOGI("redux-social: bus listener %s", managed_text(name).c_str());
    }
    if (g_orig_listen != nullptr) g_orig_listen(name, callback, method);
}

inline bool load_config() {
    const unsigned user = static_cast<unsigned>(getuid()) / 100000u;
    const std::string path = user == 0u
        ? std::string("/storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-social.txt")
        : "/data/local/tmp/redux-social-" + std::to_string(user) + ".txt";
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buffer[64] = {0};
    const ssize_t n = read(fd, buffer, sizeof(buffer) - 1u);
    close(fd);
    if (n <= 0) return false;
    static const char kHost[] = "127.0.0.1:";
    if (std::strncmp(buffer, kHost, sizeof(kHost) - 1u) != 0) {
        LOGE("redux-social: redux-social.txt must hold 127.0.0.1:port; bridge off");
        return false;
    }
    char* end = nullptr;
    const long port = strtol(buffer + sizeof(kHost) - 1u, &end, 10);
    if (end == buffer + sizeof(kHost) - 1u || port <= 0 || port > 65535) {
        LOGE("redux-social: bad port in redux-social.txt; bridge off");
        return false;
    }
    g_port = static_cast<uint16_t>(port);
    return true;
}

inline const void* method_at(const char* ns, const char* klass, uintptr_t rva) {
    return il2cpp::find_method_by_address(ns, klass, reinterpret_cast<void*>(g_base + rva));
}

}  // namespace detail

// Call after exception_trace_2313::install (needs il2cpp_runtime_invoke).
inline bool install_hooks(uintptr_t base) {
    using namespace detail;
    g_base = base;
    const void* send = method_at(kNs, kManager, kSendRva);
    const void* listen = method_at(kNs, kBus, kListenRva);
    g_cache = method_at(kNs, kManager, kCacheRva);
    g_conv = method_at(kNs, kManager, kConvRva);
    g_callback = method_at(kNs, kManager, kCallbackRva);
    g_task = method_at(kNs, kManager, kTaskRva);
    g_dispatch = method_at(kNs, kBus, kDispatchRva);
    g_decode = method_at("BestHTTP.JSON", "Json", kDecodeRva);
    g_encode = method_at("BestHTTP.JSON", "Json", kEncodeRva);
    g_get_pref = il2cpp::find_method_info("UnityEngine", "PlayerPrefs", "GetString", 1);
    if (void* lib = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD)) {
        g_gchandle_new = reinterpret_cast<decltype(g_gchandle_new)>(dlsym(lib, "il2cpp_gchandle_new"));
        g_gchandle_target = reinterpret_cast<decltype(g_gchandle_target)>(dlsym(lib, "il2cpp_gchandle_get_target"));
        g_gchandle_free = reinterpret_cast<decltype(g_gchandle_free)>(dlsym(lib, "il2cpp_gchandle_free"));
        if (g_gchandle_target == nullptr || g_gchandle_free == nullptr) g_gchandle_new = nullptr;
    }
    const bool found = base != 0u && send != nullptr && listen != nullptr && g_cache != nullptr &&
                       g_conv != nullptr && g_callback != nullptr && g_task != nullptr &&
                       g_dispatch != nullptr && g_decode != nullptr && g_encode != nullptr &&
                       exception_trace_2313::g_invoke != nullptr;
    if (!found) {
        LOGE("redux-social: targets not found (send=%d listen=%d cache=%d conv=%d cb=%d task=%d "
             "dispatch=%d json=%d/%d invoke=%d); friends left stock",
             send != nullptr, listen != nullptr, g_cache != nullptr, g_conv != nullptr,
             g_callback != nullptr, g_task != nullptr, g_dispatch != nullptr, g_decode != nullptr,
             g_encode != nullptr, exception_trace_2313::g_invoke != nullptr);
        return false;
    }
    g_enabled = load_config();
    const bool hooked =
        hook::install_address("WebSocketManager.send", reinterpret_cast<void*>(base + kSendRva),
                              reinterpret_cast<void*>(&send_hook), reinterpret_cast<void**>(&g_orig_send)) &&
        hook::install_address("socket bus AddListener", reinterpret_cast<void*>(base + kListenRva),
                              reinterpret_cast<void*>(&listen_hook), reinterpret_cast<void**>(&g_orig_listen)) &&
        (!g_enabled || method_at(kNs, kManager, kReadyRva) == nullptr ||
         hook::install_address("WebSocketManager.ready", reinterpret_cast<void*>(base + kReadyRva),
                               reinterpret_cast<void*>(&ready_hook), reinterpret_cast<void**>(&g_orig_ready)));
    if (hooked) redux_tick_bus::set_social(&tick);
    LOGI("redux-social: hooks %s; bridge %s%s", hooked ? "on" : "FAILED",
         g_enabled ? "to 127.0.0.1:" : "off (no redux-social.txt, observing only)",
         g_enabled ? std::to_string(g_port).c_str() : "");
    return hooked;
}

}  // namespace social_bridge_2313
