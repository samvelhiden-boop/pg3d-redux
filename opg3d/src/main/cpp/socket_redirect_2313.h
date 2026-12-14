#pragma once

// -----------------------------------------------------------------------------
// Redux v11.15 -- optional redirect of the game's own socket.io channel and of
// its BestHTTP requests to a self-hosted server (PrivateShooterBackend).
//
// backend_emu_2313.h redirects UnityWebRequest and WWW only. Two transports
// never pass through those:
//
//   * Rilisoft.WebSocket.WebSocketManager -- the socket.io channel (config,
//     progress, friends). Its address is one string field written through an
//     obfuscated setter; the getter reads it back. Names below are the real
//     23.1.3 metadata names (same ones the upstream thin client hooks,
//     SMH01-MOD-NEXT OLD-PIXEL-GUN-3D-2313-FRONTEND ws_redirect_2313.h, GPL-3.0).
//   * BestHTTP.HTTPRequest.Send -- the HTTP auth_v2 request that hands the game
//     its socket address in the stock flow.
//
// Behaviour
// ---------
// Without a server file nothing is rewritten: both surfaces are only observed
// and logged (host and path, never the query, which carries credentials). That
// is the default, so an install of this build behaves exactly like v11.14.
//
// With /storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-server.txt (in a
// work profile: /data/local/tmp/redux-server-<android user>.txt) holding "127.0.0.1:port" (reached over
// `adb reverse tcp:47318 tcp:47318`), every address whose host is a retired PG3D
// service is rebuilt as http://127.0.0.1:port<original path and query>. Plain http on
// purpose: socket.io derives ws:// from it, so no certificate is involved. The
// file is per Android user, so a work-profile copy of the game is unaffected
// unless its own profile holds the file. It is read once, when the library loads:
// adding or removing it counts from the next launch. Any other contents, or an
// unreadable file, end the game before Unity starts.
//
// An address that could not be rewritten is stopped by net_lock_2313.h.
// -----------------------------------------------------------------------------

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "hook.h"
#include "il2cpp.h"
#include "log.h"
#include "net_rules.h"

namespace socket_redirect_2313 {
namespace detail {

static_assert(sizeof(void*) == 8, "PG3D 23.1.3 target must be arm64-v8a");

constexpr const char* kManagerNs = "Rilisoft.WebSocket";
constexpr const char* kManagerClass = "WebSocketManager";
// Setter and getter of the manager's address field (0x48).
constexpr const char* kManagerSetAddress =
    "\xE4\xB8\x82\xE4\xB8\x9B\xE4\xB8\x8B\xE4\xB8\x93\xE4\xB8\x93\xE4\xB8\x88\xE4\xB8\x94\xE4\xB8\x93\xE4\xB8\x84";
constexpr const char* kManagerGetAddress =
    "\xE4\xB8\x9C\xE4\xB8\x93\xE4\xB8\x99\xE4\xB8\x90\xE4\xB8\x9E\xE4\xB8\x93\xE4\xB8\x97\xE4\xB8\x86\xE4\xB8\x88";

constexpr const char* kRetiredHosts[] = {
    "pixelgun3dserver.com",
    "pixelgun3d.com",
    "pixelgunserver.com",
};

constexpr size_t kMaxUrlLength = 4096u;

using SetStringFn = void (*)(void* self, void* value, void* method);
using GetStringFn = void* (*)(void* self, void* method);
using BestSendFn = void* (*)(void* self, void* method);
using ManagedGetFn = void* (*)(void* self, void* method);
using ManagedSetFn = void (*)(void* self, void* value, void* method);

inline SetStringFn g_orig_set_address = nullptr;
inline GetStringFn g_orig_get_address = nullptr;
inline BestSendFn g_orig_best_send = nullptr;

inline void* g_best_get_uri = nullptr;
inline void* g_best_set_uri = nullptr;
inline void* g_uri_absolute = nullptr;
inline void* g_uri_ctor = nullptr;
inline void* g_uri_class = nullptr;

inline bool g_installed = false;
// Set only by progress_backup_2313 after this launch's backups were verified.
inline bool g_redirect_allowed = false;
inline std::string g_last_seen;
inline uint64_t g_socket_rewrites = 0u;
inline uint64_t g_http_rewrites = 0u;
inline uint64_t g_http_seen = 0u;

inline unsigned android_user_id() {
    return static_cast<unsigned>(getuid()) / 100000u;
}

// Tests point this at a scratch file; never set in the game.
inline std::string g_server_file_override;

inline std::string server_file() {
    if (!g_server_file_override.empty()) return g_server_file_override;
#ifdef REDUX_BACKUP_TEST_PACKAGE  // tests never reach the game's folder
    return std::string(REDUX_BACKUP_TEST_BASE "/storage/emulated/") +
           std::to_string(android_user_id()) +
           "/Android/data/" REDUX_BACKUP_TEST_PACKAGE "/files/redux-server.txt";
#else
    return net_rules::server_path(android_user_id());
#endif
}

// This launch's choice, made once by load_mode(); the file is not read again.
inline net_rules::Mode g_mode = net_rules::Mode::normal;
// Plain bytes: a std::string could be constructed again after on_load() has set it.
inline char g_server[32] = {0};

inline net_rules::Mode load_mode() {
    net_rules::File state = net_rules::File::text;
    std::string text;
    const int fd = open(server_file().c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        const int why = errno;
        state = net_rules::unopened(android_user_id(), why == ENOENT || why == ENOTDIR,
                                    why == EACCES || why == EPERM);
        if (why != ENOENT) LOGW("redux-socket: the server file cannot be opened (errno %d)", why);
    } else {
        char buffer[256];
        const ssize_t n = read(fd, buffer, sizeof(buffer));
        close(fd);
        if (n < 0) state = net_rules::File::error;
        else text.assign(buffer, static_cast<size_t>(n));
    }
    std::string server;
    g_mode = net_rules::choose(state, text, &server);
    snprintf(g_server, sizeof(g_server), "%s", server.c_str());
    return g_mode;
}

// The server to redirect to; empty without a verified backup from this launch.
inline std::string configured_server() {
    return g_redirect_allowed ? std::string(g_server) : std::string();
}

inline bool is_managed_string(void* candidate) {
    if (candidate == nullptr || il2cpp::object_get_class == nullptr ||
        il2cpp::class_get_name == nullptr) {
        return false;
    }
    void* klass = il2cpp::object_get_class(candidate);
    if (klass == nullptr) return false;
    const char* name = il2cpp::class_get_name(klass);
    return name != nullptr && std::strcmp(name, "String") == 0;
}

inline std::string read_string(void* managed) {
    if (!is_managed_string(managed)) return std::string();
    return il2cpp::to_utf8(managed, kMaxUrlLength);
}

inline bool starts_with_ci(const std::string& text, const char* prefix) {
    const size_t length = std::strlen(prefix);
    if (text.size() < length) return false;
    for (size_t i = 0u; i < length; ++i) {
        char a = text[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + 32);
        if (a != b) return false;
    }
    return true;
}

struct Parsed {
    std::string host;
    std::string tail;  // path and query, starting with '/'
};

inline bool parse(const std::string& url, Parsed* out) {
    if (url.empty() || url.size() > kMaxUrlLength) return false;
    size_t start = 0u;
    if (starts_with_ci(url, "https://")) start = 8u;
    else if (starts_with_ci(url, "http://")) start = 7u;
    else if (starts_with_ci(url, "wss://")) start = 6u;
    else if (starts_with_ci(url, "ws://")) start = 5u;
    else return false;
    const size_t slash = url.find('/', start);
    std::string authority = url.substr(
        start, (slash == std::string::npos ? url.size() : slash) - start);
    const size_t at = authority.find('@');
    if (at != std::string::npos) authority = authority.substr(at + 1u);
    const size_t colon = authority.find(':');
    out->host = colon == std::string::npos ? authority : authority.substr(0u, colon);
    for (char& c : out->host) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    out->tail = slash == std::string::npos ? std::string("/") : url.substr(slash);
    return !out->host.empty();
}

inline bool retired(const std::string& host) {
    for (const char* suffix : kRetiredHosts) {
        const size_t n = std::strlen(suffix);
        if (host.size() >= n && host.compare(host.size() - n, n, suffix) == 0 &&
            (host.size() == n || host[host.size() - n - 1u] == '.')) {
            return true;
        }
    }
    return false;
}

// Host and path only: queries of these addresses carry session credentials.
inline std::string without_query(const std::string& url) {
    const size_t q = url.find_first_of("?#");
    return q == std::string::npos ? url : url.substr(0u, q) + "?<redacted>";
}

inline bool rewrite(const std::string& url, std::string* out) {
    Parsed parsed;
    if (!parse(url, &parsed) || !retired(parsed.host)) return false;
    const std::string server = configured_server();
    if (server.empty()) return false;
    *out = "http://" + server + parsed.tail;
    return true;
}

inline void manager_set_address_hook(void* self, void* value, void* method) {
    const std::string url = read_string(value);
    void* replacement = nullptr;
    std::string rebuilt;
    if (!url.empty() && rewrite(url, &rebuilt) && il2cpp::string_new != nullptr) {
        replacement = il2cpp::string_new(rebuilt.c_str());
        if (replacement != nullptr) {
            ++g_socket_rewrites;
            LOGI("redux-socket: socket.io address redirected (#%" PRIu64
                 ")\n  game asked for: %s\n  sent instead to: %s",
                 g_socket_rewrites, without_query(url).c_str(),
                 without_query(rebuilt).c_str());
        }
    }
    if (replacement == nullptr && !url.empty() && url != g_last_seen) {
        g_last_seen = url;
        LOGI("redux-socket: socket.io address set, left untouched: %s",
             without_query(url).c_str());
    }
    if (g_orig_set_address != nullptr) {
        g_orig_set_address(self, replacement != nullptr ? replacement : value,
                           method);
    }
}

inline void* manager_get_address_hook(void* self, void* method) {
    void* result =
        g_orig_get_address != nullptr ? g_orig_get_address(self, method) : nullptr;
    const std::string url = read_string(result);
    if (!url.empty() && url != g_last_seen) {
        g_last_seen = url;
        LOGI("redux-socket: socket.io address read: %s",
             without_query(url).c_str());
    }
    return result;
}

inline void* call_get(void* object, void* info) {
    if (object == nullptr || info == nullptr) return nullptr;
    return reinterpret_cast<ManagedGetFn>(il2cpp::method_pointer(info))(object,
                                                                         info);
}

inline void* best_send_hook(void* self, void* method) {
    if (self != nullptr) {
        void* text = call_get(call_get(self, g_best_get_uri), g_uri_absolute);
        const std::string url = text != nullptr ? il2cpp::to_utf8(text, kMaxUrlLength)
                                                : std::string();
        std::string rebuilt;
        if (!url.empty() && rewrite(url, &rebuilt)) {
            void* address = il2cpp::string_new(rebuilt.c_str());
            void* uri = il2cpp::object_new(g_uri_class);
            if (address != nullptr && uri != nullptr) {
                reinterpret_cast<ManagedSetFn>(il2cpp::method_pointer(g_uri_ctor))(
                    uri, address, g_uri_ctor);
                reinterpret_cast<ManagedSetFn>(
                    il2cpp::method_pointer(g_best_set_uri))(self, uri,
                                                            g_best_set_uri);
                ++g_http_rewrites;
                LOGI("redux-socket: BestHTTP request redirected (#%" PRIu64
                     "): %s -> %s",
                     g_http_rewrites, without_query(url).c_str(),
                     without_query(rebuilt).c_str());
            }
        } else if (!url.empty() && g_http_seen < 64u) {
            ++g_http_seen;
            LOGI("redux-socket: BestHTTP request (#%" PRIu64 "): %s",
                 g_http_seen, without_query(url).c_str());
        }
    }
    return g_orig_best_send(self, method);
}

inline bool install() {
    if (g_installed) return true;
    const bool setter =
        hook::install({kManagerNs, kManagerClass, kManagerSetAddress, 1},
                      reinterpret_cast<void*>(&manager_set_address_hook),
                      reinterpret_cast<void**>(&g_orig_set_address));
    const bool getter =
        hook::install({kManagerNs, kManagerClass, kManagerGetAddress, 0},
                      reinterpret_cast<void*>(&manager_get_address_hook),
                      reinterpret_cast<void**>(&g_orig_get_address));

    g_best_get_uri = il2cpp::find_method_info("BestHTTP", "HTTPRequest", "get_Uri", 0);
    g_best_set_uri = il2cpp::find_method_info("BestHTTP", "HTTPRequest", "set_Uri", 1);
    g_uri_absolute = il2cpp::find_method_info("System", "Uri", "get_AbsoluteUri", 0);
    g_uri_ctor = il2cpp::find_method_info("System", "Uri", ".ctor", 1);
    g_uri_class = il2cpp::find_class("System", "Uri");
    bool best = false;
    if (il2cpp::string_new != nullptr && il2cpp::object_new != nullptr &&
        g_uri_class != nullptr && il2cpp::method_pointer(g_best_get_uri) &&
        il2cpp::method_pointer(g_best_set_uri) &&
        il2cpp::method_pointer(g_uri_absolute) && il2cpp::method_pointer(g_uri_ctor)) {
        best = hook::install({"BestHTTP", "HTTPRequest", "Send", 0},
                             reinterpret_cast<void*>(&best_send_hook),
                             reinterpret_cast<void**>(&g_orig_best_send));
    }

    const std::string server = configured_server();
    LOGI("redux-socket: hooks setter=%d getter=%d besthttp=%d; %s%s", setter ? 1 : 0,
         getter ? 1 : 0, best ? 1 : 0,
         server.empty() ? "no server file, observing only (" : "redirecting to ",
         server.empty() ? (server_file() + ")").c_str() : server.c_str());
    g_installed = setter || getter || best;
    return g_installed;
}

} // namespace detail

inline bool install_hooks() { return detail::install(); }

} // namespace socket_redirect_2313
