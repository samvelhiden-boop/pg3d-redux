#pragma once

// -----------------------------------------------------------------------------
// Redux: persistent record of the inventory provisioning sweep.
//
// File: <app files>/opg3d-backend/provisioning.kv (key=value lines), written
// through a temporary file and rename(), so a kill during a save can never
// leave a truncated file behind.
//
// What it is NOT: it is not the record of what the player owns. Ownership
// lives in the game's own profile, written by the stock grant transaction, and
// the sweep always re-reads it. Nothing in this file can make the sweep treat
// an item as granted. It holds:
//
//   - the progress snapshot of the last census (per category: in scope, owned,
//     remaining) and the category the sweep was working on;
//   - lifetime counters (items granted across sessions, sessions, completion);
//   - the names of definitions the build hands out without an inventory record
//     (the starting arsenal: Revolver, AK47, ...). Their grant transaction runs
//     but never raises the owned count, so remembering them across launches
//     saves a pointless stock transaction per item on every launch. They are
//     reported separately ("owned without a record"), never as "granted".
//
// The file is discarded if it was written for another build or format version.
// Single-threaded: only the Unity main thread touches it (the sweep).
// -----------------------------------------------------------------------------

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>

#include "log.h"

namespace provisioning_state_2313 {
namespace detail {

constexpr const char* kDirName = "opg3d-backend";
constexpr const char* kFileName = "provisioning.kv";
constexpr const char* kFormat = "1";
constexpr const char* kBuild = "23.1.3-268411";
constexpr size_t kMaxFileBytes = 256u * 1024u;
constexpr size_t kMaxImplicit = 256u;

inline std::string g_file;
inline bool g_resolved = false;
inline bool g_loaded = false;
inline std::map<std::string, std::string> g_values;
inline std::vector<std::string> g_implicit;

inline std::string process_name() {
    const int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return std::string();
    char buffer[256];
    const ssize_t got = read(fd, buffer, sizeof(buffer) - 1u);
    close(fd);
    if (got <= 0) return std::string();
    buffer[got] = '\0';
    char* colon = std::strchr(buffer, ':');
    if (colon != nullptr) *colon = '\0';
    return std::string(buffer);
}

inline bool usable_dir(const std::string& root) {
    struct stat info {};
    if (root.empty() || stat(root.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
        return false;
    }
    const std::string dir = root + "/" + kDirName;
    if (mkdir(dir.c_str(), 0770) != 0) {
        struct stat existing {};
        if (stat(dir.c_str(), &existing) != 0 || !S_ISDIR(existing.st_mode)) {
            return false;
        }
    }
    if (access(dir.c_str(), R_OK | W_OK | X_OK) != 0) return false;
    g_file = dir + "/" + kFileName;
    return true;
}

// Android user (profile) of this process: uid = userId * 100000 + appId.
// 0 is the primary user, a work profile is e.g. 10.
inline unsigned android_user_id() {
    return static_cast<unsigned>(getuid()) / 100000u;
}

// Same private directory the emulated backend keeps its state.kv in, inside
// the app data of the Android user this process runs as. /data/data is only an
// alias of user 0, so it is tried for the primary user only.
inline void resolve() {
    if (g_resolved) return;
    g_resolved = true;
    const std::string package = process_name();
    const unsigned user = android_user_id();
    if (!package.empty() &&
        (usable_dir("/data/user/" + std::to_string(user) + "/" + package +
                    "/files") ||
         (user == 0u && usable_dir("/data/data/" + package + "/files")))) {
        LOGI("23.1.3-provisioning: state file '%s' (android user %u)",
             g_file.c_str(), user);
        return;
    }
    g_file.clear();
    LOGW("23.1.3-provisioning: no private storage reachable; progress is"
         " tracked in memory only for this session (owned items are unaffected,"
         " they live in the game profile)");
}

inline void load() {
    if (g_loaded) return;
    g_loaded = true;
    resolve();
    if (g_file.empty()) return;

    const int fd = open(g_file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        LOGI("23.1.3-provisioning: no previous state (first run of this"
             " version)");
        return;
    }
    std::string text;
    char buffer[4096];
    for (;;) {
        const ssize_t got = read(fd, buffer, sizeof(buffer));
        if (got <= 0) break;
        text.append(buffer, static_cast<size_t>(got));
        if (text.size() > kMaxFileBytes) break;
    }
    close(fd);

    std::map<std::string, std::string> values;
    std::vector<std::string> implicit;
    size_t start = 0u;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1u;
        const size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0u) continue;
        const std::string key = line.substr(0u, eq);
        const std::string value = line.substr(eq + 1u);
        if (key == "implicit") {
            if (!value.empty() && implicit.size() < kMaxImplicit) {
                implicit.push_back(value);
            }
        } else {
            values[key] = value;
        }
    }

    if (values["format"] != kFormat || values["build"] != kBuild) {
        LOGW("23.1.3-provisioning: state file belongs to format '%s' build '%s';"
             " ignored (owned items are unaffected)",
             values["format"].c_str(), values["build"].c_str());
        return;
    }
    g_values = values;
    g_implicit = implicit;
    LOGI("23.1.3-provisioning: previous state loaded (lifetime granted %s,"
         " sessions %s, last category '%s', %zu definitions owned without a"
         " record)",
         g_values["lifetime_granted"].c_str(), g_values["sessions"].c_str(),
         g_values["last_category"].c_str(), g_implicit.size());
}

inline void save() {
    if (g_file.empty()) return;
    g_values["format"] = kFormat;
    g_values["build"] = kBuild;
    g_values["updated_unix"] = std::to_string(static_cast<long long>(time(nullptr)));

    std::string text;
    for (const auto& entry : g_values) {
        text += entry.first;
        text += '=';
        text += entry.second;
        text += '\n';
    }
    for (const std::string& name : g_implicit) {
        text += "implicit=";
        text += name;
        text += '\n';
    }

    const std::string temporary = g_file + ".tmp";
    const int fd =
        open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0660);
    if (fd < 0) {
        LOGW("23.1.3-provisioning: cannot write '%s' (errno %d)",
             temporary.c_str(), errno);
        return;
    }
    size_t written = 0u;
    while (written < text.size()) {
        const ssize_t put =
            write(fd, text.data() + written, text.size() - written);
        if (put <= 0) break;
        written += static_cast<size_t>(put);
    }
    fsync(fd);
    close(fd);
    if (written != text.size()) {
        unlink(temporary.c_str());
        LOGW("23.1.3-provisioning: short write of the state file; previous"
             " state kept");
        return;
    }
    if (rename(temporary.c_str(), g_file.c_str()) != 0) {
        LOGW("23.1.3-provisioning: rename of the state file failed (errno %d)",
             errno);
    }
}

}  // namespace detail

inline void load() { detail::load(); }
inline void save() { detail::save(); }

inline int64_t get_int(const char* key, int64_t fallback) {
    detail::load();
    const auto found = detail::g_values.find(key);
    if (found == detail::g_values.end() || found->second.empty()) return fallback;
    return std::strtoll(found->second.c_str(), nullptr, 10);
}

inline void set_int(const char* key, int64_t value) {
    detail::g_values[key] = std::to_string(static_cast<long long>(value));
}

inline std::string get(const char* key) {
    detail::load();
    const auto found = detail::g_values.find(key);
    return found == detail::g_values.end() ? std::string() : found->second;
}

inline void set(const char* key, const std::string& value) {
    std::string clean;
    for (const char c : value) {
        if (c != '\n' && c != '\r') clean += c;
    }
    detail::g_values[key] = clean;
}

inline const std::vector<std::string>& implicit_names() {
    detail::load();
    return detail::g_implicit;
}

inline void add_implicit(const std::string& name) {
    detail::load();
    if (name.empty() || name.find('\n') != std::string::npos) return;
    for (const std::string& known : detail::g_implicit) {
        if (known == name) return;
    }
    if (detail::g_implicit.size() < detail::kMaxImplicit) {
        detail::g_implicit.push_back(name);
    }
}

}  // namespace provisioning_state_2313
