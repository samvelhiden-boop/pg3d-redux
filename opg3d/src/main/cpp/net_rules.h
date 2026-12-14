#pragma once

// What the game may reach on the network (net_lock_2313.h enforces it). No operating
// system calls here, so that the PC tests can cover it.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace net_rules {

// The game's own servers and its publisher's, with all their subdomains. Not here:
// pixelgun3d.akamaized.net, which only hands out the game's pictures and models.
constexpr const char* kOfficial[] = {
    "pixelgun3dserver.com", "pixelgun3d.com",  "pixelgunserver.com",
    "lightmap.com",         "cubicgames.com",
};

inline bool official(const char* name) {
    if (name == nullptr) return false;
    std::string host(name);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    while (!host.empty() && host.back() == '.') host.pop_back();
    for (const char* suffix : kOfficial) {
        const size_t n = std::strlen(suffix);
        if (host.size() >= n && host.compare(host.size() - n, n, suffix) == 0 &&
            (host.size() == n || host[host.size() - n - 1u] == '.')) {
            return true;
        }
    }
    return false;
}

// May this name be looked up? `test`: the launch is redirected to the owner's server.
inline bool may_resolve(const char* name, bool test) {
    if (name == nullptr) return true;  // the machine itself
    if (test) return std::strcmp(name, "127.0.0.1") == 0 || std::strcmp(name, "localhost") == 0 ||
                     std::strcmp(name, "::1") == 0;
    return !official(name);
}

// `address`: the network-order bytes of an IPv4 (4) or IPv6 (16) address.
inline bool loopback(const uint8_t* address, size_t size) {
    if (size == 4u) return address[0] == 127u;
    if (size != 16u) return false;
    static constexpr uint8_t kOne[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    static constexpr uint8_t kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (std::memcmp(address, kOne, 16u) == 0) return true;
    return std::memcmp(address, kMapped, 12u) == 0 && address[12] == 127u;
}

enum class Mode {
    normal,  // no server file
    test,    // redirected to 127.0.0.1
    bad,     // there is a file, but not a usable one: the game must not start
};

enum class File { missing, text, error };

// The server file of an Android user. ADB may not enter a work profile's folders, so a
// copy of the game there is told by a file ADB can write; the main game never reads it.
inline std::string server_path(unsigned user) {
    if (user == 0u) return "/storage/emulated/0/Android/data/com.pixel.gun3d/files/redux-server.txt";
    return "/data/local/tmp/redux-server-" + std::to_string(user) + ".txt";
}

// What a failed open means. In a work profile a denied one counts as no file: the copy
// must not depend on a folder it may never be allowed into.
inline File unopened(unsigned user, bool absent, bool denied) {
    return absent || (denied && user != 0u) ? File::missing : File::error;
}

// `text`: the server file's contents. On `test`, `server` is "127.0.0.1:port".
inline Mode choose(File file, std::string text, std::string* server) {
    server->clear();
    if (file == File::missing) return Mode::normal;
    if (file == File::error) return Mode::bad;
    while (!text.empty() && std::strchr(" \t\r\n", text.back()) != nullptr && text.back() != '\0') {
        text.pop_back();
    }
    static constexpr char kHost[] = "127.0.0.1:";
    const size_t n = sizeof(kHost) - 1u;
    if (text.compare(0, n, kHost) != 0 || text.size() == n || text.size() > n + 5u) return Mode::bad;
    unsigned port = 0;
    for (size_t i = n; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return Mode::bad;
        port = port * 10u + static_cast<unsigned>(text[i] - '0');
    }
    if (port == 0u || port > 65535u) return Mode::bad;
    *server = text;
    return Mode::test;
}

} // namespace net_rules
