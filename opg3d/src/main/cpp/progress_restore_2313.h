#pragma once

// -----------------------------------------------------------------------------
// Redux -- connects restore_engine.h to the phone. gate() is the first thing the
// library does, before Unity, the backups and any hook. It returns only when the
// player's profile is in a known state; otherwise it ends the process.
//
// Files (in /storage/emulated/<u>/Android/data/com.pixel.gun3d/files):
//   redux-restore.txt         the request, see restore_engine.h
//   redux-restore-status.txt  what the last launch did
//   redux-backup/<name>/      the backups, see progress_backup_2313.h
// The journal and the copies for the rollback are in the app's private folder,
// in no_backup/redux-restore; they are never deleted.
// -----------------------------------------------------------------------------

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "leave_game.h"
#include "log.h"
#include "process_kind.h"
#include "progress_backup_2313.h"
#include "restore_engine.h"

namespace progress_restore_2313 {
namespace detail {

namespace pb = progress_backup_2313::detail;
namespace re = restore_engine;

class PosixFs : public re::Fs {
public:
    re::Stat stat(const std::string& path) override {
        struct stat st {};
        re::Stat out;
        if (lstat(path.c_str(), &st) != 0) {
            out.kind = errno == ENOENT || errno == ENOTDIR ? re::Kind::missing : re::Kind::error;
            return out;
        }
        out.kind = S_ISREG(st.st_mode)   ? re::Kind::file
                   : S_ISDIR(st.st_mode) ? re::Kind::dir
                                         : re::Kind::other;
        out.mode = st.st_mode & 07777u;
        return out;
    }

    bool read(const std::string& path, std::string* data) override {
        data->clear();
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return false;
        std::vector<char> buffer(64 * 1024);
        bool ok = true;
        for (;;) {
            const ssize_t n = ::read(fd, buffer.data(), buffer.size());
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) ok = false;
            if (n <= 0) break;
            data->append(buffer.data(), static_cast<size_t>(n));
        }
        close(fd);
        return ok;
    }

    bool list(const std::string& dir, std::vector<std::string>* names) override {
        names->clear();
        return pb::list_dir(dir, names);
    }

    bool write(const std::string& path, const std::string& data, unsigned mode) override {
        const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW,
                            static_cast<mode_t>(mode));
        if (fd < 0) return false;
        // Not possible in the external folder; where it matters the mode is re-read.
        fchmod(fd, static_cast<mode_t>(mode));
        bool ok = pb::write_all(fd, data.data(), data.size());
        if (fsync(fd) != 0) ok = false;
        if (close(fd) != 0) ok = false;
        return ok;
    }

    bool rename(const std::string& from, const std::string& to) override {
        return ::rename(from.c_str(), to.c_str()) == 0;
    }

    bool unlink(const std::string& path) override { return ::unlink(path.c_str()) == 0; }

    bool mkdir(const std::string& path, unsigned mode) override {
        return ::mkdir(path.c_str(), static_cast<mode_t>(mode)) == 0;
    }

    bool sync_dir(const std::string& path) override {
        const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return false;
        const bool ok = fsync(fd) == 0;
        close(fd);
        return ok;
    }

    uint64_t free_bytes(const std::string& path) override {
        struct statvfs fs {};
        if (statvfs(path.c_str(), &fs) != 0) return 0;
        return static_cast<uint64_t>(fs.f_bavail) * fs.f_frsize;
    }

    // The descriptor stays open on purpose: the kernel drops the lock when the
    // process ends, however it ends.
    bool lock(const std::string& path) override {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) return false;
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) return true;
        close(fd);
        return false;
    }
};

inline re::Config config() {
    const std::vector<pb::Section> sections = pb::game_sections();
    const std::string external = pb::external_files();
    const std::string prefs = std::string("shared_prefs/") + pb::kPackage + ".v2.playerprefs.xml";
    re::Config c;
    c.profile = sections[0].root;
    c.work = c.profile + "/no_backup/redux-restore";
    c.backups = external + "/redux-backup";
    c.request = external + "/redux-restore.txt";
    c.status = external + "/redux-restore-status.txt";
    c.files = {prefs, prefs + ".bak", "files/opg3d-backend/state.kv",
               "files/opg3d-backend/provisioning.kv"};
    c.reserve = pb::kFreeReserve;
    const std::string root = c.backups;
    c.make_backup = [sections, root](const std::string& name) {
        return pb::make_backup(sections, root, name).error;
    };
    return c;
}

} // namespace detail

inline process_kind::Kind this_process() {
    std::string raw;
    const int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return process_kind::Kind::unknown;
    char buffer[256];
    ssize_t n = 0;
    do {
        n = read(fd, buffer, sizeof(buffer));
        if (n > 0) raw.append(buffer, static_cast<size_t>(n));
    } while ((n > 0 && raw.size() < 4096) || (n < 0 && errno == EINTR));
    close(fd);
    return process_kind::classify(n >= 0, raw, detail::pb::kPackage);
}

inline void gate() {
    const process_kind::Kind kind = this_process();
    const bool start = process_kind::may_start(kind, [] {
        detail::PosixFs fs;
        const restore_engine::Config c = detail::config();
        const restore_engine::Outcome outcome = restore_engine::launch(fs, c);
        if (!outcome.start) LOGW("redux-restore: %s", outcome.text.c_str());
        return outcome.start;
    });
    if (start) return;
    if (kind == process_kind::Kind::unknown) LOGE("redux-restore: unknown process");
    LOGW("redux-restore: ending the process before Unity starts");
    if (kind == process_kind::Kind::helper) _exit(0);  // the game's window is not its own
    leave_game::leave(kind == process_kind::Kind::unknown ? 1 : 0);
}

} // namespace progress_restore_2313
