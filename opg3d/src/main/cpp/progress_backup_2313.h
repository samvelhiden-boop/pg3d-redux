#pragma once

// -----------------------------------------------------------------------------
// Redux v11.15 -- verified backup of everything the game stores on this phone.
//
// adb cannot read /data/user/<u>/com.pixel.gun3d on a non-debuggable build; it
// can read the app's external folder, so the copy goes there:
//
//   /storage/emulated/<u>/Android/data/com.pixel.gun3d/files/redux-backup/
//     manual/           made by backup-only mode, never overwritten
//     before-redirect/  made before the first redirect, never overwritten
//     last-launch/      replaced as a whole on every launch with a redirect
//     STATUS.txt        what the last run did ("ok ..." or "FAILED ...")
//   Each backup: MANIFEST.txt + data/<number> (one per file; numbered because
//   the external folder ignores case and rejects some names the game may use).
//
// Backup-only mode: while files/redux-backup.txt exists, the library constructor
// makes the backup and ends the process, before Unity, the init thread and any
// hook exist. The game cannot be played until the file is removed.
//
// Redirect: when redux-server.txt names a server, both automatic backups must
// succeed first; otherwise the process ends and nothing is redirected. Without
// either file, nothing here runs.
//
// A backup covers the app's private, device-protected and external folders
// except the caches listed in game_sections(). It is published only if every
// file was copied, the originals did not change meanwhile (second full SHA-256
// pass) and the copies read back with the same SHA-256. Anything unreadable,
// missing or empty is an error, never a skip.
//
// Nothing here restores data: see progress_restore_2313.h.
// -----------------------------------------------------------------------------

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "backup_manifest.h"
#include "leave_game.h"
#include "log.h"
#include "socket_redirect_2313.h"

namespace progress_backup_2313 {
namespace detail {

// Tests build with their own package name and base folder, so that they can
// never reach the game's data.
#ifdef REDUX_BACKUP_TEST_PACKAGE
constexpr const char* kPackage = REDUX_BACKUP_TEST_PACKAGE;
constexpr const char* kBase = REDUX_BACKUP_TEST_BASE;
#else
constexpr const char* kPackage = "com.pixel.gun3d";
constexpr const char* kBase = "";
#endif

constexpr uint64_t kMaxTotalBytes = 2ull * 1024 * 1024 * 1024;
constexpr uint64_t kFreeReserve = 256ull * 1024 * 1024;
constexpr int kMaxDepth = 32;
constexpr int kAttempts = 3;
// Group-readable: in the external folder adb reads through the ext_data_rw group.
constexpr mode_t kDirMode = 0770;
constexpr mode_t kFileMode = 0660;

// --- model -------------------------------------------------------------------
// One backed-up folder. Excluded names are relative to the root.
struct Section {
    std::string name;
    std::string root;
    std::vector<std::string> exclude;
};

// Test-only fault injection: called between copying and verification.
using FaultFn = void (*)(const std::string& staging);
inline FaultFn g_test_fault = nullptr;
inline uint64_t g_max_total = kMaxTotalBytes;

inline unsigned user_id() { return static_cast<unsigned>(getuid()) / 100000u; }

inline std::string external_files() {
    return std::string(kBase) + "/storage/emulated/" + std::to_string(user_id()) +
           "/Android/data/" + kPackage + "/files";
}

inline std::vector<Section> game_sections() {
    const std::string user = std::to_string(user_id());
    const std::string base = kBase;
    return {
        {"private", base + "/data/user/" + user + "/" + kPackage, {"cache", "code_cache", "lib", "no_backup/redux-restore"}},
        {"device", base + "/data/user_de/" + user + "/" + kPackage, {"cache", "code_cache"}},
        {"external", external_files(), {"Cache", "il2cpp", "redux-backup"}},
    };
}

// --- file helpers ------------------------------------------------------------
inline bool is_dir(const std::string& path) {
    struct stat st {};
    return lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

inline bool exists(const std::string& path) {
    struct stat st {};
    return lstat(path.c_str(), &st) == 0;
}

inline bool make_dirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i != path.size() && path[i] != '/') continue;
        const std::string partial = path.substr(0, i);
        if (is_dir(partial)) continue;
        if (mkdir(partial.c_str(), kDirMode) != 0 && errno != EEXIST) return false;
    }
    return true;
}

inline bool write_all(int fd, const char* data, size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

inline bool write_text(const std::string& path, const std::string& text) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, kFileMode);
    if (fd < 0) return false;
    bool ok = write_all(fd, text.data(), text.size());
    if (fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    return ok;
}

// Reads a file, hashing it; also writes it to `to` unless that is empty.
inline bool hash_file(const std::string& from, const std::string& to, uint64_t* size,
                      std::string* sha) {
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (in < 0) return false;
    int out = -1;
    if (!to.empty()) {
        out = open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, kFileMode);
        if (out < 0) {
            close(in);
            return false;
        }
    }
    std::vector<char> buffer(64 * 1024);
    Sha256 hash;
    uint64_t total = 0;
    bool ok = true;
    for (;;) {
        const ssize_t n = read(in, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ok = false;
        if (n <= 0) break;
        hash.update(buffer.data(), static_cast<size_t>(n));
        total += static_cast<uint64_t>(n);
        if (out >= 0 && !write_all(out, buffer.data(), static_cast<size_t>(n))) {
            ok = false;
            break;
        }
    }
    close(in);
    if (out >= 0) {
        if (ok && fsync(out) != 0) ok = false;
        if (close(out) != 0) ok = false;
    }
    *size = total;
    *sha = hash.hex();
    return ok;
}

// Never follows symlinks. Only used on folders this code made itself.
inline bool remove_tree(const std::string& path) {
    struct stat st {};
    if (lstat(path.c_str(), &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) return false;
    bool ok = true;
    std::vector<std::string> names;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    closedir(dir);
    for (const std::string& name : names) ok = remove_tree(path + "/" + name) && ok;
    return rmdir(path.c_str()) == 0 && ok;
}

// --- walking the source ------------------------------------------------------
inline bool list_dir(const std::string& path, std::vector<std::string>* names) {
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) return false;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(dir);
        if (entry == nullptr) break;
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names->push_back(name);
    }
    const int error = errno;
    closedir(dir);
    errno = error;
    std::sort(names->begin(), names->end());
    return error == 0;
}

inline std::string walk(const Section& section, const std::string& relative, int depth,
                        std::vector<Entry>* out) {
    const std::string folder = relative.empty() ? section.root : section.root + "/" + relative;
    if (depth > kMaxDepth) return "too deep: " + folder;
    std::vector<std::string> names;
    if (!list_dir(folder, &names)) return fail("cannot list", folder);
    for (const std::string& name : names) {
        Entry entry;
        entry.section = section.name;
        entry.path = relative.empty() ? name : relative + "/" + name;
        entry.source = section.root + "/" + entry.path;
        if (std::find(section.exclude.begin(), section.exclude.end(), entry.path) !=
            section.exclude.end()) {
            entry.kind = 'x';
            out->push_back(entry);
            continue;
        }
        struct stat st {};
        if (lstat(entry.source.c_str(), &st) != 0) return fail("cannot stat", entry.source);
        entry.mode = st.st_mode & 07777u;
        if (S_ISDIR(st.st_mode)) {
            entry.kind = 'd';
            out->push_back(entry);
            const std::string error = walk(section, entry.path, depth + 1, out);
            if (!error.empty()) return error;
        } else if (S_ISREG(st.st_mode)) {
            entry.size = static_cast<uint64_t>(st.st_size);
            out->push_back(entry);
        } else if (S_ISLNK(st.st_mode)) {
            char target[4096];
            const ssize_t n = readlink(entry.source.c_str(), target, sizeof(target));
            if (n < 0) return fail("cannot read link", entry.source);
            entry.kind = 'l';
            entry.mode = 0;
            entry.sha.assign(target, static_cast<size_t>(n));
            out->push_back(entry);
        } else {
            entry.kind = 's';  // a socket or pipe holds no data
            out->push_back(entry);
        }
    }
    return std::string();
}

inline std::string walk_all(const std::vector<Section>& sections, std::vector<Entry>* out) {
    for (const Section& section : sections) {
        if (!is_dir(section.root)) return "missing folder " + section.root;
        const std::string error = walk(section, std::string(), 0, out);
        if (!error.empty()) return error;
    }
    return std::string();
}

inline bool read_text(const std::string& path, std::string* text) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::vector<char> buffer(64 * 1024);
    ssize_t n = 0;
    while ((n = read(fd, buffer.data(), buffer.size())) > 0 || (n < 0 && errno == EINTR)) {
        if (n > 0) text->append(buffer.data(), static_cast<size_t>(n));
    }
    close(fd);
    return n == 0;
}

// Re-reads a finished backup: sealed manifest, every file present with its
// recorded size and SHA-256, nothing extra.
inline Result verify_backup(const std::string& folder, std::vector<Entry>* out = nullptr) {
    Result result;
    std::string text;
    if (!read_text(folder + "/MANIFEST.txt", &text)) {
        result.error = "no manifest in " + folder;
        return result;
    }
    std::vector<Entry> entries;
    result = parse_manifest(text, folder, &entries);
    if (!result.ok()) return result;
    size_t index = 0;
    for (const Entry& e : entries) {
        if (e.kind != 'f') continue;
        uint64_t size = 0;
        std::string sha;
        const std::string blob = folder + "/data/" + blob_name(++index);
        if (!hash_file(blob, std::string(), &size, &sha)) {
            result.error = fail("cannot read copy of", e.path);
            return result;
        }
        if (size != e.size || sha != e.sha) {
            result.error = "SHA-256 mismatch in the copy of " + e.path;
            return result;
        }
    }
    std::vector<std::string> blobs;
    if (!list_dir(folder + "/data", &blobs) || blobs.size() != result.files) {
        result.error = "unexpected number of files in " + folder;
        return result;
    }
    if (out != nullptr) *out = entries;
    return result;
}

// --- making a backup ---------------------------------------------------------
inline Result snapshot(const std::vector<Section>& sections, const std::string& staging) {
    Result result;
    std::vector<Entry> entries;
    result.error = walk_all(sections, &entries);
    if (!result.ok()) return result;
    if (!has_player_prefs(entries)) {
        result.error = "no PlayerPrefs found: the backup would be empty";
        return result;
    }
    uint64_t total = 0;
    for (const Entry& e : entries) total += e.size;
    if (total > g_max_total) {
        result.error = "too much data: " + std::to_string(total) + " bytes";
        return result;
    }
    if (!remove_tree(staging) || !make_dirs(staging + "/data")) {
        result.error = fail("cannot prepare", staging);
        return result;
    }
    struct statvfs fs {};
    if (statvfs(staging.c_str(), &fs) != 0 ||
        static_cast<uint64_t>(fs.f_bavail) * fs.f_frsize < total + kFreeReserve) {
        result.error = "not enough free space";
        return result;
    }
    for (Entry& e : entries) {
        if (e.kind != 'f') continue;
        if (!hash_file(e.source, staging + "/data/" + blob_name(++result.files), &e.size, &e.sha)) {
            result.error = fail("cannot copy", e.source);
            return result;
        }
        result.bytes += e.size;
    }
    if (g_test_fault != nullptr) g_test_fault(staging);

    // The originals must be exactly what was copied: same entries, same content.
    std::vector<Entry> again;
    result.error = walk_all(sections, &again);
    if (!result.ok()) return result;
    if (again.size() != entries.size()) {
        result.error = "files appeared or disappeared during the backup";
        return result;
    }
    for (size_t i = 0; i < again.size(); ++i) {
        Entry& e = again[i];
        if (e.kind == 'f' && !hash_file(e.source, std::string(), &e.size, &e.sha)) {
            result.error = fail("cannot re-read", e.source);
            return result;
        }
        const Entry& was = entries[i];
        if (e.kind != was.kind || e.section != was.section || e.path != was.path ||
            e.mode != was.mode || e.size != was.size || e.sha != was.sha) {
            result.error = "changed during the backup: " + e.source;
            return result;
        }
    }
    if (!write_text(staging + "/MANIFEST.txt", manifest_text(entries, result))) {
        result.error = fail("cannot write the manifest in", staging);
        return result;
    }
    const Result check = verify_backup(staging);
    if (!check.ok()) return check;
    return result;
}

// Builds <root>/<name>.new, verifies it, then swaps it in as a whole: a failed
// run leaves the previous backup as it was, and no stale files survive.
inline Result make_backup(const std::vector<Section>& sections, const std::string& root,
                          const std::string& name) {
    const std::string target = root + "/" + name;
    const std::string staging = target + ".new";
    const std::string previous = target + ".old";
    Result result;
    if (!make_dirs(root)) {  // also before the first walk, which lists it
        result.error = fail("cannot create", root);
        return result;
    }
    if (!exists(target) && exists(previous) && rename(previous.c_str(), target.c_str()) != 0) {
        result.error = fail("cannot recover", previous);  // an interrupted swap
        return result;
    }
    // Retries: ad SDKs start before this library and may be writing their files.
    for (int attempt = 1; attempt <= kAttempts; ++attempt) {
        result = snapshot(sections, staging);
        if (result.ok()) break;
        LOGW("redux-backup: %s attempt %d: %s", name.c_str(), attempt, result.error.c_str());
        if (attempt < kAttempts) usleep(300 * 1000);
    }
    if (!result.ok()) {
        remove_tree(staging);
        return result;
    }
    if (!remove_tree(previous) ||
        (exists(target) && rename(target.c_str(), previous.c_str()) != 0) ||
        rename(staging.c_str(), target.c_str()) != 0) {
        result.error = fail("cannot publish", target);
        return result;
    }
    remove_tree(previous);
    return result;
}

// A backup that is never overwritten once good. A damaged one is kept aside.
inline Result ensure_backup(const std::vector<Section>& sections, const std::string& root,
                            const std::string& name) {
    const std::string target = root + "/" + name;
    if (exists(target)) {
        const Result existing = verify_backup(target);
        if (existing.ok()) return existing;
        std::string aside;
        for (int i = 1; aside.empty() || exists(aside); ++i) {
            aside = target + ".damaged-" + std::to_string(i);
        }
        LOGW("redux-backup: %s; kept as %s", existing.error.c_str(), aside.c_str());
        if (rename(target.c_str(), aside.c_str()) != 0) {
            Result result;
            result.error = fail("cannot set aside", target);
            return result;
        }
    }
    return make_backup(sections, root, name);
}

// --- the launch decision -----------------------------------------------------
enum class Next { start, exit_ok, exit_failed };

inline void report(const std::string& root, const std::string& name, const Result& result) {
    const std::string line =
        (result.ok() ? "ok " + name + ": " + std::to_string(result.files) + " files, " +
                           std::to_string(result.bytes) + " bytes, SHA-256 verified"
                     : "FAILED " + name + ": " + result.error);
    if (result.ok()) {
        LOGI("redux-backup: %s", line.c_str());
    } else {
        LOGE("redux-backup: %s", line.c_str());
    }
    if (!make_dirs(root) || !write_text(root + "/STATUS.txt", line + "\n")) {
        LOGE("redux-backup: cannot write %s/STATUS.txt (errno %d)", root.c_str(), errno);
    }
}

inline Next decide(const std::vector<Section>& sections, const std::string& files) {
    socket_redirect_2313::detail::g_redirect_allowed = false;
    const std::string root = files + "/redux-backup";
    if (exists(files + "/redux-backup.txt")) {
        const Result result = ensure_backup(sections, root, "manual");
        report(root, "manual", result);
        return result.ok() ? Next::exit_ok : Next::exit_failed;
    }
    const net_rules::Mode mode = socket_redirect_2313::detail::load_mode();
    if (mode == net_rules::Mode::normal) return Next::start;
    if (mode == net_rules::Mode::bad) {
        Result bad;
        bad.error = "redux-server.txt must hold 127.0.0.1:port";
        report(root, "redirect", bad);
        return Next::exit_failed;
    }
    Result result = ensure_backup(sections, root, "before-redirect");
    report(root, "before-redirect", result);
    if (!result.ok()) return Next::exit_failed;
    result = make_backup(sections, root, "last-launch");
    report(root, "last-launch", result);
    if (!result.ok()) return Next::exit_failed;
    socket_redirect_2313::detail::g_redirect_allowed = true;
    return Next::start;
}

} // namespace detail

// First thing in the library constructor, main process only. Ends the process
// in backup-only mode, and when a redirect is asked for but its file is wrong or a backup failed.
inline void run() {
    char name[256] = {0};
    const int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        const ssize_t n = read(fd, name, sizeof(name) - 1);
        close(fd);
        if (n <= 0) name[0] = '\0';
    }
    if (std::strcmp(name, detail::kPackage) != 0) return;

    const detail::Next next = detail::decide(detail::game_sections(), detail::external_files());
    if (next == detail::Next::start) return;
    LOGW("redux-backup: ending the process before Unity starts (%s)",
         next == detail::Next::exit_ok ? "backup done" : "backup failed");
    leave_game::leave(next == detail::Next::exit_ok ? 0 : 1);
}

} // namespace progress_backup_2313
