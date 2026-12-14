// Native tests for the downloaded-bundle index step of assets_data_2313.h
// (Redux v11.6): bundle_key() and register_bundles().
//
// Build (from the repo root):
//   $NDK/toolchains/llvm/prebuilt/<host>/bin/clang++ --target=aarch64-linux-android30 \
//     -std=c++17 -O1 -Wall -Wextra -I opg3d/src/main/cpp tests/native/assets_index_test.cpp \
//     -static-libstdc++ -llog -lz -o assets_index_test
// Run on the phone in a scratch directory (never the game's own folders):
//   adb push assets_index_test /data/local/tmp/ && adb shell /data/local/tmp/assets_index_test
//
// The test writes a real STORED ZIP, reads it back through the module's own
// read_directory(), and checks what register_bundles() does to an index file
// in a temporary tree.

#include "assets_data_2313.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ad = assets_data_2313::detail;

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

static const char* kHexA = "0123456789abcdef0123456789abcdef";
static const char* kHexB = "fedcba9876543210fedcba9876543210";
static const char* kHexC = "00112233445566778899aabbccddeeff";
static const char* kHexD = "ffeeddccbbaa99887766554433221100";
static const char* kHexE = "A0B1C2D3E4F5A6B7C8D9E0F1A2B3C4D5";  // upper case is hex too

struct Item {
    std::string name;
    std::string data;
};

static void put16(std::string* out, uint16_t v) {
    out->push_back(static_cast<char>(v & 0xFF));
    out->push_back(static_cast<char>(v >> 8));
}
static void put32(std::string* out, uint32_t v) {
    put16(out, static_cast<uint16_t>(v & 0xFFFF));
    put16(out, static_cast<uint16_t>(v >> 16));
}

// Minimal STORED ZIP writer.
static std::string make_zip(const std::vector<Item>& items) {
    std::string body;
    std::string central;
    for (const Item& item : items) {
        const uint32_t crc = static_cast<uint32_t>(
            crc32(0L, reinterpret_cast<const Bytef*>(item.data.data()),
                  static_cast<uInt>(item.data.size())));
        const uint32_t offset = static_cast<uint32_t>(body.size());
        const uint32_t size = static_cast<uint32_t>(item.data.size());
        const uint16_t name_length = static_cast<uint16_t>(item.name.size());

        put32(&body, 0x04034b50u);
        put16(&body, 20); put16(&body, 0); put16(&body, 0);
        put16(&body, 0); put16(&body, 0);
        put32(&body, crc); put32(&body, size); put32(&body, size);
        put16(&body, name_length); put16(&body, 0);
        body += item.name;
        body += item.data;

        put32(&central, 0x02014b50u);
        put16(&central, 20); put16(&central, 20); put16(&central, 0);
        put16(&central, 0); put16(&central, 0); put16(&central, 0);
        put32(&central, crc); put32(&central, size); put32(&central, size);
        put16(&central, name_length); put16(&central, 0); put16(&central, 0);
        put16(&central, 0); put16(&central, 0); put32(&central, 0);
        put32(&central, offset);
        central += item.name;
    }
    std::string zip = body + central;
    put32(&zip, 0x06054b50u);
    put16(&zip, 0); put16(&zip, 0);
    put16(&zip, static_cast<uint16_t>(items.size()));
    put16(&zip, static_cast<uint16_t>(items.size()));
    put32(&zip, static_cast<uint32_t>(central.size()));
    put32(&zip, static_cast<uint32_t>(body.size()));
    put16(&zip, 0);
    return zip;
}

static bool write_file(const std::string& path, const std::string& data) {
    std::string parent = path.substr(0, path.rfind('/'));
    ad::ensure_directory_tree(parent.c_str());
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    std::fclose(file);
    return ok;
}

static bool read_file(const std::string& path, std::string* out) {
    return ad::read_small_file(path.c_str(), out);
}

static bool exists(const std::string& path) {
    struct stat info {};
    return stat(path.c_str(), &info) == 0;
}

static void remove_tree(const std::string& path) {
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) {
        unlink(path.c_str());
        return;
    }
    while (dirent* entry = readdir(dir)) {
        if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        remove_tree(path + "/" + entry->d_name);
    }
    closedir(dir);
    rmdir(path.c_str());
}

static void test_bundle_key() {
    std::string key;
    CHECK(ad::bundle_key((std::string("alpha/") + kHexA + "/alpha").c_str(), &key));
    CHECK(key == std::string("alpha/") + kHexA);
    CHECK(ad::bundle_key((std::string("e/") + kHexE + "/e").c_str(), &key));
    CHECK(!ad::bundle_key((std::string("alpha/") + kHexA + "/beta").c_str(), &key));
    CHECK(!ad::bundle_key((std::string("alpha/") + kHexA + "/alph").c_str(), &key));
    CHECK(!ad::bundle_key((std::string("alpha/") + kHexA + "/alphaa").c_str(), &key));
    CHECK(!ad::bundle_key("alpha/0123456789abcdef0123456789abcdeg/alpha", &key));  // 'g'
    CHECK(!ad::bundle_key("alpha/0123456789abcdef/alpha", &key));                  // short
    CHECK(!ad::bundle_key((std::string("alpha/") + kHexA + "/alpha/x").c_str(), &key));
    CHECK(!ad::bundle_key((std::string("/") + kHexA + "/").c_str(), &key));
    CHECK(!ad::bundle_key("alpha", &key));
    CHECK(!ad::bundle_key("", &key));
}

int main() {
    test_bundle_key();

    char cwd[512];
    if (getcwd(cwd, sizeof(cwd)) == nullptr) return 2;
    const std::string top = std::string(cwd) + "/assets-index-test";
    remove_tree(top);
    const std::string files = top + "/files";
    const std::string root = files + "/Cache/bundles";
    const std::string index_path = files + "/Cache/Info/names";
    const std::string zip_path = top + "/data.zip";

    const std::string a = std::string("alpha/") + kHexA + "/alpha";
    const std::string b = std::string("beta/") + kHexB + "/beta";
    const std::string c = std::string("gamma/") + kHexC + "/gamma";
    const std::string d = std::string("delta/") + kHexD + "/delta";
    const std::vector<Item> items = {
        {"Cache/bundles/" + a, "AAAAA"},
        {"Cache/bundles/" + b, "BBBBBBB"},
        {"Cache/bundles/" + c, "CCCCCC"},        // on disk with the wrong size
        {"Cache/bundles/" + d, "DDDD"},          // not on disk
        {"Cache/bundles/eps/not-a-hash/eps", "E"},
        {std::string("Cache/bundles/zeta/") + kHexA + "/other", "Z"},
        {std::string("Cache/other/x/") + kHexA + "/x", "X"},   // outside the root
        {std::string("Cache/bundles/eta/") + kHexA + "/eta/deep", "H"},
        {"Cache/bundles/", ""},                  // directory entry
    };
    CHECK(write_file(zip_path, make_zip(items)));

    // What is on disk: a and b intact, c truncated, d absent, the rest present.
    CHECK(write_file(root + "/" + a, "AAAAA"));
    CHECK(write_file(root + "/" + b, "BBBBBBB"));
    CHECK(write_file(root + "/" + c, "CCC"));
    CHECK(write_file(root + "/eps/not-a-hash/eps", "E"));
    CHECK(write_file(root + "/zeta/" + kHexA + "/other", "Z"));
    CHECK(write_file(files + "/Cache/other/x/" + kHexA + "/x", "X"));
    CHECK(write_file(root + "/eta/" + kHexA + "/eta/deep", "H"));

    ad::Archive archive;
    archive.fd = open(zip_path.c_str(), O_RDONLY | O_CLOEXEC);
    CHECK(archive.fd >= 0);
    struct stat zip_info {};
    stat(zip_path.c_str(), &zip_info);
    archive.size = static_cast<uint64_t>(zip_info.st_size);
    ad::Directory directory {};
    CHECK(ad::read_directory(archive, &directory));

    // 1. The game has no index yet: nothing is created.
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    CHECK(!exists(index_path));

    // 2. The index is a directory (unreadable): nothing changes, no crash.
    ad::ensure_directory_tree(index_path.c_str());
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    CHECK(exists(index_path));
    CHECK(!exists(index_path + ".opg3d-part"));
    rmdir(index_path.c_str());

    // 3. An index whose last line is b without a newline: b is recognised,
    //    only a is added, every existing line is kept in order.
    const std::string original = "other/1111\nbeta/" + std::string(kHexB);
    CHECK(write_file(index_path, original));
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    std::string after;
    CHECK(read_file(index_path, &after));
    CHECK(after == original + "\n" + "alpha/" + kHexA + "\n");
    CHECK(!exists(index_path + ".opg3d-part"));

    // 4. Second run: nothing to add, file unchanged.
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    std::string again;
    CHECK(read_file(index_path, &again));
    CHECK(again == after);

    // 5. c is repaired on disk: it is registered on the next run, once.
    CHECK(write_file(root + "/" + c, "CCCCCC"));
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    std::string repaired;
    CHECK(read_file(index_path, &repaired));
    CHECK(repaired == after + "gamma/" + kHexC + "\n");

    // 6. Empty index file: lines are added without a leading blank line.
    CHECK(write_file(index_path, ""));
    ad::register_bundles(directory, files.c_str(), nullptr, root.c_str());
    std::string from_empty;
    CHECK(read_file(index_path, &from_empty));
    CHECK(from_empty == "alpha/" + std::string(kHexA) + "\nbeta/" + kHexB +
                            "\ngamma/" + kHexC + "\n");

    // 7. Nothing outside the index was modified.
    std::string untouched;
    CHECK(read_file(root + "/" + b, &untouched) && untouched == "BBBBBBB");
    CHECK(!exists(root + "/" + d));

    ad::release(&directory);
    close(archive.fd);
    remove_tree(top);

    std::printf("%s %d/%d\n", g_failures == 0 ? "PASS" : "FAIL",
                g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
