#pragma once

// The parts of the Redux backup format that do not depend on the operating
// system, shared by progress_backup_2313.h (makes backups), restore_engine.h
// (restores them) and the PC tests.

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace progress_backup_2313 {
namespace detail {

// --- SHA-256 (FIPS 180-4) ----------------------------------------------------
class Sha256 {
public:
    void update(const void* data, size_t size) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        total_ += size;
        while (size > 0) {
            const size_t n = std::min(size, sizeof(block_) - used_);
            std::memcpy(block_ + used_, p, n);
            used_ += n;
            p += n;
            size -= n;
            if (used_ == sizeof(block_)) {
                compress();
                used_ = 0;
            }
        }
    }
    std::string hex() {
        const uint64_t bits = total_ * 8;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (used_ != 56) update(&zero, 1);
        uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(length, sizeof(length));
        std::string out;
        char text[9];
        for (uint32_t word : h_) {
            std::snprintf(text, sizeof(text), "%08x", word);
            out += text;
        }
        return out;
    }

private:
    static uint32_t ror(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
    void compress() {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
            0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
            0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
            0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
            0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
            0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
            0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
            0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
            0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = static_cast<uint32_t>(block_[4 * i]) << 24 |
                   static_cast<uint32_t>(block_[4 * i + 1]) << 16 |
                   static_cast<uint32_t>(block_[4 * i + 2]) << 8 | block_[4 * i + 3];
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t v[8];
        std::memcpy(v, h_, sizeof(v));
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25);
            const uint32_t t1 = v[7] + s1 + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t s0 = ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22);
            const uint32_t t2 = s0 + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j) v[j] = v[j - 1];
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i) h_[i] += v[i];
    }
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block_[64] = {};
    size_t used_ = 0;
    uint64_t total_ = 0;
};

// --- model -------------------------------------------------------------------
// kind: f file, d folder, l symlink (target in sha), x excluded, s socket/pipe.
struct Entry {
    char kind = 'f';
    std::string section;
    std::string path;
    unsigned mode = 0;
    uint64_t size = 0;
    std::string sha = "-";
    std::string source;  // absolute; not in the manifest
};

struct Result {
    std::string error;  // empty = success
    uint64_t files = 0;
    uint64_t bytes = 0;
    bool ok() const { return error.empty(); }
};

inline std::string fail(const std::string& what, const std::string& path) {
    return what + " " + path + " (errno " + std::to_string(errno) + ")";
}

// The game's progress is in Unity's PlayerPrefs; a backup without it is empty.
// When Android is interrupted while saving, the only copy may be the .bak file.
inline bool has_player_prefs(const std::vector<Entry>& entries) {
    const std::string prefix = "shared_prefs/";
    for (const Entry& e : entries) {
        if (e.kind != 'f' || e.section != "private" || e.size == 0 ||
            e.path.rfind(prefix, 0) != 0) {
            continue;
        }
        for (const std::string suffix : {".playerprefs.xml", ".playerprefs.xml.bak"}) {
            if (e.path.size() > prefix.size() + suffix.size() &&
                e.path.compare(e.path.size() - suffix.size(), suffix.size(), suffix) == 0) {
                return true;
            }
        }
    }
    return false;
}

// --- manifest ----------------------------------------------------------------
inline std::string escape(const std::string& text) {
    std::string out;
    char hex[4];
    for (unsigned char c : text) {
        if (c <= ' ' || c == '%' || c >= 0x7f) {
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

inline std::string unescape(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            out += static_cast<char>(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

inline std::string blob_name(size_t index) {
    char name[16];
    std::snprintf(name, sizeof(name), "%06zu", index);
    return name;
}

// "<kind> <section> <mode> <size> <sha256|link target|-> <path>" per entry; the
// n-th f line is data/<n>. The last line seals it: "end <files> <bytes> <sha256
// of everything before it>".
inline std::string manifest_text(const std::vector<Entry>& entries, const Result& result) {
    std::string text = "redux-backup 2\n";
    char mode[8];
    for (const Entry& e : entries) {
        std::snprintf(mode, sizeof(mode), "%04o", e.mode);
        text += std::string(1, e.kind) + " " + e.section + " " + mode + " " +
                std::to_string(e.size) + " " + escape(e.sha) + " " + escape(e.path) + "\n";
    }
    Sha256 hash;
    hash.update(text.data(), text.size());
    return text + "end " + std::to_string(result.files) + " " + std::to_string(result.bytes) +
           " " + hash.hex() + "\n";
}

inline bool safe_path(const std::string& path) {
    if (path.empty() || path[0] == '/') return false;
    return ("/" + path + "/").find("/../") == std::string::npos;
}

// Reads a sealed manifest; `folder` is for the error text only.
inline Result parse_manifest(const std::string& text, const std::string& folder,
                             std::vector<Entry>* out) {
    Result result;
    const size_t end = text.rfind("\nend ");
    if (text.rfind("redux-backup 2\n", 0) != 0 || end == std::string::npos) {
        result.error = "unfinished manifest in " + folder;
        return result;
    }
    size_t at = text.find('\n') + 1;
    while (at < end + 1) {
        const size_t stop = text.find('\n', at);
        std::vector<std::string> f;
        size_t p = at;
        while (p <= stop) {
            const size_t q = std::min(text.find(' ', p), stop);
            f.push_back(text.substr(p, q - p));
            p = q + 1;
        }
        at = stop + 1;
        Entry e;
        if (f.size() != 6 || f[0].size() != 1) {
            result.error = "bad manifest line in " + folder;
            return result;
        }
        e.kind = f[0][0];
        e.section = f[1];
        e.mode = static_cast<unsigned>(std::strtoul(f[2].c_str(), nullptr, 8));
        e.size = std::strtoull(f[3].c_str(), nullptr, 10);
        e.sha = unescape(f[4]);
        e.path = unescape(f[5]);
        if (!safe_path(e.path)) {
            result.error = "bad path in the manifest of " + folder;
            return result;
        }
        if (e.kind == 'f') {
            ++result.files;
            result.bytes += e.size;
        }
        out->push_back(e);
    }
    if (manifest_text(*out, result) != text) {
        result.error = "manifest seal mismatch in " + folder;
        return result;
    }
    if (result.files == 0 || !has_player_prefs(*out)) {
        result.error = "empty backup in " + folder;
        return result;
    }
    return result;
}

} // namespace detail
} // namespace progress_backup_2313
