// Tests of net_rules.h, on the PC:
//   g++ -std=c++17 -O2 -Wall -Wextra -I opg3d/src/main/cpp tests/native/net_rules_test.cpp
#include "net_rules.h"

#include <cstdio>

namespace nr = net_rules;
static int g_checks = 0, g_failures = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failures; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

static bool loop(std::initializer_list<int> b) {
    uint8_t a[16];
    size_t n = 0;
    for (int x : b) a[n++] = static_cast<uint8_t>(x);
    return nr::loopback(a, n);
}

int main() {
    CHECK(nr::server_path(0) == "/storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-server.txt");
    CHECK(nr::server_path(10) == "/data/local/tmp/redux-server-10.txt");
    CHECK(nr::unopened(0, true, false) == nr::File::missing);
    CHECK(nr::unopened(10, true, false) == nr::File::missing);
    CHECK(nr::unopened(0, false, true) == nr::File::error);     // the main game still refuses to start
    CHECK(nr::unopened(10, false, true) == nr::File::missing);
    CHECK(nr::unopened(10, false, false) == nr::File::error);
    for (const char* h : {"server-v2.pixelgun3dserver.com", "secure.pixelgunserver.com", "pixelgun3d.com",
                          "cfg.PixelGun3D.com", "player-prefs.lightmap.com", "LIGHTMAP.COM.",
                          "acct.pixelgun3dserver.com..", "cubicgames.com"}) {
        CHECK(nr::official(h));
        CHECK(!nr::may_resolve(h, false));
        CHECK(!nr::may_resolve(h, true));
    }
    for (const char* h : {"ns.exitgamescloud.com", "ns.photonengine.io", "pixelgun3d.akamaized.net",
                          "notlightmap.com", "lightmap.com.example.net", "lightmap", "com", "", "."}) {
        CHECK(!nr::official(h));
        CHECK(nr::may_resolve(h, false));
        CHECK(!nr::may_resolve(h, true));
    }
    for (const char* h : {"127.0.0.1", "localhost", "::1"}) CHECK(nr::may_resolve(h, true) && nr::may_resolve(h, false));
    CHECK(nr::may_resolve(nullptr, true) && nr::may_resolve(nullptr, false));
    for (const char* h : {"127.0.0.1.example.com", "192.168.1.1", "8.8.8.8"}) CHECK(!nr::may_resolve(h, true));

    CHECK(loop({127, 0, 0, 1}) && loop({127, 255, 0, 9}));
    CHECK(!loop({0, 0, 0, 0}) && !loop({128, 0, 0, 1}) && !loop({192, 168, 0, 127}) && !loop({1, 0, 0, 127}));
    CHECK(loop({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}));
    CHECK(loop({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 127, 0, 0, 1}));
    CHECK(!loop({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
    CHECK(!loop({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 8, 8, 8, 8}));
    CHECK(!loop({0x20, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}));
    CHECK(!loop({127}) && !loop({}));

    std::string s;
    CHECK(nr::choose(nr::File::missing, "127.0.0.1:1", &s) == nr::Mode::normal && s.empty());
    CHECK(nr::choose(nr::File::error, "127.0.0.1:1", &s) == nr::Mode::bad && s.empty());
    for (const char* t : {"127.0.0.1:47318", "127.0.0.1:1\r\n", "127.0.0.1:65535 \t\n"}) {
        CHECK(nr::choose(nr::File::text, t, &s) == nr::Mode::test);
        CHECK(std::string(t).compare(0, s.size(), s) == 0 && s.size() >= 11);
    }
    for (const char* t : {"", "\n", "127.0.0.1", "127.0.0.1:", "127.0.0.1:0", "127.0.0.1:65536", "127.0.0.1:999999999999",
                          "127.0.0.1:80/x", "127.0.0.1:80\n127.0.0.1:81", "127.0.0.1:-1", " 127.0.0.1:80", "localhost:80",
                          "192.168.1.2:80", "server-v2.pixelgun3dserver.com:443", "x@127.0.0.1:80"}) {
        CHECK(nr::choose(nr::File::text, t, &s) == nr::Mode::bad && s.empty());
    }
    CHECK(nr::choose(nr::File::text, std::string("127.0.0.1:80\0", 13), &s) == nr::Mode::bad);
    std::printf("%s: %d checks, %d failures\n", g_failures ? "FAIL" : "PASS", g_checks, g_failures);
    return g_failures != 0;
}
