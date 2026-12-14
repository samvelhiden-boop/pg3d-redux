// Tests of net_lock_2313.h with the real hooks, on the phone, without the game.
// Builds with hook.cpp, elf_sym.cpp, il2cpp.cpp and ShadowHook's objects. It runs
// the strict mode first, with reserved addresses only (192.0.2.0/24, .invalid); the
// official names are asked for only once every hook is proven to work.
#include "net_lock_2313.h"

#include <arpa/inet.h>
#include <unistd.h>

#include <cstdio>

namespace nl = net_lock_2313::detail;
static int g_checks = 0, g_failures = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failures; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

// Was it one of the hooks that refused?
template <typename F> static bool blocked(F&& f) {
    const int before = nl::g_logged.load();
    f();
    return nl::g_logged.load() > before;
}

static void names(const char* name) {
    addrinfo* r = nullptr;
    hostent h{}, *p = nullptr;
    char b[1024];
    int e = 0;
    CHECK(blocked([&] { CHECK(getaddrinfo(name, "80", nullptr, &r) == EAI_NONAME); }));
    CHECK(blocked([&] { CHECK(gethostbyname(name) == nullptr); }));
    CHECK(blocked([&] { CHECK(gethostbyname2(name, AF_INET) == nullptr); }));
    CHECK(blocked([&] { gethostbyname_r(name, &h, b, sizeof(b), &p, &e); CHECK(p == nullptr); }));
    CHECK(blocked([&] { gethostbyname2_r(name, AF_INET, &h, b, sizeof(b), &p, &e); CHECK(p == nullptr); }));
    auto f = reinterpret_cast<nl::ForNet>(dlsym(dlopen("libc.so", RTLD_NOW), "android_getaddrinfofornet"));
    CHECK(f != nullptr && blocked([&] { CHECK(f(name, "80", nullptr, 0, 0, &r) == EAI_NONAME); }));
}

static void outside(const sockaddr* a, socklen_t n) {
    const int t = socket(a->sa_family, SOCK_STREAM | SOCK_NONBLOCK, 0);
    const int u = socket(a->sa_family, SOCK_DGRAM, 0);
    iovec v{const_cast<char*>("x"), 1};
    mmsghdr m[2]{};
    m[0].msg_hdr.msg_iov = m[1].msg_hdr.msg_iov = &v;
    m[0].msg_hdr.msg_iovlen = m[1].msg_hdr.msg_iovlen = 1;
    m[1].msg_hdr.msg_name = const_cast<sockaddr*>(a);
    m[1].msg_hdr.msg_namelen = n;
    CHECK(blocked([&] { errno = 0; CHECK(connect(t, a, n) == -1 && errno == ENETUNREACH); }));
    CHECK(blocked([&] { errno = 0; CHECK(connect(u, a, n) == -1 && errno == ENETUNREACH); }));
    CHECK(blocked([&] { errno = 0; CHECK(sendto(u, "x", 1, 0, a, n) == -1 && errno == ENETUNREACH); }));
    CHECK(blocked([&] { errno = 0; CHECK(sendmsg(u, &m[1].msg_hdr, 0) == -1 && errno == ENETUNREACH); }));
    CHECK(blocked([&] { errno = 0; CHECK(sendmmsg(u, m, 2, 0) == -1 && errno == ENETUNREACH); }));
    close(t);
    close(u);
}

int main() {
    const bool on = net_lock_2313::install(true);
    CHECK(on);
    if (!on) { std::printf("FAIL: not installed\n"); return 1; }

    names("nothing.invalid");
    sockaddr_in four{};
    four.sin_family = AF_INET;
    four.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &four.sin_addr);
    outside(reinterpret_cast<sockaddr*>(&four), sizeof(four));
    sockaddr_in6 six{};
    six.sin6_family = AF_INET6;
    six.sin6_port = htons(9);
    inet_pton(AF_INET6, "2001:db8::1", &six.sin6_addr);
    outside(reinterpret_cast<sockaddr*>(&six), sizeof(six));
    inet_pton(AF_INET6, "::ffff:192.0.2.1", &six.sin6_addr);
    outside(reinterpret_cast<sockaddr*>(&six), sizeof(six));

    // The phone itself still works: a whole TCP exchange, a datagram and names.
    const int l = socket(AF_INET, SOCK_STREAM, 0), c = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t n = sizeof(here);
    CHECK(bind(l, reinterpret_cast<sockaddr*>(&here), n) == 0 && listen(l, 1) == 0);
    CHECK(getsockname(l, reinterpret_cast<sockaddr*>(&here), &n) == 0);
    CHECK(connect(c, reinterpret_cast<sockaddr*>(&here), n) == 0);
    const int s = accept(l, nullptr, nullptr);
    char b[4] = {0};
    CHECK(send(c, "abc", 3, 0) == 3 && recv(s, b, 3, 0) == 3 && std::strcmp(b, "abc") == 0);
    const int u = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(sendto(u, "x", 1, 0, reinterpret_cast<sockaddr*>(&here), n) == 1);
    addrinfo* r = nullptr;
    CHECK(getaddrinfo("127.0.0.1", "80", nullptr, &r) == 0);
    CHECK(getaddrinfo("localhost", "80", nullptr, &r) == 0);
    if (g_failures != 0) { std::printf("FAIL: %d checks, %d failures\n", g_checks, g_failures); return 1; }

    nl::g_test.store(false);  // a normal launch
    for (const char* name : {"x.pixelgun3dserver.com", "x.pixelgunserver.com", "x.lightmap.com"}) names(name);
    CHECK(!blocked([&] { CHECK(getaddrinfo("192.0.2.1", "80", nullptr, &r) == 0); }));
    CHECK(!blocked([&] { connect(u, reinterpret_cast<sockaddr*>(&four), sizeof(four)); }));
    std::printf("%s: %d checks, %d failures\n", g_failures ? "FAIL" : "PASS", g_checks, g_failures);
    return g_failures != 0;
}
