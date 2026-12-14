// Native tests for Redux v11.15: the socket/BestHTTP address rewrite of
// socket_redirect_2313.h (the backup has its own progress_backup_test.cpp).
//
// Build (from the repo root):
//   $NDK/toolchains/llvm/prebuilt/<host>/bin/clang++ --target=aarch64-linux-android30 \
//     -std=c++17 -O1 -Wall -Wextra -I opg3d/src/main/cpp tests/native/socket_redirect_test.cpp \
//     -static-libstdc++ -llog -o socket_redirect_test
// Run on the phone in a scratch directory (never the game's own folders):
//   adb push socket_redirect_test /data/local/tmp/ && adb shell 'cd /data/local/tmp && ./socket_redirect_test'
//
// The server file lives under the current directory.

#include "socket_redirect_2313.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace sr = socket_redirect_2313::detail;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(cond)) {                                                       \
            ++g_failures;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

static void write_file(const std::string& path, const std::string& text) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

static void test_server_file() {
    sr::g_server_file_override = "./redux-server.txt";
    unlink("./redux-server.txt");
    CHECK(sr::load_mode() == net_rules::Mode::normal);
    CHECK(sr::configured_server().empty());           // no file: observe only
    write_file("./redux-server.txt", "127.0.0.1:47318\r\n");
    CHECK(sr::load_mode() == net_rules::Mode::test);
    CHECK(sr::configured_server().empty());           // no verified backup: no redirect
    sr::g_redirect_allowed = true;
    CHECK(sr::configured_server() == "127.0.0.1:47318");
    unlink("./redux-server.txt");
    CHECK(sr::configured_server() == "127.0.0.1:47318");  // chosen once per launch
    write_file("./redux-server.txt", "http://evil/:1\n");
    CHECK(sr::load_mode() == net_rules::Mode::bad);
    CHECK(sr::configured_server().empty());
    sr::g_server_file_override = "./redux-server.txt/x";  // ENOTDIR
    CHECK(sr::load_mode() == net_rules::Mode::normal);
    sr::g_server_file_override = ".";                     // opens, cannot be read
    CHECK(sr::load_mode() == net_rules::Mode::bad);
}

static void test_rewrite() {
    sr::g_server_file_override = "./redux-server.txt";
    write_file("./redux-server.txt", "127.0.0.1:47318\n");
    CHECK(sr::load_mode() == net_rules::Mode::test);
    std::string out;

    CHECK(sr::rewrite("https://server-v2.pixelgun3dserver.com/socket.io/", &out));
    CHECK(out == "http://127.0.0.1:47318/socket.io/");
    CHECK(sr::rewrite("wss://server-v2.pixelgun3dserver.com/socket.io/?EIO=4&transport=websocket&client_ver=v2&c=1", &out));
    CHECK(out == "http://127.0.0.1:47318/socket.io/?EIO=4&transport=websocket&client_ver=v2&c=1"); // path and query kept
    CHECK(sr::rewrite("https://SERVER-V2.PixelGun3DServer.com:443/auth_v2/?id=1", &out));
    CHECK(out == "http://127.0.0.1:47318/auth_v2/?id=1");
    CHECK(sr::rewrite("https://pixelgun3d.com", &out));
    CHECK(out == "http://127.0.0.1:47318/");

    // Not a retired PG3D host: never rewritten (Photon, CDNs, look-alikes).
    CHECK(!sr::rewrite("wss://ns.photonengine.io:19093/", &out));
    CHECK(!sr::rewrite("https://evilpixelgun3dserver.com/socket.io/", &out));
    CHECK(!sr::rewrite("https://pixelgun3dserver.com.evil.net/", &out));
    CHECK(!sr::rewrite("ftp://server-v2.pixelgun3dserver.com/", &out));
    CHECK(!sr::rewrite("", &out));

    // Without the file the stock address stays.
    unlink("./redux-server.txt");
    sr::load_mode();
    CHECK(!sr::rewrite("https://server-v2.pixelgun3dserver.com/socket.io/", &out));

    CHECK(sr::without_query("https://h/socket.io/?token=secret") == "https://h/socket.io/?<redacted>");
    CHECK(sr::without_query("https://h/p") == "https://h/p");
}

int main() {
    test_server_file();
    test_rewrite();
    unlink("./redux-server.txt");
    std::printf("%s: %d checks, %d failures\n", g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
