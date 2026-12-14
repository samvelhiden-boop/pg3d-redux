#pragma once

// -----------------------------------------------------------------------------
// Redux -- keeps the game away from the official servers (net_rules.h), whatever
// becomes of the redirects. Installed in JNI_OnLoad, before Unity, on libc itself, so
// it also holds if the rest of the mod never starts:
//   * always: the official servers' names do not resolve;
//   * in a launch redirected by redux-server.txt: nothing resolves, and nothing but
//     127.0.0.1 can be reached.
// If any of it cannot be installed, the game must not start.
// Not covered: addresses given as numbers in a normal launch, code that calls the
// kernel directly, and whatever the app did before loading this library.
// -----------------------------------------------------------------------------

#include <dlfcn.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>

#include "hook.h"
#include "log.h"
#include "net_rules.h"

namespace net_lock_2313 {
namespace detail {

inline std::atomic<bool> g_test{false};
inline std::atomic<int> g_logged{0};

inline void log_blocked(const char* what) {
    if (g_logged.fetch_add(1) < 64) LOGW("redux-netlock: blocked %s", what);
}

inline bool name_ok(const char* name) {
    if (net_rules::may_resolve(name, g_test.load())) return true;
    log_blocked(name);
    return false;
}

inline bool address_ok(const void* address, size_t size) {
    if (!g_test.load() || address == nullptr || size < sizeof(sa_family_t)) return true;
    sa_family_t family;
    std::memcpy(&family, address, sizeof(family));
    const auto* bytes = static_cast<const uint8_t*>(address);
    bool ok = true;
    if (family == AF_INET) {
        const size_t at = offsetof(sockaddr_in, sin_addr);
        ok = size >= at + 4u && net_rules::loopback(bytes + at, 4u);
    } else if (family == AF_INET6) {
        const size_t at = offsetof(sockaddr_in6, sin6_addr);
        ok = size >= at + 16u && net_rules::loopback(bytes + at, 16u);
    }
    if (!ok) log_blocked("an address outside the phone");
    return ok;
}

inline int unreachable() {
    errno = ENETUNREACH;
    return -1;
}

inline decltype(&::connect) o_connect = nullptr;
inline decltype(&::sendto) o_sendto = nullptr;
inline decltype(&::sendmsg) o_sendmsg = nullptr;
inline decltype(&::sendmmsg) o_sendmmsg = nullptr;
inline decltype(&::getaddrinfo) o_getaddrinfo = nullptr;
// libc's own, for Java's lookups; not in the NDK headers.
using ForNet = int (*)(const char*, const char*, const addrinfo*, unsigned, unsigned, addrinfo**);
inline ForNet o_fornet = nullptr;
inline decltype(&::gethostbyname) o_byname = nullptr;
inline decltype(&::gethostbyname2) o_byname2 = nullptr;
inline decltype(&::gethostbyname_r) o_byname_r = nullptr;
// Not in the headers before Android 6, the build's minimum.
using ByName2R = int (*)(const char*, int, hostent*, char*, size_t, hostent**, int*);
inline ByName2R o_byname2_r = nullptr;

inline int h_connect(int fd, const sockaddr* a, socklen_t n) {
    return address_ok(a, n) ? o_connect(fd, a, n) : unreachable();
}
inline ssize_t h_sendto(int fd, const void* b, size_t s, int f, const sockaddr* a, socklen_t n) {
    return address_ok(a, n) ? o_sendto(fd, b, s, f, a, n) : unreachable();
}
inline ssize_t h_sendmsg(int fd, const msghdr* m, int f) {
    if (m != nullptr && !address_ok(m->msg_name, m->msg_namelen)) return unreachable();
    return o_sendmsg(fd, m, f);
}
inline int h_sendmmsg(int fd, const mmsghdr* m, unsigned n, int f) {
    for (unsigned i = 0; m != nullptr && i < n; ++i) {
        if (!address_ok(m[i].msg_hdr.msg_name, m[i].msg_hdr.msg_namelen)) return unreachable();
    }
    return o_sendmmsg(fd, m, n, f);
}
inline int h_getaddrinfo(const char* n, const char* s, const addrinfo* h, addrinfo** r) {
    return name_ok(n) ? o_getaddrinfo(n, s, h, r) : EAI_NONAME;
}
inline int h_fornet(const char* n, const char* s, const addrinfo* h, unsigned net, unsigned mark,
                    addrinfo** r) {
    return name_ok(n) ? o_fornet(n, s, h, net, mark, r) : EAI_NONAME;
}
inline hostent* h_byname(const char* n) {
    if (name_ok(n)) return o_byname(n);
    h_errno = HOST_NOT_FOUND;
    return nullptr;
}
inline hostent* h_byname2(const char* n, int f) {
    if (name_ok(n)) return o_byname2(n, f);
    h_errno = HOST_NOT_FOUND;
    return nullptr;
}
inline int no_host(hostent** r, int* e) {
    if (r != nullptr) *r = nullptr;
    if (e != nullptr) *e = HOST_NOT_FOUND;
    return ENOENT;
}
inline int h_byname_r(const char* n, hostent* h, char* b, size_t s, hostent** r, int* e) {
    return name_ok(n) ? o_byname_r(n, h, b, s, r, e) : no_host(r, e);
}
inline int h_byname2_r(const char* n, int f, hostent* h, char* b, size_t s, hostent** r, int* e) {
    return name_ok(n) ? o_byname2_r(n, f, h, b, s, r, e) : no_host(r, e);
}

} // namespace detail

// False: something could not be installed, so the game must not start.
inline bool install(bool test) {
    using namespace detail;
    g_test.store(test);
    void* libc = dlopen("libc.so", RTLD_NOW);
    const struct {
        const char* name;
        void* hook;
        void** original;
    } all[] = {
#define REDUX_LOCK(name, hook, original) \
    {name, reinterpret_cast<void*>(&hook), reinterpret_cast<void**>(&original)}
        REDUX_LOCK("connect", h_connect, o_connect),
        REDUX_LOCK("sendto", h_sendto, o_sendto),
        REDUX_LOCK("sendmsg", h_sendmsg, o_sendmsg),
        REDUX_LOCK("sendmmsg", h_sendmmsg, o_sendmmsg),
        REDUX_LOCK("getaddrinfo", h_getaddrinfo, o_getaddrinfo),
        REDUX_LOCK("android_getaddrinfofornet", h_fornet, o_fornet),
        REDUX_LOCK("gethostbyname", h_byname, o_byname),
        REDUX_LOCK("gethostbyname2", h_byname2, o_byname2),
        REDUX_LOCK("gethostbyname_r", h_byname_r, o_byname_r),
        REDUX_LOCK("gethostbyname2_r", h_byname2_r, o_byname2_r),
#undef REDUX_LOCK
    };
    for (const auto& h : all) {
        // A normal launch needs no address check: leave its sockets alone.
        if (!test && std::strncmp(h.name, "send", 4) == 0) continue;
        if (!test && std::strcmp(h.name, "connect") == 0) continue;
        void* address = libc != nullptr ? dlsym(libc, h.name) : nullptr;
        if (!hook::install_address(h.name, address, h.hook, h.original)) return false;
    }
    LOGI("redux-netlock: on (%s)", test ? "only 127.0.0.1" : "official servers blocked");
    return true;
}

} // namespace net_lock_2313
