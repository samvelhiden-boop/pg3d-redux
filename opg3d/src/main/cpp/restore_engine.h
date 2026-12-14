#pragma once

// -----------------------------------------------------------------------------
// Redux -- restoring the player's profile from a backup, so that a crash at any
// moment leaves either the old profile or the new one, never a lost original.
//
// Several files cannot be replaced in one atomic step, so this is a transaction:
//
//   prepare   check the backup in full; copy the current files to <id>/undo and
//             the new ones to <id>/new; re-read both. The profile is untouched.
//   COMMIT    written to STATE (atomically): from here the restore is finished
//             or rolled back, at this launch or at any later one.
//   replace   one file at a time: write a temporary copy, re-read it, rename it
//             over the target, re-read the target. The copies are never used up.
//   DONE      all files re-read. Or, after any error: ROLLBACK -> ROLLED_BACK.
//   RELEASED / REVERTED   the first launch without a request re-read all files
//             again and let the game start, which may now change them.
//
// The game starts only when the profile's state is known: no transaction, or
// RELEASED / REVERTED. Everything else is a hold: the process ends before Unity.
// A damaged STATE, or files that match neither side, is a hold that only an
// explicit "replace" request ends.
//
// Requests (one line in the request file; while it exists the game never starts):
//   restore <id> <backup> <SHA-256 of its MANIFEST.txt>
//   undo <new id> <id of the last restore or undo>
//   replace <id> <backup> <SHA-256>     only from the blocked state
// Ids must grow; a finished id is never executed again.
//
// Content hashes decide what a file is; the step number in STATE is only a log.
// No operating system calls here: all file access goes through Fs, so the PC
// tests can interrupt or break every single operation.
// -----------------------------------------------------------------------------

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "backup_manifest.h"

namespace restore_engine {

namespace pb = progress_backup_2313::detail;

enum class Kind { missing, file, dir, other, error };

struct Stat {
    Kind kind = Kind::error;
    unsigned mode = 0;
};

// Every bool is false on failure. Nothing follows a symlink at the path itself.
struct Fs {
    virtual ~Fs() = default;
    virtual Stat stat(const std::string& path) = 0;
    virtual bool read(const std::string& path, std::string* data) = 0;  // replaces *data
    virtual bool list(const std::string& dir, std::vector<std::string>* names) = 0;
    // Creates or truncates, writes, flushes to the disk.
    virtual bool write(const std::string& path, const std::string& data, unsigned mode) = 0;
    virtual bool rename(const std::string& from, const std::string& to) = 0;
    virtual bool unlink(const std::string& path) = 0;
    virtual bool mkdir(const std::string& path, unsigned mode) = 0;
    virtual bool sync_dir(const std::string& path) = 0;
    virtual uint64_t free_bytes(const std::string& path) = 0;  // 0 on failure
    // Exclusive, non-blocking, held until the process ends.
    virtual bool lock(const std::string& path) = 0;
};

struct Config {
    std::string profile;  // the app's private folder
    std::string work;     // a folder below it
    std::string backups;
    std::string request;
    std::string status;
    // Relative to profile. [0] is PlayerPrefs, [1] Android's .bak of it.
    std::vector<std::string> files;
    uint64_t reserve = 256ull * 1024 * 1024;
    // Makes a full backup with this new name; returns an error or "".
    std::function<std::string(const std::string&)> make_backup;
};

struct Outcome {
    bool start = false;  // false: end the process before Unity
    std::string text;
};

// One side of a file: absent when sha is "-".
struct Side {
    unsigned mode = 0;
    std::string sha = "-";
    bool present() const { return sha != "-"; }
    bool operator==(const Side& o) const { return sha == o.sha && mode == o.mode; }
    bool operator!=(const Side& o) const { return !(*this == o); }
};

struct Item {
    std::string path;
    Side before, after;
};

struct Record {
    uint64_t id = 0;
    std::string kind;    // restore, undo, replace
    std::string state;   // COMMIT DONE RELEASED ROLLBACK ROLLED_BACK REVERTED
    std::string origin;  // clean, blocked (the old profile was not a valid one)
    std::string source = "-", source_sha = "-";  // the backup with the new files
    uint64_t undo_of = 0;
    std::string full = "-", full_sha = "-";  // full backup of the old profile
    uint64_t step = 0;
    std::vector<Item> items;
};

struct Request {
    std::string verb, backup, sha;
    uint64_t id = 0, target = 0;
};

inline std::string sha_of(const std::string& data) {
    pb::Sha256 h;
    h.update(data.data(), data.size());
    return h.hex();
}

inline bool is_sha(const std::string& s) {
    return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

inline bool parse_id(const std::string& s, uint64_t* out) {
    if (s.empty() || s.size() > 9 || s[0] == '0' ||
        s.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    *out = std::strtoull(s.c_str(), nullptr, 10);
    return true;
}

inline bool is_backup_name(const std::string& s) {
    return !s.empty() && s.size() <= 64 && s[0] != '.' &&
           s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                               "0123456789._-") == std::string::npos;
}

inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    size_t p = 0;
    while (p < line.size()) {
        const size_t q = std::min(line.find(' ', p), line.size());
        if (q > p) out.push_back(line.substr(p, q - p));
        p = q + 1;
    }
    return out;
}

inline void trim_end(std::string* text) {
    while (!text->empty() && std::strchr(" \r\n\t", text->back()) != nullptr &&
           text->back() != '\0') {
        text->pop_back();
    }
}

inline std::string parse_request(std::string text, Request* r) {
    trim_end(&text);
    if (text.size() > 512 || text.find('\n') != std::string::npos) {
        return "the request must be one line";
    }
    const std::vector<std::string> w = words(text);
    const std::string bad = "the request is not understood";
    if (w.size() < 3 || !parse_id(w[1], &r->id)) return bad;
    r->verb = w[0];
    if (r->verb == "undo") return w.size() == 3 && parse_id(w[2], &r->target) ? "" : bad;
    if (r->verb != "restore" && r->verb != "replace") return bad;
    if (w.size() != 4 || !is_backup_name(w[2]) || !is_sha(w[3])) return bad;
    r->backup = w[2];
    r->sha = w[3];
    return "";
}

inline std::string record_text(const Record& r) {
    std::string t = "redux-restore 1\nid " + std::to_string(r.id) + "\nkind " + r.kind +
                    "\nstate " + r.state + "\norigin " + r.origin + "\nsource " + r.source + " " +
                    r.source_sha + "\nundo_of " + std::to_string(r.undo_of) + "\nfull " + r.full +
                    " " + r.full_sha + "\nstep " + std::to_string(r.step) + "\n";
    const auto side = [](const Side& s) {
        char mode[16];
        std::snprintf(mode, sizeof(mode), "%04o ", s.mode);
        return mode + s.sha + " ";
    };
    for (const Item& i : r.items) t += "file " + side(i.before) + side(i.after) + i.path + "\n";
    return t + "end " + sha_of(t) + "\n";
}

// Accepts only exactly what record_text() writes, for exactly these files.
inline bool parse_record(const std::string& text, const std::vector<std::string>& files,
                         Record* r) {
    std::vector<std::vector<std::string>> lines;
    size_t p = 0;
    while (p < text.size()) {
        const size_t q = std::min(text.find('\n', p), text.size());
        lines.push_back(words(text.substr(p, q - p)));
        p = q + 1;
    }
    if (lines.size() != 10 + files.size()) return false;
    const size_t counts[9] = {2, 2, 2, 2, 2, 3, 2, 3, 2};
    for (size_t i = 0; i < 9; ++i) {
        if (lines[i].size() != counts[i]) return false;
    }
    r->id = std::strtoull(lines[1][1].c_str(), nullptr, 10);
    r->kind = lines[2][1];
    r->state = lines[3][1];
    r->origin = lines[4][1];
    r->source = lines[5][1];
    r->source_sha = lines[5][2];
    r->undo_of = std::strtoull(lines[6][1].c_str(), nullptr, 10);
    r->full = lines[7][1];
    r->full_sha = lines[7][2];
    r->step = std::strtoull(lines[8][1].c_str(), nullptr, 10);
    r->items.clear();
    for (size_t i = 0; i < files.size(); ++i) {
        const std::vector<std::string>& f = lines[9 + i];
        if (f.size() != 6 || f[5] != files[i]) return false;
        Item item;
        item.path = f[5];
        item.before.mode = static_cast<unsigned>(std::strtoul(f[1].c_str(), nullptr, 8));
        item.before.sha = f[2];
        item.after.mode = static_cast<unsigned>(std::strtoul(f[3].c_str(), nullptr, 8));
        item.after.sha = f[4];
        for (const Side* s : {&item.before, &item.after}) {
            if (s->present() && !is_sha(s->sha)) return false;
        }
        r->items.push_back(item);
    }
    const auto backup_ok = [](const std::string& name, const std::string& sha) {
        return name == "-" ? sha == "-" : is_backup_name(name) && is_sha(sha);
    };
    const auto one_of = [](const std::string& s, std::initializer_list<const char*> all) {
        for (const char* a : all) {
            if (s == a) return true;
        }
        return false;
    };
    return r->id > 0 && one_of(r->kind, {"restore", "undo", "replace"}) &&
           one_of(r->state,
                  {"COMMIT", "DONE", "RELEASED", "ROLLBACK", "ROLLED_BACK", "REVERTED"}) &&
           one_of(r->origin, {"clean", "blocked"}) && backup_ok(r->source, r->source_sha) &&
           backup_ok(r->full, r->full_sha) && record_text(*r) == text;
}

class Engine {
public:
    Engine(Fs& fs, const Config& config) : fs_(fs), c_(config) {}

    Outcome launch() {
        const Stat asked_stat = fs_.stat(c_.request);
        asked_ = asked_stat.kind != Kind::missing && asked_stat.kind != Kind::error;
        const Stat work = fs_.stat(c_.work);
        if (work.kind == Kind::missing && !asked_) return {true, ""};
        if (work.kind != Kind::missing && work.kind != Kind::dir) {
            return hold("BLOCKED: cannot look into " + c_.work);
        }
        std::string bad;
        if (asked_) {
            std::string text;
            bad = fs_.read(c_.request, &text) ? parse_request(text, &req_)
                                              : "the request cannot be read";
            if (!bad.empty() && work.kind == Kind::missing) {
                return hold("REFUSED: " + bad + "; nothing was changed");
            }
        }
        if (!make_dirs(c_.work, 0700)) return hold("FAILED: cannot create " + c_.work);
        // Nothing is written without the lock, not even the status.
        if (!fs_.lock(c_.work + "/LOCK")) return {false, "another restore is running"};

        const std::string blocked = assess();
        if (!asked_) {
            if (!blocked.empty()) return hold("BLOCKED: " + blocked);
            const std::string error = release();
            return error.empty() ? Outcome{true, ""} : hold("BLOCKED: " + error);
        }
        const std::string suffix = blocked.empty() ? "" : "; the game is BLOCKED: " + blocked;
        if (!bad.empty()) return hold("REFUSED: " + bad + suffix);
        if (known_ && req_.id == rec_.id) {
            return hold(blocked.empty() ? about() : "BLOCKED: " + blocked);
        }
        if (req_.id <= floor_) {
            return hold("REFUSED: the id must be above " + num(floor_) + suffix);
        }
        if (!blocked.empty() && req_.verb != "replace") {
            return hold("REFUSED: only a replace request is possible" + suffix);
        }
        if (blocked.empty() && req_.verb == "replace") {
            return hold("REFUSED: replace is only for a blocked game, use restore");
        }
        bool committed = false;
        const std::string error = prepare(blocked.empty(), &committed);
        if (!error.empty()) {
            return hold(committed ? "BLOCKED: " + error
                                  : "FAILED: " + error + "; the profile was not changed" + suffix);
        }
        return hold(about());
    }

private:
    static std::string num(uint64_t n) { return std::to_string(n); }
    std::string state_path() const { return c_.work + "/STATE"; }
    std::string dir_of(uint64_t id) const { return c_.work + "/" + num(id); }
    std::string target(size_t i) const { return c_.profile + "/" + c_.files[i]; }
    static std::string parent(const std::string& path) { return path.substr(0, path.rfind('/')); }

    Outcome hold(const std::string& text) {
        fs_.write(c_.status, text + "\n", 0660);  // for the person; its loss is harmless
        return {false, text};
    }

    std::string about() const {
        const std::string id = rec_.kind + " " + num(rec_.id);
        if (rec_.state == "DONE" || rec_.state == "RELEASED") {
            return "OK: " + id + " is done and verified; remove the request to play";
        }
        if (rec_.state == "ROLLED_BACK" || rec_.state == "REVERTED") {
            return "ROLLED BACK: " + id + " failed" + (why_.empty() ? "" : " (" + why_ + ")") +
                   "; the profile is as before; a new try needs a new id";
        }
        return "UNFINISHED: " + id + " is in state " + rec_.state;
    }

    // --- file helpers ---------------------------------------------------------
    // Creates what is missing below the profile folder.
    bool make_dirs(const std::string& path, unsigned mode) {
        const Stat s = fs_.stat(path);
        if (path.size() <= c_.profile.size()) return s.kind == Kind::dir;
        const std::string up = parent(path);
        if (s.kind == Kind::dir) return true;
        return s.kind == Kind::missing && make_dirs(up, mode) && fs_.mkdir(path, mode) &&
               fs_.sync_dir(up);
    }

    // Flushes the folder's contents and its own place in every folder above it: a
    // killed process may have left either made but not yet flushed.
    bool sync_up(std::string path) {
        for (; path.size() >= c_.profile.size(); path = parent(path)) {
            if (!fs_.sync_dir(path)) return false;
        }
        return true;
    }

    // Success is what a second reading shows, not what write() returned.
    bool write_checked(const std::string& path, const std::string& data, unsigned mode) {
        std::string again;
        if (!fs_.write(path, data, mode) || !fs_.read(path, &again) || again != data) return false;
        const Stat s = fs_.stat(path);
        return s.kind == Kind::file && s.mode == mode;
    }

    bool write_atomic(const std::string& path, const std::string& data) {
        std::string again;
        return write_checked(path + ".tmp", data, 0600) && fs_.rename(path + ".tmp", path) &&
               fs_.sync_dir(parent(path)) && fs_.read(path, &again) && again == data;
    }

    bool save() { return write_atomic(state_path(), record_text(rec_)); }

    bool look(size_t i, Side* side, std::string* data = nullptr) {
        const Stat s = fs_.stat(target(i));
        *side = Side();
        if (s.kind == Kind::missing) return true;
        std::string text;
        if (s.kind != Kind::file || !fs_.read(target(i), &text)) return false;
        side->mode = s.mode;
        side->sha = sha_of(text);
        if (data != nullptr) *data = text;
        return true;
    }

    bool all_match(const Record& r, bool after) {
        for (size_t i = 0; i < r.items.size(); ++i) {
            Side now;
            if (!look(i, &now) || now != (after ? r.items[i].after : r.items[i].before)) {
                return false;
            }
        }
        return true;
    }

    // Android may load PlayerPrefs between two launches (an ad SDK, before this
    // library): if there is a .bak, it deletes the xml and renames the .bak to it.
    // True if (xml, bak) is what that, finished or not, makes of (xml0, bak0), or if
    // only identical copies came or went: the game reads the same content either way.
    // Proven by the recorded SHA-256 only; any other content is a foreign change.
    static bool same_prefs(const Side& xml0, const Side& bak0, const Side& xml, const Side& bak) {
        if (xml == xml0 && bak == bak0) return true;
        const std::string& read = bak0.present() ? bak0.sha : xml0.sha;
        const auto good = [&](const Side& s) {
            return s.present() && s.sha == read && (s == xml0 || s == bak0);
        };
        if (!bak.present()) return good(xml);
        return good(bak) && (!xml.present() || xml == xml0 || good(xml));
    }

    bool all_match_or_loaded(const Record& r, bool after) {
        std::vector<Side> now(r.items.size());
        const auto want = [&](size_t i) { return after ? r.items[i].after : r.items[i].before; };
        for (size_t i = 0; i < now.size(); ++i) {
            if (!look(i, &now[i]) || (i >= 2 && now[i] != want(i))) return false;
        }
        return same_prefs(want(0), want(1), now[0], now[1]);
    }

    // --- backups --------------------------------------------------------------
    // The f entries of a manifest, in order; the blob number is the index + 1.
    using Backup = std::vector<pb::Entry>;

    std::string open_backup(const std::string& name, const std::string& sha, Backup* out,
                            std::string* actual_sha = nullptr) {
        const std::string folder = c_.backups + "/" + name;
        std::string text;
        if (!fs_.read(folder + "/MANIFEST.txt", &text)) return "no manifest in " + folder;
        const std::string is = sha_of(text);
        if (actual_sha != nullptr) *actual_sha = is;
        if (!sha.empty() && is != sha) return "another manifest SHA-256 in " + folder;
        std::vector<pb::Entry> all;
        const pb::Result result = pb::parse_manifest(text, folder, &all);
        if (!result.ok()) return result.error;
        for (const pb::Entry& e : all) {
            if (e.kind == 'f') out->push_back(e);
        }
        return "";
    }

    bool read_blob(const std::string& name, const Backup& b, size_t n, std::string* data) {
        return fs_.read(c_.backups + "/" + name + "/data/" + pb::blob_name(n + 1), data) &&
               data->size() == b[n].size && sha_of(*data) == b[n].sha;
    }

    std::string check_backup(const std::string& name, const Backup& b) {
        std::string data;
        for (size_t n = 0; n < b.size(); ++n) {
            if (!read_blob(name, b, n, &data)) return "damaged backup: " + b[n].path;
        }
        std::vector<std::string> names;
        if (!fs_.list(c_.backups + "/" + name + "/data", &names) || names.size() != b.size()) {
            return "unexpected number of files in the backup";
        }
        return "";
    }

    // The entry of a profile file, or b.size().
    static size_t entry_of(const Backup& b, const std::string& path) {
        size_t n = 0;
        while (n < b.size() && (b[n].section != "private" || b[n].path != path)) ++n;
        return n;
    }

    // Any intact copy of this content that belongs to the transaction.
    bool find(const Record& r, const std::string& sha, std::string* data) {
        std::vector<std::string> folders = {dir_of(r.id) + "/new/", dir_of(r.id) + "/undo/"};
        if (r.undo_of != 0) folders.push_back(dir_of(r.undo_of) + "/undo/");
        for (const std::string& folder : folders) {
            for (size_t i = 0; i < r.items.size(); ++i) {
                if (fs_.read(folder + num(i), data) && sha_of(*data) == sha) return true;
            }
        }
        const std::pair<std::string, std::string> backups[] = {{r.source, r.source_sha},
                                                               {r.full, r.full_sha}};
        for (const auto& backup : backups) {
            Backup b;
            if (backup.first == "-" || !open_backup(backup.first, backup.second, &b).empty()) {
                continue;
            }
            for (size_t n = 0; n < b.size(); ++n) {
                if (b[n].sha == sha && read_blob(backup.first, b, n, data)) return true;
            }
        }
        return false;
    }

    // --- launch ---------------------------------------------------------------
    // Finishes what was interrupted. "" = the profile's state is known; else why
    // the game must not start.
    std::string assess() {
        const Stat s = fs_.stat(state_path());
        if (s.kind == Kind::missing) return assess_without_state();
        std::string text;
        if (s.kind != Kind::file || !fs_.read(state_path(), &text) ||
            !parse_record(text, c_.files, &rec_)) {
            damaged_ = text;
            const uint64_t last = last_plan();
            floor_ = last > 0 ? last - 1 : 0;
            return "the journal " + state_path() + " is damaged";
        }
        known_ = true;
        floor_ = rec_.id;
        // What was just read must not be older again after the next power loss.
        if (!sync_up(c_.work)) return "cannot flush " + c_.work;
        if (rec_.state == "COMMIT" || rec_.state == "ROLLBACK") return roll();
        if (rec_.state == "DONE" || rec_.state == "ROLLED_BACK") {
            if (!all_match_or_loaded(rec_, rec_.state == "DONE")) {
                return "the profile changed after the restore and before the game started";
            }
        }
        return "";
    }

    // The highest id with a PLAN file; the maximum if that cannot be found out.
    uint64_t last_plan() {
        std::vector<std::string> names;
        if (!fs_.list(c_.work, &names)) return 999999999;
        uint64_t best = 0;
        for (const std::string& name : names) {
            uint64_t id = 0;
            if (!parse_id(name, &id) || id <= best) continue;
            if (fs_.stat(dir_of(id) + "/PLAN").kind != Kind::missing) best = id;
        }
        return best;
    }

    // Moves a folder without a journal out of the way; nothing is deleted.
    bool set_aside(const std::string& dir) {
        std::string stale;
        for (int k = 1; stale.empty() || fs_.stat(stale).kind != Kind::missing; ++k) {
            if (k > 1000) return false;
            stale = dir + ".stale-" + std::to_string(k);
        }
        return fs_.rename(dir, stale) && fs_.sync_dir(c_.work);
    }

    // A folder without a PLAN is an interrupted preparation, and then the profile
    // is still what undo/ holds. If it is not, the journal and the plan are lost.
    std::string check_leftovers() {
        std::vector<std::string> names;
        if (!fs_.list(c_.work, &names)) return "cannot look into " + c_.work;
        for (const std::string& name : names) {
            uint64_t id = 0;
            if (!parse_id(name, &id)) continue;
            const std::string dir = dir_of(id);
            const Kind plan = fs_.stat(dir + "/PLAN").kind;
            if (plan == Kind::error) return "cannot look into " + dir;
            if (plan != Kind::missing) continue;
            // PlayerPrefs that only Android touched, see same_prefs(); modes are not
            // known here. Nothing is proven by a copy that cannot be read.
            Side now0, now1, undo0, undo1, new1;
            if (!look(0, &now0) || !look(1, &now1)) return "cannot compare " + c_.files[0];
            now0.mode = now1.mode = 0;
            const std::pair<const char*, Side*> copies[] = {
                {"/undo/0", &undo0}, {"/undo/1", &undo1}, {"/new/1", &new1}};
            for (const auto& copy : copies) {
                std::string data;
                const Kind kind = fs_.stat(dir + copy.first).kind;
                if (kind == Kind::missing) continue;
                if (kind != Kind::file || !fs_.read(dir + copy.first, &data)) {
                    return "cannot compare " + c_.files[0];
                }
                copy.second->sha = sha_of(data);
            }
            const bool loaded =
                (undo0.present() || undo1.present()) && same_prefs(undo0, undo1, now0, now1);
            // ... or touched after an undo had put them there.
            if (!loaded && new1.present() && !now1.present() && now0.sha == new1.sha) {
                return "the journal and the plan of " + name +
                       " are missing and the profile may be half replaced";
            }
            for (size_t i = loaded ? 2 : 0; i < c_.files.size(); ++i) {
                const std::string undo = dir + "/undo/" + num(i), fresh = dir + "/new/" + num(i);
                const Kind has_undo = fs_.stat(undo).kind, has_new = fs_.stat(fresh).kind;
                Side now;
                std::string u, n;
                if (!look(i, &now) || has_undo == Kind::error || has_new == Kind::error ||
                    (has_undo == Kind::file && !fs_.read(undo, &u)) ||
                    (has_new == Kind::file && !fs_.read(fresh, &n))) {
                    return "cannot compare " + c_.files[i];
                }
                const bool deleted = has_undo == Kind::file && !now.present();
                const bool replaced = now.present() && has_new == Kind::file &&
                                      sha_of(n) == now.sha &&
                                      !(has_undo == Kind::file && sha_of(u) == now.sha);
                if (deleted || replaced) {
                    return "the journal and the plan of " + name +
                           " are missing and the profile may be half replaced";
                }
            }
            // Out of the way before the game changes the profile.
            if (!set_aside(dir)) return "cannot set aside " + dir;
        }
        return "";
    }

    // Either nothing was ever committed, or the journal is lost. PLAN, written
    // just before the first COMMIT, tells them apart.
    std::string assess_without_state() {
        const std::string traces = check_leftovers();
        if (!traces.empty()) return traces;
        const uint64_t last = last_plan();
        if (last == 0) return "";
        floor_ = last - 1;
        std::string text;
        Record plan;
        if (!fs_.read(dir_of(last) + "/PLAN", &text) || !parse_record(text, c_.files, &plan)) {
            return "the journal is missing and the plan of " + num(last) + " is damaged";
        }
        if (all_match_or_loaded(plan, true)) {
            plan.state = "RELEASED";
        } else if (plan.origin == "clean" && all_match_or_loaded(plan, false)) {
            if (asked_ && req_.id == last) return "";  // interrupted just before COMMIT: again
            plan.state = "REVERTED";
        } else {
            return "the journal is missing and the profile does not match the plan of " + num(last);
        }
        rec_ = plan;
        if (!save()) return "cannot write the journal";
        known_ = true;
        floor_ = last;
        return "";
    }

    // The last step before the game may start and change the files.
    std::string release() {
        if (!known_ || rec_.state == "RELEASED" || rec_.state == "REVERTED") return "";
        rec_.state = rec_.state == "DONE" ? "RELEASED" : "REVERTED";
        return save() ? "" : "cannot write the journal";
    }

    // --- the transaction ------------------------------------------------------
    // Brings a COMMIT to DONE, or a ROLLBACK to ROLLED_BACK.
    std::string roll() {
        if (rec_.state == "COMMIT") {
            const std::string error = replace_all(true);
            if (error.empty()) {
                rec_.state = "DONE";
                return save() ? "" : "cannot write the journal";
            }
            if (rec_.origin == "blocked") return error;  // the old files are no better
            why_ = error;
            rec_.state = "ROLLBACK";
            rec_.step = 0;
            if (!save()) return error + "; and the rollback cannot be written to the journal";
        }
        const std::string error = replace_all(false);
        if (!error.empty()) {
            return (why_.empty() ? "" : why_ + "; ") + "the rollback is not finished: " + error;
        }
        rec_.state = "ROLLED_BACK";
        return save() ? "" : "cannot write the journal";
    }

    std::string replace_all(bool forward) {
        for (size_t i = 0; i < rec_.items.size(); ++i) {
            if (!replace(i, forward)) return "cannot replace " + rec_.items[i].path;
            rec_.step = i + 1;
            if (!save()) return "cannot write the journal";
        }
        return all_match(rec_, forward) ? "" : "the files differ after the replacement";
    }

    bool replace(size_t i, bool forward) {
        const Item& item = rec_.items[i];
        const Side& want = forward ? item.after : item.before;
        const std::string path = target(i);
        const std::string dir = dir_of(rec_.id);
        Side now;
        std::string data;
        const bool readable = look(i, &now, &data);
        if (!readable && fs_.stat(path).kind != Kind::file) return false;
        if (readable && now == want) {
            // Perhaps renamed just before a crash: make sure it stays.
            return fs_.stat(parent(path)).kind == Kind::missing || sync_up(parent(path));
        }
        if (!make_dirs(dir, 0700)) return false;
        std::string spare;
        if (readable && now.sha == item.before.sha && now.present() &&
            !find(rec_, now.sha, &spare)) {
            // The saved copies went bad: this is the last one. Save it again first.
            if (!make_dirs(dir + "/undo", 0700) ||
                !write_checked(dir + "/undo/" + num(i), data, 0600) || !sync_up(dir + "/undo")) {
                return false;
            }
        } else if (!readable || (now.present() && !find(rec_, now.sha, &spare))) {
            // Not known from either side: never thrown away.
            std::string aside;
            for (int n = 1; aside.empty() || fs_.stat(aside).kind != Kind::missing; ++n) {
                if (n > 1000) return false;
                aside = dir + "/aside-" + num(i) + "-" + std::to_string(n);
            }
            if (readable ? !write_checked(aside, data, 0600) : !fs_.rename(path, aside)) {
                return false;
            }
            if (!fs_.sync_dir(dir) || !fs_.sync_dir(parent(path))) return false;
        }
        if (!want.present()) {
            if (fs_.stat(path).kind != Kind::missing && !fs_.unlink(path)) return false;
        } else {
            const std::string temporary = dir + "/put-" + num(i);
            if (!find(rec_, want.sha, &data) || !make_dirs(parent(path), 0771) ||
                !write_checked(temporary, data, want.mode) || !fs_.rename(temporary, path)) {
                return false;
            }
        }
        return sync_up(parent(path)) && look(i, &now) && now == want;
    }

    // Builds and commits a new transaction. Until `committed`, an error means the
    // profile is untouched.
    std::string prepare(bool clean, bool* committed) {
        Record n;
        n.id = req_.id;
        n.kind = req_.verb;
        n.state = "COMMIT";
        n.origin = clean ? "clean" : "blocked";
        std::vector<std::string> before(c_.files.size()), after(c_.files.size());
        for (const std::string& path : c_.files) {
            Item item;
            item.path = path;
            n.items.push_back(item);
        }
        std::string error = req_.verb == "undo" ? want_undo(&n, &after) : want_backup(&n, &after);
        if (!error.empty()) return error;

        uint64_t bytes = 0;
        for (size_t i = 0; i < n.items.size(); ++i) {
            if (!look(i, &n.items[i].before, &before[i])) return "cannot read " + target(i);
            bytes += before[i].size() + after[i].size();
        }
        if (fs_.free_bytes(c_.work) < 2 * bytes + c_.reserve) return "not enough free space";
        // A full backup of the whole profile, unless there is no profile to lose.
        if (clean && (n.items[0].before.present() || n.items[1].before.present())) {
            error = full_backup(&n);
            if (!error.empty()) return "no full backup of the current profile: " + error;
        }

        // With the journal lost, what shows that the profile is bad may be moved
        // below: a deliberately invalid journal keeps the game closed until COMMIT.
        if (!clean && fs_.stat(state_path()).kind == Kind::missing &&
            !write_atomic(state_path(), "the journal was lost")) {
            return "cannot write the journal";
        }
        const std::string dir = dir_of(n.id);
        if (fs_.stat(dir).kind != Kind::missing) {  // an interrupted try
            if (!set_aside(dir)) return "cannot set aside " + dir;
        }
        for (const char* name : {"/undo", "/new"}) {
            if (!make_dirs(dir + name, 0700)) return "cannot create " + dir;
        }
        // undo/ never holds half a file, and the xml comes after its .bak:
        // check_leftovers() relies on both.
        for (size_t i = n.items.size(); i-- > 0;) {
            if (n.items[i].before.present() &&
                !write_atomic(dir + "/undo/" + num(i), before[i])) {
                return "cannot copy " + n.items[i].path;
            }
        }
        for (size_t i = 0; i < n.items.size(); ++i) {
            if (n.items[i].after.present() &&
                !write_checked(dir + "/new/" + num(i), after[i], 0600)) {
                return "cannot copy " + n.items[i].path;
            }
        }
        if (!fs_.sync_dir(dir + "/undo") || !fs_.sync_dir(dir + "/new")) return "cannot flush " + dir;
        if (!sync_up(dir)) return "cannot flush " + dir;
        // All copies once more, and the profile unchanged.
        for (size_t i = 0; i < n.items.size(); ++i) {
            const std::pair<std::string, const Side*> copies[] = {{"/undo/", &n.items[i].before},
                                                                  {"/new/", &n.items[i].after}};
            for (const auto& copy : copies) {
                std::string data;
                if (copy.second->present() && (!fs_.read(dir + copy.first + num(i), &data) ||
                                               sha_of(data) != copy.second->sha)) {
                    return "a bad copy of " + n.items[i].path;
                }
            }
        }
        if (!all_match(n, false)) return "the profile changed meanwhile";
        if (!write_atomic(dir + "/PLAN", record_text(n))) return "cannot write the plan";
        if (!damaged_.empty()) {
            std::string copy;
            for (int k = 1; copy.empty() || fs_.stat(copy).kind != Kind::missing; ++k) {
                if (k > 1000) return "cannot keep the damaged journal";
                copy = state_path() + ".damaged-" + std::to_string(k);
            }
            if (!write_checked(copy, damaged_, 0600)) return "cannot keep the damaged journal";
        }
        *committed = true;  // even if save() reports an error, it may have happened
        rec_ = n;
        known_ = true;
        if (!save()) return "cannot write the journal; the next launch will sort it out";
        return roll();
    }

    std::string want_undo(Record* n, std::vector<std::string>* after) {
        if (!known_ || rec_.id != req_.target) return "only the last restore can be undone";
        if (rec_.origin != "clean") return "a replace cannot be undone";
        if (rec_.state != "DONE" && rec_.state != "RELEASED") return "that restore was rolled back";
        n->undo_of = rec_.id;
        n->source = rec_.full;
        n->source_sha = rec_.full_sha;
        for (size_t i = 0; i < n->items.size(); ++i) {
            n->items[i].after = rec_.items[i].before;
            if (n->items[i].after.present() && !find(rec_, n->items[i].after.sha, &(*after)[i])) {
                return "the saved copy of " + n->items[i].path + " is damaged";
            }
        }
        return "";
    }

    std::string want_backup(Record* n, std::vector<std::string>* after) {
        Backup b;
        std::string error = open_backup(req_.backup, req_.sha, &b);
        if (error.empty()) error = check_backup(req_.backup, b);
        if (!error.empty()) return error;
        n->source = req_.backup;
        n->source_sha = req_.sha;
        for (size_t i = 0; i < n->items.size(); ++i) {
            // Android itself prefers the .bak of PlayerPrefs and drops the other;
            // doing it here leaves one file and no choice.
            if (i == 1) continue;
            size_t e = i == 0 ? entry_of(b, c_.files[1]) : b.size();
            if (e == b.size()) e = entry_of(b, c_.files[i]);
            if (e == b.size()) continue;
            if (!read_blob(req_.backup, b, e, &(*after)[i])) {
                return "damaged backup: " + c_.files[i];
            }
            n->items[i].after.mode = b[e].mode & 0777u;
            n->items[i].after.sha = b[e].sha;
        }
        std::string prefs = (*after)[0];
        trim_end(&prefs);
        const std::string tail = "</map>";
        if (prefs.rfind("<?xml", 0) != 0 || prefs.size() < tail.size() ||
            prefs.compare(prefs.size() - tail.size(), tail.size(), tail) != 0) {
            return "the PlayerPrefs in the backup are missing or incomplete";
        }
        return "";
    }

    // Existing backups are only ever reused or left alone.
    std::string full_backup(Record* n) {
        for (int k = 1; k <= 1000; ++k) {
            std::string name = "before-restore-" + num(n->id);
            if (k > 1) name += "-" + std::to_string(k);
            const std::string folder = c_.backups + "/" + name;
            const Kind kind = fs_.stat(folder).kind;
            if (kind == Kind::error) return "cannot look at " + folder;
            if (kind == Kind::missing) {
                const std::string error = c_.make_backup(name);
                if (!error.empty()) return error;
                // Best effort: shared storage may not support this. The copies that
                // the rollback relies on are in the private folder.
                fs_.sync_dir(folder + "/data");
                fs_.sync_dir(folder);
                fs_.sync_dir(c_.backups);
            }
            Backup b;
            std::string sha;
            std::string error = open_backup(name, "", &b, &sha);
            if (error.empty()) error = check_backup(name, b);
            for (size_t i = 0; error.empty() && i < n->items.size(); ++i) {
                const size_t e = entry_of(b, n->items[i].path);
                if ((e == b.size() ? "-" : b[e].sha) != n->items[i].before.sha) {
                    error = "it differs in " + n->items[i].path;
                }
            }
            if (error.empty()) {
                n->full = name;
                n->full_sha = sha;
                return "";
            }
            if (kind == Kind::missing) return error;
        }
        return "too many backups";
    }

    Fs& fs_;
    const Config& c_;
    bool asked_ = false;
    Request req_;
    bool known_ = false;  // rec_ is the valid journal
    Record rec_;
    uint64_t floor_ = 0;
    std::string damaged_, why_;
};

inline Outcome launch(Fs& fs, const Config& config) { return Engine(fs, config).launch(); }

} // namespace restore_engine
