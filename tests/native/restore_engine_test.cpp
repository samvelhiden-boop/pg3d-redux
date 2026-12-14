// Crash tests for restore_engine.h. They run on a Windows PC, on made-up data in
// a simulated disk and (the process tests) in the folder given on the command line.
//
//   g++ -std=c++17 -O2 -Wall -Wextra -I opg3d/src/main/cpp
//       tests/native/restore_engine_test.cpp -o restore_engine_test.exe -static
//   restore_engine_test.exe <an empty scratch folder>

#include "process_kind.h"
#include "restore_engine.h"

#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#include <windows.h>

#include <filesystem>
#include <map>
#include <memory>
#include <random>
#include <set>

namespace re = restore_engine;
namespace pb = progress_backup_2313::detail;
using std::string;

// --- checks -------------------------------------------------------------------
static long g_checks = 0, g_failures = 0, g_shown = 0;
static string g_where;
static void check(bool ok, const char* text, int line) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    if (++g_shown <= 15) std::printf("    FAIL line %d: %s  [%s]\n", line, text, g_where.c_str());
}
#define CHECK(cond) check((cond), #cond, __LINE__)

// --- the simulated disk -------------------------------------------------------
// `live` is what programs see; `disk` is what survives a power loss for certain.
struct Node {
    bool dir = false;
    string data;       // seen by programs
    string disk;       // at the last flush
    bool flushed = true;
    unsigned mode = 0;
};
using NodeP = std::shared_ptr<Node>;
using Tree = std::map<string, NodeP>;

struct Crash {};
enum class Power { kill, worst, random };
enum class Fault { none, error_before, error_after, lie, corrupt, no_space };

static string parent_of(const string& p) { return p.substr(0, p.rfind('/')); }
static bool below(const string& path, const string& dir) { return path.rfind(dir + "/", 0) == 0; }

struct Sim : re::Fs {
    struct Op {
        char type;  // c create, u unlink, r rename
        string a, b;
        NodeP node;
        bool synced = false;
    };
    Tree live, disk;
    std::vector<Op> pending;
    long ticks = 0, crash_at = 0;            // points where the process may die
    long changes = 0, reads = 0;             // whole operations
    long fault_at = 0, read_fault_at = 0;    // which one misbehaves
    bool lasting = false;                    // ... and all after it
    Fault fault = Fault::none;
    bool locked_elsewhere = false;
    uint64_t space = 1ull << 40;

    void tick() {
        if (++ticks == crash_at) throw Crash();
    }
    Fault next_change() {
        ++changes;
        if (fault_at == 0 || fault == Fault::none) return Fault::none;
        return changes == fault_at || (lasting && changes > fault_at) ? fault : Fault::none;
    }
    bool read_fails() {
        ++reads;
        return read_fault_at != 0 && (reads == read_fault_at || (lasting && reads > read_fault_at));
    }
    void calm() {  // a new launch, nothing injected
        ticks = crash_at = changes = reads = fault_at = read_fault_at = 0;
        lasting = false;
        fault = Fault::none;
    }

    static bool has_dir(const Tree& t, const string& p) {
        const auto i = t.find(p);
        return i != t.end() && i->second->dir;
    }
    static bool apply(Tree& t, const Op& op) {
        if (op.type == 'u') {
            t.erase(op.a);
            return true;
        }
        const string& to = op.type == 'c' ? op.a : op.b;
        if (!has_dir(t, parent_of(to))) return false;
        if (op.type == 'r') {
            const auto from = t.find(op.a);
            if (from != t.end() && from->second == op.node) t.erase(from);
            if (op.node->dir) {
                std::vector<std::pair<string, NodeP>> moved;
                for (const auto& e : t) {
                    if (below(e.first, op.a)) moved.push_back(e);
                }
                for (const auto& e : moved) {
                    t.erase(e.first);
                    t[op.b + e.first.substr(op.a.size())] = e.second;
                }
            }
        }
        t[to] = op.node;
        return true;
    }
    void change(const Op& op) {
        apply(live, op);
        if (op.type == 'r' && op.node->dir) {  // the files inside move along, unflushed or not
            for (Op& o : pending) {
                if (below(o.a, op.a)) o.a = op.b + o.a.substr(op.a.size());
                if (below(o.b, op.a)) o.b = op.b + o.b.substr(op.a.size());
            }
        }
        pending.push_back(op);
    }
    void settle_pending() {
        for (bool again = true; again;) {
            again = false;
            for (size_t i = 0; i < pending.size(); ++i) {
                if (pending[i].synced && apply(disk, pending[i])) {
                    pending.erase(pending.begin() + static_cast<long>(i));
                    again = true;
                    break;
                }
            }
        }
    }
    void flush_all() {
        pending.clear();
        disk = live;
        for (auto& e : live) {
            e.second->disk = e.second->data;
            e.second->flushed = true;
        }
    }
    void power(Power how, std::mt19937& rng) {
        if (how == Power::kill) return;
        for (const Op& op : pending) {
            if (how == Power::random && rng() % 2 == 0) apply(disk, op);
        }
        pending.clear();
        live = disk;
        for (auto& e : live) {
            Node& n = *e.second;
            if (!n.flushed) {
                string content = n.disk;
                if (how == Power::random) {
                    switch (rng() % 4) {
                        case 0: content = n.data; break;
                        case 1: content = n.data.substr(0, n.data.size() / 2); break;
                        case 2: content = string(n.data.size(), '\0'); break;
                        default: break;
                    }
                }
                n.data = n.disk = content;
            }
            n.flushed = true;
        }
    }

    // --- re::Fs
    re::Stat stat(const string& p) override {
        re::Stat s;
        if (read_fails()) return s;
        const auto i = live.find(p);
        s.kind = i == live.end() ? re::Kind::missing : i->second->dir ? re::Kind::dir : re::Kind::file;
        if (i != live.end()) s.mode = i->second->mode;
        return s;
    }
    bool read(const string& p, string* data) override {
        data->clear();
        const auto i = live.find(p);
        if (read_fails() || i == live.end() || i->second->dir) return false;
        *data = i->second->data;
        return true;
    }
    bool list(const string& dir, std::vector<string>* names) override {
        names->clear();
        if (read_fails() || !has_dir(live, dir)) return false;
        for (const auto& e : live) {
            if (parent_of(e.first) == dir) names->push_back(e.first.substr(dir.size() + 1));
        }
        return true;
    }
    bool write(const string& p, const string& data, unsigned mode) override {
        const Fault f = next_change();
        if (f == Fault::error_before) return false;
        if (f == Fault::lie) return true;
        const auto i = live.find(p);
        if (i == live.end() ? !has_dir(live, parent_of(p)) : i->second->dir) return false;
        tick();
        NodeP n;
        if (i == live.end()) {
            n = std::make_shared<Node>();
            change({'c', p, "", n});
        } else {
            n = i->second;
        }
        n->data.clear();
        n->flushed = false;
        n->mode = mode;
        tick();
        n->data = data.substr(0, data.size() / 2);
        tick();
        if (f == Fault::no_space) return false;
        n->data = data;
        if (f == Fault::corrupt && !n->data.empty()) n->data[n->data.size() / 2] ^= 1;
        tick();
        n->disk = n->data;
        n->flushed = true;
        return f != Fault::error_after;
    }
    bool simple(const std::function<bool()>& act) {
        const Fault f = next_change();
        if (f == Fault::error_before || f == Fault::no_space) return false;
        if (f == Fault::lie) return true;
        tick();
        return act() && f != Fault::error_after;
    }
    bool rename(const string& a, const string& b) override {
        return simple([&] {
            const auto i = live.find(a);
            const auto j = live.find(b);
            if (i == live.end() || !has_dir(live, parent_of(b))) return false;
            if (j != live.end() && (j->second->dir || i->second->dir)) return false;
            change({'r', a, b, i->second});
            return true;
        });
    }
    bool unlink(const string& p) override {
        return simple([&] {
            if (live.count(p) == 0) return false;
            change({'u', p, "", nullptr});
            return true;
        });
    }
    bool mkdir(const string& p, unsigned mode) override {
        return simple([&] {
            if (live.count(p) != 0 || !has_dir(live, parent_of(p))) return false;
            NodeP n = std::make_shared<Node>();
            n->dir = true;
            n->mode = mode;
            change({'c', p, "", n});
            return true;
        });
    }
    bool sync_dir(const string& d) override {
        return simple([&] {
            if (!has_dir(live, d)) return false;
            for (Op& op : pending) {
                if (parent_of(op.a) == d || (op.type == 'r' && parent_of(op.b) == d)) op.synced = true;
            }
            settle_pending();
            return true;
        });
    }
    uint64_t free_bytes(const string&) override { return space; }
    bool lock(const string& p) override {
        if (locked_elsewhere) return false;
        if (live.count(p) == 0) change({'c', p, "", std::make_shared<Node>()});
        return true;
    }
};

// --- the world ----------------------------------------------------------------
static const std::vector<string> kFiles = {
    "shared_prefs/com.pixel.gun3d.v2.playerprefs.xml",
    "shared_prefs/com.pixel.gun3d.v2.playerprefs.xml.bak", "files/opg3d-backend/state.kv",
    "files/opg3d-backend/provisioning.kv"};
using Profile = std::map<string, string>;

static string content(const string& who, size_t i) {
    const string body = who + " " + std::to_string(i) + string(50, static_cast<char>('a' + i));
    return i < 2 ? "<?xml version='1.0'?><map>" + body + "</map>\n" : body + "\n";
}
static Profile make_profile(const string& who, unsigned mask) {
    Profile p;
    for (size_t i = 0; i < 4; ++i) {
        if (mask >> i & 1) p[kFiles[i]] = content(who, i);
    }
    return p;
}
// What a restore of that profile gives: the .bak, if any, becomes the PlayerPrefs.
static Profile canonical(Profile p) {
    if (p.count(kFiles[1]) != 0) {
        p[kFiles[0]] = p[kFiles[1]];
        p.erase(kFiles[1]);
    }
    return p;
}

static bool remove_all(re::Fs& fs, const string& p) {
    const re::Kind kind = fs.stat(p).kind;
    if (kind == re::Kind::missing) return true;
    if (kind == re::Kind::dir) {
        std::vector<string> names;
        if (!fs.list(p, &names)) return false;
        for (const string& n : names) {
            if (!remove_all(fs, p + "/" + n)) return false;
        }
    }
    return fs.unlink(p);
}

// Same layout and order as the mod's make_backup: <name>.new, then a rename.
static string make_backup(re::Fs& fs, const string& profile, const string& root, const string& name) {
    const string folder = root + "/" + name + ".new";
    if (!remove_all(fs, folder) || !fs.mkdir(folder, 0770) || !fs.mkdir(folder + "/data", 0770)) {
        return "cannot prepare";
    }
    std::vector<string> paths = kFiles;
    paths.push_back("files/other.bin");
    std::vector<pb::Entry> entries;
    pb::Result r;
    for (const string& path : paths) {
        const re::Stat s = fs.stat(profile + "/" + path);
        if (s.kind == re::Kind::missing) continue;
        pb::Entry e;
        e.section = "private";
        e.path = path;
        e.mode = s.mode;
        string data;
        if (!fs.read(profile + "/" + path, &data)) return "cannot read";
        e.size = data.size();
        e.sha = re::sha_of(data);
        r.bytes += e.size;
        if (!fs.write(folder + "/data/" + pb::blob_name(++r.files), data, 0660)) return "cannot copy";
        entries.push_back(e);
    }
    if (!pb::has_player_prefs(entries)) return "no PlayerPrefs";
    if (!fs.write(folder + "/MANIFEST.txt", pb::manifest_text(entries, r), 0660)) return "cannot write";
    return fs.rename(folder, root + "/" + name) ? "" : "cannot publish";
}

static re::Config make_config(re::Fs& fs, const string& base) {
    re::Config c;
    c.profile = base + "/p";
    c.work = c.profile + "/no_backup/redux-restore";
    c.backups = base + "/x/redux-backup";
    c.request = base + "/x/redux-restore.txt";
    c.status = base + "/x/redux-restore-status.txt";
    c.files = kFiles;
    const string profile = c.profile, root = c.backups;
    c.make_backup = [&fs, profile, root](const string& name) {
        return make_backup(fs, profile, root, name);
    };
    return c;
}

// Old profile: xml, .bak, state. Backup: xml, state, provisioning. So one restore
// replaces, deletes, replaces and creates.
constexpr unsigned kOld = 0b0111, kNew = 0b1101;

struct World {
    Sim fs;
    re::Config c;
    Profile old_, new_;
    string manifest_sha;
    std::map<string, string> backup_bytes;
    long starts = 0;

    void put(const string& p, const string& data, unsigned mode = 0600) {
        const string up = parent_of(p);
        if (p.empty()) return;
        std::function<void(const string&)> dirs = [&](const string& d) {
            if (d.empty() || fs.live.count(d) != 0) return;
            dirs(parent_of(d));
            fs.live[d] = std::make_shared<Node>();
            fs.live[d]->dir = true;
            fs.live[d]->mode = 0771;
        };
        dirs(up);
        NodeP n = std::make_shared<Node>();
        n->data = data;
        n->mode = mode;
        fs.live[p] = n;
    }
    void set_profile(const Profile& p) {
        for (size_t i = 0; i < kFiles.size(); ++i) {
            const string path = "/p/" + kFiles[i];
            fs.live.erase(path);
            const auto f = p.find(kFiles[i]);
            if (f != p.end()) put(path, f->second, i < 2 ? 0660 : 0600);
        }
        fs.flush_all();
    }
    World(const World&) = delete;
    World(unsigned old_mask = kOld, unsigned new_mask = kNew) {
        fs.live[""] = std::make_shared<Node>();
        fs.live[""]->dir = true;
        c = make_config(fs, "");
        put("/p/files/other.bin", "not part of a restore");
        put("/p/shared_prefs/ads.xml", "ads");
        put("/x/redux-backup/keep", "");
        fs.live.erase("/x/redux-backup/keep");
        const Profile saved = make_profile("new", new_mask);
        set_profile(saved);
        make_backup(fs, "/p", "/x/redux-backup", "good");
        new_ = canonical(saved);
        old_ = make_profile("old", old_mask);
        set_profile(old_);
        manifest_sha = re::sha_of(get("/x/redux-backup/good/MANIFEST.txt"));
        for (const auto& e : fs.live) {
            if (below(e.first, "/x/redux-backup/good")) backup_bytes[e.first] = e.second->data;
        }
        fs.calm();
    }
    string get(const string& p) const {
        const auto i = fs.live.find(p);
        return i == fs.live.end() ? "<missing>" : i->second->data;
    }
    void request(const string& text) {
        fs.live.erase(c.request);
        if (!text.empty()) put(c.request, text);
        // The person puts it there between launches; nothing else gets flushed by it.
        if (text.empty()) {
            fs.disk.erase(c.request);
        } else {
            fs.disk[c.request] = fs.live[c.request];
            fs.disk[c.request]->disk = text;
        }
    }
    void request_restore(int id = 1, const string& verb = "restore", const string& name = "good") {
        request(verb + " " + std::to_string(id) + " " + name + " " +
                re::sha_of(get("/x/redux-backup/" + name + "/MANIFEST.txt")) + "\n");
    }
    Profile profile() const {
        Profile p;
        for (const string& f : kFiles) {
            const auto i = fs.live.find("/p/" + f);
            if (i != fs.live.end()) p[f] = i->second->data;
        }
        return p;
    }
    bool is_old() const { return profile() == old_; }
    bool is_new() const { return profile() == new_; }
    // Runs a launch; false if the process died in it.
    bool launch(re::Outcome* o) {
        try {
            *o = re::launch(fs, c);
        } catch (const Crash&) {
            return false;
        }
        if (o->start) ++starts;
        return true;
    }
    re::Outcome calm_launch() {
        fs.calm();
        re::Outcome o;
        launch(&o);
        return o;
    }
    string state() const {
        re::Record r;
        const string t = get(c.work + "/STATE");
        return re::parse_record(t, kFiles, &r) ? r.state : t == "<missing>" ? "none" : "damaged";
    }
    // Which files of the original profile still exist anywhere.
    std::set<string> originals_seen() const {
        std::set<string> seen;
        for (const auto& want : old_) {
            for (const auto& e : fs.live) {
                if (!e.second->dir && e.second->data == want.second) seen.insert(want.first);
            }
        }
        return seen;
    }
    // Every byte of the original profile is somewhere, also after a power loss now.
    bool originals_safe() const {
        for (const auto& want : old_) {
            bool seen = false, durable = false;
            for (const auto& e : fs.live) {
                if (!e.second->dir && e.second->data == want.second) seen = true;
            }
            for (const auto& e : fs.disk) {
                if (!e.second->dir && e.second->disk == want.second) durable = true;
            }
            if (!seen || !durable) return false;
        }
        return true;
    }
    bool rest_untouched() const {
        for (const auto& b : backup_bytes) {
            if (fs.live.count(b.first) == 0 || get(b.first) != b.second) return false;
        }
        return get("/p/files/other.bin") == "not part of a restore" &&
               get("/p/shared_prefs/ads.xml") == "ads";
    }
    void safe(const re::Outcome* o = nullptr) {
        CHECK(originals_safe());
        CHECK(rest_untouched());
        if (o != nullptr && o->start) CHECK(is_old() || is_new());
    }
};

static std::mt19937 g_rng(12345);
static const char* name_of(Power p) {
    return p == Power::kill ? "kill" : p == Power::worst ? "power-worst" : "power-random";
}

// --- what must hold after any trouble: the request stays and is finished --------
static void finish_with_request(World& w) {
    re::Outcome o;
    for (int i = 0; i < 2; ++i) {
        o = w.calm_launch();
        CHECK(!o.start);
        w.safe(&o);
    }
    CHECK(o.text.rfind("OK: ", 0) == 0);
    CHECK(w.is_new());
    w.request("");
    o = w.calm_launch();
    CHECK(o.start);
    CHECK(w.is_new());
    w.safe(&o);
}

// ... or the request is removed at once: the game must start on a whole profile,
// and what the player does afterwards must never be taken back.
static void finish_without_request(World& w) {
    w.request("");
    re::Outcome o = w.calm_launch();
    CHECK(o.start);
    w.safe(&o);
    Profile played = w.profile();
    played[kFiles[0]] = "<?xml?><map>played on</map>";
    w.set_profile(played);
    o = w.calm_launch();
    w.fs.power(Power::worst, g_rng);
    o = w.calm_launch();
    CHECK(o.start);
    CHECK(w.profile() == played);
}

static void each_power(const std::function<void(Power, int)>& f) {
    f(Power::kill, 0);
    f(Power::worst, 0);
    for (int seed = 1; seed <= 4; ++seed) f(Power::random, seed);
}

// --- 1 ------------------------------------------------------------------------
static void test_success() {
    World w;
    const re::Outcome idle = w.calm_launch();
    CHECK(idle.start && w.fs.changes == 0 && w.fs.live.count(w.c.work) == 0);
    w.request_restore();
    const re::Outcome o = w.calm_launch();
    CHECK(!o.start);
    CHECK(o.text.rfind("OK: ", 0) == 0);
    CHECK(w.is_new());
    CHECK(w.state() == "DONE");
    CHECK(w.get("/p/no_backup/redux-restore/1/undo/0") == w.old_[kFiles[0]]);
    CHECK(w.get("/x/redux-backup/before-restore-1/MANIFEST.txt") != "<missing>");
    CHECK(w.get(w.c.status).rfind("OK: ", 0) == 0);
    w.safe();
    finish_without_request(w);
    // The file modes come from the backup.
    World m;
    m.request_restore();
    m.calm_launch();
    CHECK(m.fs.live["/p/" + kFiles[0]]->mode == 0660 && m.fs.live["/p/" + kFiles[2]]->mode == 0600);
    // A phone without a profile: nothing to lose, still restorable.
    World empty(0);
    empty.request_restore();
    CHECK(empty.calm_launch().text.rfind("OK: ", 0) == 0 && empty.is_new());
}

static long count_ticks() {
    World w;
    w.request_restore();
    w.calm_launch();
    return w.fs.ticks;
}

// --- 2 ------------------------------------------------------------------------
static void test_single_crash() {
    const long n = count_ticks();
    std::printf("    %ld interruption points in one restore\n", n);
    std::map<string, long> states;
    for (long at = 1; at <= n; ++at) {
        each_power([&](Power p, int seed) {
            for (bool keep : {true, false}) {
                g_where = "crash " + std::to_string(at) + " " + name_of(p) + (keep ? " keep" : " drop");
                g_rng.seed(static_cast<unsigned>(at * 31 + seed));
                World w;
                w.request_restore();
                w.fs.crash_at = at;
                re::Outcome o;
                CHECK(!w.launch(&o));
                w.fs.power(p, g_rng);
                ++states[w.state()];
                w.safe();
                if (keep) {
                    finish_with_request(w);
                } else {
                    finish_without_request(w);
                }
            }
        });
    }
    for (const auto& s : states) std::printf("    journal after the crash: %s x %ld\n", s.first.c_str(), s.second);
}

// --- 3 ------------------------------------------------------------------------
// The launch that continues is interrupted too, at each of its points.
static void test_double_crash_second() {
    // Over the journal of an earlier, finished restore.
    const auto second_restore = [](World& w) {
        w.request_restore();
        w.calm_launch();
        w.request("");
        w.calm_launch();
        w.set_profile(w.old_);
        w.request_restore(2);
        w.fs.calm();
    };
    World probe;
    second_restore(probe);
    probe.calm_launch();
    const long n = probe.fs.ticks;
    long runs = 0;
    const std::pair<Power, Power> pairs[] = {{Power::kill, Power::worst}, {Power::kill, Power::random}};
    for (long first = 1; first <= n; ++first) {
        for (const auto& pair : pairs) {
            for (bool keep : {true, false}) {
                for (long second = 1;; ++second) {
                    g_where = "second restore, crashes " + std::to_string(first) + "," + std::to_string(second) + (keep ? " keep" : " drop");
                    g_rng.seed(static_cast<unsigned>(first * 1009 + second));
                    World w;
                    second_restore(w);
                    w.fs.crash_at = first;
                    re::Outcome o;
                    w.launch(&o);
                    w.fs.power(pair.first, g_rng);
                    if (!keep) w.request("");
                    w.fs.calm();
                    w.fs.crash_at = second;
                    if (w.launch(&o)) {
                        w.safe(&o);
                        break;
                    }
                    ++runs;
                    w.fs.power(pair.second, g_rng);
                    w.safe();
                    if (keep) {
                        finish_with_request(w);
                    } else {
                        finish_without_request(w);
                    }
                }
            }
        }
    }
    std::printf("    %ld double interruptions\n", runs);
}

static void test_double_crash() {
    const long n = count_ticks();
    long runs = 0;
    const std::pair<Power, Power> pairs[] = {
        {Power::kill, Power::kill},   {Power::kill, Power::worst},  {Power::worst, Power::worst},
        {Power::worst, Power::kill},  {Power::kill, Power::random}, {Power::random, Power::random}};
    for (long first = 1; first <= n; ++first) {
        for (const auto& pair : pairs) {
            for (bool keep : {true, false}) {
                for (long second = 1;; ++second) {
                    g_where = "crashes " + std::to_string(first) + "," + std::to_string(second) + " " +
                              name_of(pair.first) + "," + name_of(pair.second) + (keep ? " keep" : " drop");
                    g_rng.seed(static_cast<unsigned>(first * 1009 + second));
                    World w;
                    w.request_restore();
                    w.fs.crash_at = first;
                    re::Outcome o;
                    w.launch(&o);
                    w.fs.power(pair.first, g_rng);
                    if (!keep) w.request("");
                    w.fs.calm();
                    w.fs.crash_at = second;
                    const bool survived = w.launch(&o);
                    if (survived) {
                        w.safe(&o);
                        break;
                    }
                    ++runs;
                    w.fs.power(pair.second, g_rng);
                    w.safe();
                    if (keep) {
                        finish_with_request(w);
                    } else {
                        finish_without_request(w);
                    }
                }
            }
        }
    }
    std::printf("    %ld double interruptions\n", runs);
}

// Many interruptions in a row, at random.
static void test_crash_storm() {
    for (unsigned seed = 1; seed <= 3000; ++seed) {
        g_where = "storm " + std::to_string(seed);
        std::mt19937 rng(seed);
        World w(rng() % 16, (rng() % 16) | 1u);
        w.request_restore();
        for (int i = 0; i < 12; ++i) {
            w.fs.calm();
            w.fs.crash_at = 1 + static_cast<long>(rng() % 200);
            re::Outcome o;
            w.launch(&o);
            w.fs.power(static_cast<Power>(rng() % 3), rng);
            w.safe(&o);
        }
        finish_with_request(w);
    }
}

// --- 4 ------------------------------------------------------------------------
// A world that died in the middle of replacing and cannot go forward any more.
static bool stuck_world(World& w, long crash_at) {
    w.request_restore();
    w.fs.crash_at = crash_at;
    re::Outcome o;
    if (w.launch(&o) || w.state() != "COMMIT") return false;
    for (auto& e : w.fs.live) {
        if (below(e.first, w.c.work + "/1/new") || below(e.first, "/x/redux-backup/good/data")) {
            e.second->data = "damaged";
        }
    }
    w.fs.flush_all();
    w.backup_bytes.clear();  // damaged on purpose
    return true;
}

static void test_rollback() {
    const long n = count_ticks();
    long partial = 0, crashes = 0;
    for (long at = 1; at <= n; ++at) {
        World w;
        if (!stuck_world(w, at)) continue;
        g_where = "rollback after " + std::to_string(at);
        const bool was_mixed = !w.is_old() && !w.is_new();
        const bool was_new = w.is_new();
        re::Outcome o = w.calm_launch();
        const long steps = w.fs.ticks;
        CHECK(!o.start);
        // Already all replaced: nothing is missing, so it goes forward.
        CHECK(was_new ? w.is_new() : w.is_old() || w.is_new());
        if (was_mixed) ++partial;
        w.safe();
        w.request("");
        CHECK(w.calm_launch().start);
        for (long k = 1; k <= steps; ++k) {
            each_power([&](Power p, int seed) {
                g_where = "rollback " + std::to_string(at) + " crash " + std::to_string(k) + " " + name_of(p);
                g_rng.seed(static_cast<unsigned>(at * 1009 + k * 7 + seed));
                World v;
                stuck_world(v, at);
                v.fs.calm();
                v.fs.crash_at = k;
                re::Outcome out;
                v.launch(&out);
                v.fs.power(p, g_rng);
                v.safe();
                ++crashes;
                CHECK(!v.calm_launch().start);  // the request is still there
                v.request("");
                out = v.calm_launch();
                CHECK(out.start);
                CHECK(v.is_old() || v.is_new());
                v.safe(&out);
            });
        }
    }
    std::printf("    %ld partly replaced profiles rolled back, %ld interrupted rollbacks\n", partial, crashes);
    CHECK(partial > 0);
}

static void test_undo() {
    World w;
    w.request_restore();
    w.calm_launch();
    w.request("");
    CHECK(w.calm_launch().start);
    Profile played = w.profile();
    played[kFiles[2]] = "coins=7\n";
    w.set_profile(played);
    w.request("undo 2 1");
    CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
    CHECK(w.is_old());  // byte for byte, the .bak included
    w.request("undo 3 2");
    CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
    CHECK(w.profile() == played);
    for (const char* bad : {"undo 4 1", "undo 4 2", "undo 3 3", "undo 4", "undo 4 x", "undo 4 9"}) {
        w.request(bad);
        g_where = bad;
        w.calm_launch();
        CHECK(w.profile() == played);
    }
    w.request("");
    CHECK(w.calm_launch().start);
    // The private copy is damaged: the full backup stands in.
    World d;
    d.request_restore();
    d.calm_launch();
    for (auto& e : d.fs.live) {
        if (below(e.first, d.c.work + "/1/undo")) e.second->data = "damaged";
    }
    d.request("undo 2 1");
    CHECK(d.calm_launch().text.rfind("OK: ", 0) == 0 && d.is_old());
    // Both damaged: refused, nothing changed.
    World b;
    b.request_restore();
    b.calm_launch();
    for (auto& e : b.fs.live) {
        if ((below(e.first, b.c.work + "/1/undo") || below(e.first, "/x/redux-backup/before-restore-1")) &&
            !e.second->dir) {
            e.second->data = "damaged";
        }
    }
    b.request("undo 2 1");
    CHECK(b.calm_launch().text.rfind("FAILED: ", 0) == 0 && b.is_new());
    // Every interruption of an undo ends in a whole profile.
    const auto until_undo = [](World& u) {
        u.request_restore();
        u.calm_launch();
        u.request("undo 2 1");
        u.fs.calm();
    };
    World probe;
    until_undo(probe);
    probe.calm_launch();
    const long n = probe.fs.ticks;
    for (long at = 1; at <= n; ++at) {
        each_power([&](Power p, int seed) {
            g_where = "undo crash " + std::to_string(at) + " " + name_of(p);
            g_rng.seed(static_cast<unsigned>(at * 31 + seed));
            World u;
            until_undo(u);
            u.fs.crash_at = at;
            re::Outcome o;
            CHECK(!u.launch(&o));
            u.fs.power(p, g_rng);
            u.safe();
            u.calm_launch();
            CHECK(u.is_old());
            u.request("");
            CHECK(u.calm_launch().start);
            CHECK(u.is_old());
        });
    }
}

// --- 5 ------------------------------------------------------------------------
static void test_bad_backup() {
    std::vector<string> paths;
    {
        World w;
        for (const auto& b : w.backup_bytes) paths.push_back(b.first);
    }
    const auto refused = [](World& w, const string& where) {
        g_where = where;
        const re::Outcome o = w.calm_launch();
        CHECK(!o.start);
        CHECK(o.text.rfind("FAILED: ", 0) == 0);
        CHECK(w.is_old());
        CHECK(w.state() == "none");
        w.request("");
        CHECK(w.calm_launch().start);
        CHECK(w.is_old());
    };
    for (const string& path : paths) {
        for (int how = 0; how < 4; ++how) {
            World w;
            w.request_restore();
            NodeP n = w.fs.live[path];
            if (n->dir && how != 3) continue;
            if (how == 0) n->data[n->data.size() / 2] ^= 1;
            if (how == 1) n->data.pop_back();
            if (how == 2) n->data.clear();
            if (how == 3) w.fs.live.erase(path);
            w.fs.flush_all();
            refused(w, "bad backup " + path + " " + std::to_string(how));
        }
    }
    World extra;
    extra.request_restore();
    extra.put("/x/redux-backup/good/data/000099", "extra");
    refused(extra, "extra file");
    World none;
    none.request("restore 1 nothere " + string(64, 'a'));
    refused(none, "no such backup");
    World cut(kOld, kNew);  // intact backup of PlayerPrefs that were cut off
    Profile half = make_profile("new", kNew);
    half[kFiles[0]].resize(40);
    cut.set_profile(half);
    make_backup(cut.fs, "/p", "/x/redux-backup", "cut");
    cut.set_profile(cut.old_);
    cut.request_restore(1, "restore", "cut");
    refused(cut, "cut PlayerPrefs");
}

// --- 6 ------------------------------------------------------------------------
static void damage(World& w, const string& path, int how) {
    const auto i = w.fs.live.find(path);
    if (i == w.fs.live.end()) return;
    if (how == 0 && !i->second->data.empty()) i->second->data[i->second->data.size() / 2] ^= 1;
    if (how == 1) i->second->data.resize(i->second->data.size() / 2);
    if (how == 2) w.fs.live.erase(i);
    w.fs.flush_all();
}

// After any interruption, any one or two of the engine's files go bad.
static void test_bad_temporary() {
    const long n = count_ticks();
    long runs = 0, blocked = 0;
    for (long at = 1; at <= n; ++at) {
        std::vector<string> files;
        {
            World w;
            w.request_restore();
            w.fs.crash_at = at;
            re::Outcome o;
            w.launch(&o);
            for (const auto& e : w.fs.live) {
                if (!e.second->dir && below(e.first, w.c.work + "/1")) files.push_back(e.first);
                if (!e.second->dir && below(e.first, "/x/redux-backup/before-restore-1")) files.push_back(e.first);
            }
        }
        for (size_t i = 0; i < files.size(); ++i) {
            for (size_t j = i; j < files.size(); ++j) {
                for (int how = 0; how < 3; ++how) {
                    g_where = "crash " + std::to_string(at) + " bad " + files[i] + " and " + files[j] + " " + std::to_string(how);
                    World w;
                    w.request_restore();
                    w.fs.crash_at = at;
                    re::Outcome o;
                    w.launch(&o);
                    damage(w, files[i], how);
                    if (j != i) damage(w, files[j], how);
                    ++runs;
                    const std::set<string> seen = w.originals_seen();
                    for (int k = 0; k < 2; ++k) {
                        o = w.calm_launch();
                        CHECK(!o.start);
                    }
                    w.request("");
                    o = w.calm_launch();
                    CHECK(w.rest_untouched());
                    CHECK(w.originals_seen() == seen);  // the last good copy is never destroyed
                    if (o.start) {
                        CHECK(w.is_old() || w.is_new());
                    } else {
                        ++blocked;
                    }
                    // One bad copy must never block: there is always another.
                    if (i == j && files[i].find("/PLAN") == string::npos) CHECK(o.start);
                }
            }
        }
    }
    std::printf("    %ld runs; the game stayed blocked in %ld\n", runs, blocked);
}

// --- 7 ------------------------------------------------------------------------
static void test_bad_journal() {
    const long n = count_ticks();
    long blocked = 0, rescued = 0;
    const auto unblock = [&](World& w) {
        // The way out: the full backup of the original profile.
        if (w.fs.live.count("/x/redux-backup/before-restore-1") == 0) return;
        for (const char* verb : {"restore", "undo"}) {
            const Profile was = w.profile();
            w.request(string(verb) == "undo" ? "undo 50 1" : "restore 50 good " + w.manifest_sha);
            CHECK(!w.calm_launch().start);
            CHECK(w.profile() == was);  // refused while blocked
        }
        w.request_restore(51, "replace", "before-restore-1");
        re::Outcome o = w.calm_launch();
        CHECK(o.text.rfind("OK: ", 0) == 0);
        w.request("");
        CHECK(w.calm_launch().start);
        CHECK(w.profile() == canonical(w.old_));
        ++rescued;
    };
    // At every interruption point: STATE (and PLAN) damaged, emptied, deleted.
    for (long at = 1; at <= n + 1; ++at) {
        for (const string& which : {string("STATE"), string("1/PLAN"), string("both")}) {
            for (int how = 0; how < 3; ++how) {
                g_where = "journal " + which + " " + std::to_string(how) + " after crash " + std::to_string(at);
                World w;
                w.request_restore();
                w.fs.crash_at = at;
                re::Outcome o;
                w.launch(&o);
                const bool had_state = w.fs.live.count(w.c.work + "/STATE") != 0;
                const Profile was = w.profile();
                if (which != "1/PLAN") damage(w, w.c.work + "/STATE", how);
                if (which != "STATE") damage(w, w.c.work + "/1/PLAN", how);
                w.request("");
                o = w.calm_launch();
                w.safe(&o);
                if (had_state && which != "1/PLAN" && how < 2) {
                    CHECK(!o.start);               // a damaged journal never starts the game
                    CHECK(w.profile() == was);     // and nothing is touched on a guess
                }
                if (!o.start) {
                    ++blocked;
                    unblock(w);
                }
            }
        }
    }
    // Every single byte of the journal.
    World proto;
    proto.request_restore();
    proto.calm_launch();
    const string good = proto.get(proto.c.work + "/STATE");
    CHECK(proto.state() == "DONE");
    proto.request("");
    for (size_t i = 0; i < good.size(); ++i) {
        g_where = "journal byte " + std::to_string(i);
        for (int how = 0; how < 3; ++how) {
            string bad = good;
            if (how == 0) bad[i] ^= 1;
            if (how == 1) bad.resize(i);
            if (how == 2) bad.insert(i, " ");
            re::Record r;
            CHECK(!re::parse_record(bad, kFiles, &r));
            if (i % 16 == 0) {
                proto.fs.live[proto.c.work + "/STATE"]->data = bad;
                CHECK(!proto.calm_launch().start);
                CHECK(proto.get(proto.c.work + "/STATE") == bad);  // kept as evidence
            }
        }
    }
    std::printf("    blocked safely %ld times; %ld times rescued with an explicit replace\n", blocked, rescued);
    CHECK(rescued > 0);
}

// The journal (and the plan) disappear in the middle, and the explicit replace
// that should end it is interrupted as well.
static void test_lost_journal() {
    const long n = count_ticks();
    long runs = 0, stayed = 0;
    for (long at = 1; at <= n; ++at) {
        for (bool plan_too : {false, true}) {
            for (int id : {1, 51}) {
                const auto lost = [&](World& w) {
                    w.request_restore();
                    w.fs.crash_at = at;
                    re::Outcome o;
                    w.launch(&o);
                    if (w.state() != "COMMIT" || w.is_old() || w.is_new()) return false;
                    w.fs.live.erase(w.c.work + "/STATE");
                    if (plan_too) w.fs.live.erase(w.c.work + "/1/PLAN");
                    w.fs.flush_all();
                    w.request_restore(id, "replace", "before-restore-1");
                    w.fs.calm();
                    return true;
                };
                World probe;
                if (!lost(probe)) continue;
                CHECK(probe.calm_launch().text.rfind("OK: ", 0) == 0);
                CHECK(probe.profile() == canonical(probe.old_));
                const long steps = probe.fs.ticks;
                for (long k = 1; k <= steps; ++k) {
                    each_power([&](Power p, int seed) {
                        g_where = "lost at " + std::to_string(at) + (plan_too ? " with plan" : "") + ", replace " +
                                  std::to_string(id) + " crash " + std::to_string(k) + " " + name_of(p);
                        g_rng.seed(static_cast<unsigned>(at * 1009 + k * 7 + seed));
                        World w;
                        lost(w);
                        w.fs.crash_at = k;
                        re::Outcome o;
                        CHECK(!w.launch(&o));
                        w.fs.power(p, g_rng);
                        ++runs;
                        w.request("");
                        for (int again = 0; again < 2; ++again) {
                            o = w.calm_launch();
                            w.safe();
                            if (o.start) CHECK(w.profile() == canonical(w.old_));
                        }
                        if (!o.start) ++stayed;
                        // A new replace always gets out of it.
                        w.request_restore(60, "replace", "before-restore-1");
                        if (!o.start) CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
                        w.request("");
                        CHECK(w.calm_launch().start);
                        CHECK(w.profile() == canonical(w.old_));
                    });
                }
            }
        }
    }
    std::printf("    %ld interruptions; the game stayed closed until a new replace in %ld\n", runs, stayed);
    CHECK(runs > 0);
}

// --- 8 ------------------------------------------------------------------------
static void test_no_space() {
    World w;
    w.request_restore();
    w.fs.space = w.c.reserve;
    const re::Outcome o = w.calm_launch();
    CHECK(o.text.find("not enough free space") != string::npos);
    CHECK(w.is_old() && w.state() == "none");
    w.fs.space = 1ull << 40;
    finish_with_request(w);
    // The disk fills up at the n-th change, whatever was promised before.
    for (bool lasting : {false, true}) {
        for (long at = 1;; ++at) {
            g_where = "no space from change " + std::to_string(at) + (lasting ? " on" : "");
            World v;
            v.request_restore();
            v.fs.fault = Fault::no_space;
            v.fs.fault_at = at;
            v.fs.lasting = lasting;
            re::Outcome out;
            v.launch(&out);
            const long total = v.fs.changes;
            CHECK(!out.start);
            v.safe();
            v.request("");
            out = v.calm_launch();  // space again, the request withdrawn
            CHECK(out.start);
            v.safe(&out);
            if (at > total) break;
        }
    }
}

// --- 9 ------------------------------------------------------------------------
static void test_io_errors() {
    long runs = 0;
    const Fault kinds[] = {Fault::error_before, Fault::error_after, Fault::lie, Fault::corrupt};
    for (const Fault kind : kinds) {
        for (bool lasting : {false, true}) {
            for (long at = 1;; ++at) {
                g_where = "fault " + std::to_string(static_cast<int>(kind)) + " at change " + std::to_string(at) + (lasting ? " on" : "");
                World w;
                w.request_restore();
                w.fs.fault = kind;
                w.fs.fault_at = at;
                w.fs.lasting = lasting;
                re::Outcome o;
                w.launch(&o);
                const long total = w.fs.changes;
                ++runs;
                CHECK(!o.start);
                w.safe();
                // Claimed success must be true.
                if (o.text.rfind("OK: ", 0) == 0) CHECK(w.is_new());
                if (o.text.rfind("ROLLED BACK", 0) == 0) CHECK(w.is_old());
                if (o.text.find("was not changed") != string::npos) CHECK(w.is_old());
                w.request("");
                o = w.calm_launch();
                CHECK(o.start);
                w.safe(&o);
                if (at > total) break;
            }
        }
    }
    for (bool lasting : {false, true}) {
        for (long at = 1;; ++at) {
            g_where = "read error " + std::to_string(at) + (lasting ? " on" : "");
            World w;
            w.request_restore();
            w.fs.read_fault_at = at;
            w.fs.lasting = lasting;
            re::Outcome o;
            w.launch(&o);
            const long total = w.fs.reads;
            ++runs;
            w.safe(&o);
            w.request("");
            o = w.calm_launch();
            w.safe(&o);
            CHECK(o.start);
            if (at > total) break;
        }
    }
    // Errors while recovering from a crash, at every pair of points.
    const long n = count_ticks();
    for (long crash = 1; crash <= n; ++crash) {
        for (int kind = 0; kind < 5; ++kind) {
            for (long at = 1;; ++at) {
                g_where = "crash " + std::to_string(crash) + " then fault " + std::to_string(kind) + " at " + std::to_string(at);
                World w;
                w.request_restore();
                w.fs.crash_at = crash;
                re::Outcome o;
                w.launch(&o);
                w.request("");
                w.fs.calm();
                if (kind < 4) {
                    w.fs.fault = kinds[kind];
                    w.fs.fault_at = at;
                } else {
                    w.fs.read_fault_at = at;
                }
                w.launch(&o);
                const long total = kind < 4 ? w.fs.changes : w.fs.reads;
                ++runs;
                w.safe(&o);
                const bool started = o.start;
                o = w.calm_launch();
                CHECK(o.start);
                w.safe(&o);
                (void)started;
                if (at > total) break;
            }
        }
    }
    std::printf("    %ld runs with errors\n", runs);
}

// --- 10 -----------------------------------------------------------------------
static void test_repeat() {
    World w;
    w.request_restore();
    for (int i = 0; i < 4; ++i) {  // Android restarts the process by itself
        CHECK(!w.calm_launch().start);
        CHECK(w.is_new());
    }
    w.request("");
    CHECK(w.calm_launch().start);
    Profile played = w.profile();
    played[kFiles[0]] = "<?xml?><map>played</map>";
    w.set_profile(played);
    w.request_restore(1);  // the same request again: not executed
    CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
    CHECK(w.profile() == played);
    w.request_restore(2);
    CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
    CHECK(w.is_new());
    w.request_restore(1);  // an older one: refused
    CHECK(w.calm_launch().text.rfind("REFUSED: ", 0) == 0);
    w.safe();
    for (const string& bad : {string(""), string("restore"), string("restore 3 good"), "restore 0 good " + w.manifest_sha,
                             "restore 3 ../good " + w.manifest_sha, "restore 3 .good " + w.manifest_sha,
                             "restore 3 a/b " + w.manifest_sha, string("restore 3 good ") + string(64, 'A'),
                             "restore 3 good " + w.manifest_sha + " x", "restore -3 good " + w.manifest_sha,
                             "restore 3 good " + w.manifest_sha + "\nrestore 4 good " + w.manifest_sha,
                             "delete 3 good " + w.manifest_sha, "replace 3 good " + w.manifest_sha, string(5000, 'x')}) {
        g_where = "request " + bad.substr(0, 40);
        World fresh;
        fresh.put(fresh.c.request, bad);
        fresh.fs.flush_all();
        CHECK(!fresh.calm_launch().start);
        CHECK(fresh.is_old() && fresh.state() == "none");
        w.put(w.c.request, bad);
        w.fs.flush_all();
        CHECK(!w.calm_launch().start);
        CHECK(w.is_new());
    }
}

// --- 11 -----------------------------------------------------------------------
static void test_locked() {
    World w;
    w.request_restore();
    w.fs.locked_elsewhere = true;
    const re::Outcome o = w.calm_launch();
    CHECK(!o.start);
    CHECK(w.is_old());
    CHECK(w.get(w.c.status) == "<missing>");
    w.fs.locked_elsewhere = false;
    w.request("");
    w.calm_launch();
    const long changes = w.fs.changes;
    w.fs.locked_elsewhere = true;
    CHECK(!w.calm_launch().start);  // not even the game, without knowing the state
    CHECK(w.fs.changes == 0);
    (void)changes;
}

// --- 12 -----------------------------------------------------------------------
static void test_bak() {
    long runs = 0;
    for (unsigned old_mask = 0; old_mask < 16; ++old_mask) {
        for (unsigned new_mask = 1; new_mask < 16; ++new_mask) {
            if ((new_mask & 3) == 0) continue;  // no PlayerPrefs: not a backup
            g_where = "masks " + std::to_string(old_mask) + " " + std::to_string(new_mask);
            World w(old_mask, new_mask);
            w.request_restore();
            CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
            CHECK(w.is_new());
            CHECK(w.fs.live.count("/p/" + kFiles[1]) == 0);  // no stale .bak can win over it
            w.request("undo 2 1");
            CHECK(w.calm_launch().text.rfind("OK: ", 0) == 0);
            CHECK(w.is_old());
            w.request("");
            CHECK(w.calm_launch().start);
            const long n = [&] {
                World p(old_mask, new_mask);
                p.request_restore();
                p.calm_launch();
                return p.fs.ticks;
            }();
            for (long at = 1; at <= n; ++at) {
                g_where = "masks " + std::to_string(old_mask) + " " + std::to_string(new_mask) + " crash " + std::to_string(at);
                World v(old_mask, new_mask);
                v.request_restore();
                v.fs.crash_at = at;
                re::Outcome o;
                v.launch(&o);
                v.fs.power(Power::worst, g_rng);
                finish_with_request(v);
                ++runs;
            }
        }
    }
    std::printf("    %ld interruptions over all combinations of present files\n", runs);
}

// Android loads PlayerPrefs between two launches, as an ad SDK may: step 1 deletes
// the xml, step 2 renames the .bak to it.
static bool android_loads(World& w, int steps) {
    const string xml = "/p/" + kFiles[0], bak = "/p/" + kFiles[1];
    if (w.fs.live.count(bak) == 0) return false;
    w.fs.live.erase(xml);
    if (steps == 2) {
        w.fs.live[xml] = w.fs.live[bak];
        w.fs.live.erase(bak);
    }
    w.fs.flush_all();
    return true;
}
// What the game would read from this profile.
static Profile seen_by_game(const Profile& p) { return canonical(p); }

// Journal side (xml, bak) against what is found, in the state DONE. 'A' and 'B' are
// contents, 'x' is a damaged one, '-' is no file.
static void test_bak_cases() {
    const struct {
        const char *journal, *found;
        bool start;
    } cases[] = {
        {"AA", "AA", true},   // identical
        {"AA", "A-", true},   // identical, either one gone
        {"AA", "-A", true},
        {"A-", "AA", true},   // an identical copy appeared
        {"A-", "-A", true},   // interrupted before the xml was written again
        {"AB", "AB", true},   // different, untouched
        {"AB", "-B", true},   // Android loads the .bak: interrupted ...
        {"AB", "B-", true},   // ... and finished
        {"AB", "BB", true},
        {"-B", "-B", true},   // no xml
        {"-B", "B-", true},
        {"A-", "A-", true},   // no .bak
        {"A-", "AB", false},  // a foreign .bak: Android would read it
        {"A-", "-B", false},
        {"A-", "B-", false},
        {"A-", "--", false},
        {"AB", "A-", false},  // the .bak is gone, the wrong one is left
        {"AB", "BA", false},
        {"AB", "AA", false},
        {"AB", "-A", false},
        {"AB", "--", false},
        {"-B", "--", false},
        {"-B", "AB", false},
        {"AA", "AB", false},
        {"AA", "xA", false},  // half written: Android would drop it, but nothing proves it
        {"AB", "xB", false},
        {"AB", "Ax", false},  // a damaged .bak
        {"AB", "x-", false},
        {"AB", "-x", false},
        {"A-", "Ax", false},
    };
    const auto text = [](char c) {
        return c == 'x' ? string("<?xml version='1.0'?><map>cut") : content(string("prefs ") + c, 0);
    };
    for (const auto& t : cases) {
        for (int other = 0; other < 2; ++other) {  // 1: another file changed as well
            g_where = string(t.journal) + " -> " + t.found + (other ? " +other" : "");
            World w;
            w.request_restore();
            w.calm_launch();
            re::Record r;
            CHECK(re::parse_record(w.get(w.c.work + "/STATE"), kFiles, &r));
            for (int i = 0; i < 2; ++i) {
                r.items[i].after = re::Side();
                if (t.journal[i] != '-') r.items[i].after = {0660, re::sha_of(text(t.journal[i]))};
                w.fs.live.erase("/p/" + kFiles[i]);
                if (t.found[i] != '-') w.put("/p/" + kFiles[i], text(t.found[i]), 0660);
            }
            if (other) w.fs.live["/p/" + kFiles[2]]->data += "x";
            w.fs.live[w.c.work + "/STATE"]->data = re::record_text(r);
            w.fs.flush_all();
            w.request("");
            const Profile before = w.profile();
            const bool start = w.calm_launch().start;
            CHECK(start == (t.start && !other));
            CHECK(w.profile() == before);  // nothing is chosen or repaired here
            if (start) CHECK(w.state() == "RELEASED");
            CHECK(w.calm_launch().start == start);  // the next launch says the same
        }
    }
    // A damaged .bak in the backup itself is never restored, nor skipped.
    for (const char* blob : {"000001", "000002"}) {
        g_where = string("backup blob ") + blob;
        World v(kOld, 0b1111);
        v.fs.live[string("/x/redux-backup/good/data/") + blob]->data += "x";
        v.backup_bytes.clear();
        v.request_restore();
        CHECK(v.calm_launch().text.rfind("FAILED: ", 0) == 0);
        CHECK(v.is_old());
    }
}

// --- the process --------------------------------------------------------------
static void test_process() {
    using process_kind::Kind;
    const string pkg = "com.pixel.gun3d";
    const struct {
        bool ok;
        string raw;
        Kind kind;
    } cases[] = {
        {true, pkg, Kind::main},
        {true, pkg + string(40, '\0'), Kind::main},
        {true, pkg + ":remote" + string(8, '\0'), Kind::helper},
        {true, pkg + ":", Kind::unknown},
        {true, pkg + "x", Kind::unknown},
        {true, pkg + ".evil", Kind::unknown},
        {true, "com.pixel.gun3", Kind::unknown},
        {true, "com.other.app", Kind::unknown},
        {true, "<pre-initialized>", Kind::unknown},
        {true, "zygote64", Kind::unknown},
        {true, " " + pkg, Kind::unknown},
        {true, "", Kind::unknown},
        {true, string(5, '\0'), Kind::unknown},
        {true, string(1, '\0') + pkg, Kind::unknown},
        {false, "", Kind::unknown},
        {false, pkg, Kind::unknown},  // read only in part
    };
    for (const auto& t : cases) {
        g_where = t.raw.substr(0, t.raw.find('\0'));
        const Kind kind = process_kind::classify(t.ok, t.raw, pkg);
        CHECK(kind == t.kind);
        for (int state = 0; state < 3; ++state) {  // no restore, a finished one, a blocked one
            World w;
            if (state != 0) {
                w.request_restore();
                w.calm_launch();
                w.request("");
            }
            if (state == 2) w.fs.live[w.c.work + "/STATE"]->data = "damaged";
            w.fs.calm();
            int asked = 0;
            const bool start = process_kind::may_start(kind, [&] {
                ++asked;
                return re::launch(w.fs, w.c).start;
            });
            CHECK(asked == (kind == Kind::unknown ? 0 : 1));  // nobody gets past the check
            CHECK(start == (kind != Kind::unknown && state != 2));
        }
    }
}

static void test_bak_loaded() {
    long runs = 0, held = 0;
    // A restore, and the undo of it, dying everywhere; then Android; then a launch.
    for (bool undo : {false, true}) {
        const auto begin = [undo](World& w) {
            w.request_restore();
            if (!undo) return;
            w.calm_launch();
            w.request("undo 2 1");
            w.fs.calm();
        };
        World probe;
        begin(probe);
        CHECK(probe.calm_launch().text.rfind("OK: ", 0) == 0);
        const long n = probe.fs.ticks;
        for (long at = 1; at <= n + 1; ++at) {  // n + 1: not interrupted at all
            for (int steps : {1, 2}) {
                for (bool keep : {true, false}) {
                    each_power([&](Power p, int seed) {
                        g_where = string(undo ? "undo" : "restore") + " crash " + std::to_string(at) + " steps " +
                                  std::to_string(steps) + (keep ? " keep " : " drop ") + name_of(p);
                        g_rng.seed(static_cast<unsigned>(at * 17 + seed));
                        World w;
                        begin(w);
                        w.fs.crash_at = at;
                        re::Outcome o;
                        w.launch(&o);
                        w.fs.power(p, g_rng);
                        if (!android_loads(w, steps)) return;
                        ++runs;
                        if (keep) {
                            o = w.calm_launch();
                            CHECK(!o.start);
                            CHECK(o.text.rfind("OK: ", 0) == 0);
                        }
                        w.request("");
                        android_loads(w, steps);
                        o = w.calm_launch();
                        CHECK(w.rest_untouched());
                        if (!o.start) {
                            ++held;
                            return;
                        }
                        const Profile now = seen_by_game(w.profile());
                        const bool is_old = now == seen_by_game(w.old_);
                        CHECK(is_old || now == w.new_);
                        if (keep) CHECK(is_old == undo);
                    });
                }
            }
        }
    }
    CHECK(runs > 0);
    CHECK(held == 0);
    // After a rollback.
    long rolled = 0;
    const long n = count_ticks();
    for (long at = 1; at <= n; ++at) {
        for (int steps : {1, 2}) {
            g_where = "rollback " + std::to_string(at);
            World w;
            if (!stuck_world(w, at)) continue;
            w.calm_launch();
            if (w.state() != "ROLLED_BACK" || !w.is_old()) continue;
            w.request("");
            CHECK(android_loads(w, steps));
            CHECK(w.calm_launch().start);
            CHECK(seen_by_game(w.profile()) == seen_by_game(w.old_));
            ++rolled;
        }
    }
    CHECK(rolled > 0);
    // Anything else is still a hold: other content, mode, or another changed file.
    for (int wrong = 0; wrong < 5; ++wrong) {
        g_where = "wrong " + std::to_string(wrong);
        World w;
        w.request_restore();
        w.calm_launch();
        w.request("undo 2 1");
        w.calm_launch();
        w.request("");
        if (wrong == 0) {  // the xml won instead of the .bak
            w.fs.live.erase("/p/" + kFiles[1]);
        } else {
            android_loads(w, wrong == 4 ? 1 : 2);
            if (wrong == 1) w.fs.live["/p/" + kFiles[0]]->data += "x";
            if (wrong == 2) w.fs.live["/p/" + kFiles[0]]->mode = 0600;
            if (wrong == 3) w.fs.live["/p/" + kFiles[2]]->data += "x";
            if (wrong == 4) w.fs.live.erase("/p/" + kFiles[1]);
        }
        CHECK(!w.calm_launch().start);
    }
    test_bak_cases();
    // The journal and the plan are lost as well: never a mixed profile.
    long lost = 0, started = 0;
    for (bool undo : {false, true}) {
        for (long at = 1; at <= 400; ++at) {
            for (int steps : {1, 2}) {
                for (bool plan_too : {false, true}) {
                    g_where = string(undo ? "undo" : "restore") + " lost at " + std::to_string(at);
                    World w;
                    w.request_restore();
                    if (undo) {
                        w.calm_launch();
                        w.request("undo 2 1");
                        w.fs.calm();
                    }
                    w.fs.crash_at = at;
                    re::Outcome o;
                    w.launch(&o);
                    if (w.state() != "COMMIT" || !android_loads(w, steps)) continue;
                    w.fs.live.erase(w.c.work + "/STATE");
                    if (plan_too) w.fs.live.erase(w.c.work + (undo ? "/2/PLAN" : "/1/PLAN"));
                    w.request("");
                    ++lost;
                    if (!w.calm_launch().start) continue;
                    ++started;
                    const Profile now = seen_by_game(w.profile());
                    CHECK(now == seen_by_game(w.old_) || now == w.new_);
                }
            }
        }
    }
    CHECK(lost > 0);
    std::printf("    %ld interruptions, %ld of them held; %ld rollbacks; journal lost: %ld, started whole: %ld\n",
                runs, held, rolled, lost, started);
}

// --- 14 -----------------------------------------------------------------------
static void test_unity_blocked() {
    // For each state of the journal: may the game start, with the profile as is?
    World base;
    base.request_restore();
    base.calm_launch();
    re::Record r;
    CHECK(re::parse_record(base.get(base.c.work + "/STATE"), kFiles, &r));
    const std::pair<const char*, bool> states[] = {{"COMMIT", true}, {"ROLLBACK", true}, {"DONE", true},
                                                   {"ROLLED_BACK", false}, {"RELEASED", true}, {"REVERTED", true}};
    for (const auto& s : states) {
        g_where = s.first;
        for (bool request : {true, false}) {
            for (bool writable : {true, false}) {
                World w;
                w.request_restore();
                w.calm_launch();
                if (!request) w.request("");
                re::Record x = r;
                x.state = s.first;
                w.fs.live[w.c.work + "/STATE"]->data = re::record_text(x);
                w.fs.calm();
                if (!writable) {
                    w.fs.fault = Fault::error_before;
                    w.fs.fault_at = 1;
                    w.fs.lasting = true;
                }
                re::Outcome o;
                w.launch(&o);
                if (request) CHECK(!o.start);
                if (!writable) CHECK(!o.start);
                if (!request && writable) CHECK(o.start == s.second);
                w.safe(&o);
            }
        }
    }
    // Unfinished and unable to finish: launch after launch, never Unity.
    const long n = count_ticks();
    long held = 0;
    for (long at = 1; at <= n; ++at) {
        World w;
        w.request_restore();
        w.fs.crash_at = at;
        re::Outcome o;
        w.launch(&o);
        if (w.state() != "COMMIT") continue;
        w.request("");
        g_where = "stuck at " + std::to_string(at);
        for (int k = 0; k < 3; ++k) {
            w.fs.calm();
            w.fs.fault = Fault::error_before;
            w.fs.fault_at = 1;
            w.fs.lasting = true;
            w.launch(&o);
            CHECK(!o.start);
            ++held;
        }
        CHECK(w.starts == 0);
        o = w.calm_launch();
        CHECK(o.start);
        CHECK(w.is_new());
    }
    // The profile changed behind the engine's back before the first start.
    World c;
    c.request_restore();
    c.calm_launch();
    c.fs.live["/p/" + kFiles[0]]->data += "x";
    c.request("");
    CHECK(!c.calm_launch().start);
    std::printf("    %ld launches with an unfinished restore, none reached Unity\n", held);
}

// --- 13: real processes, real files ---------------------------------------------
namespace sfs = std::filesystem;
struct DiskFs : re::Fs {
    long ticks = 0, die_at = 0;
    void tick() {
        if (++ticks == die_at) TerminateProcess(GetCurrentProcess(), 77);
    }
    re::Stat stat(const string& p) override {
        std::error_code e;
        const auto s = sfs::symlink_status(p, e);
        re::Stat out;
        out.mode = 0600;  // Windows has no such modes
        out.kind = s.type() == sfs::file_type::not_found   ? re::Kind::missing
                   : s.type() == sfs::file_type::regular   ? re::Kind::file
                   : s.type() == sfs::file_type::directory ? re::Kind::dir
                                                           : re::Kind::error;
        return out;
    }
    bool read(const string& p, string* data) override {
        data->clear();
        FILE* f = std::fopen(p.c_str(), "rb");
        if (f == nullptr) return false;
        char b[4096];
        size_t n;
        while ((n = std::fread(b, 1, sizeof(b), f)) > 0) data->append(b, n);
        const bool ok = std::ferror(f) == 0;
        std::fclose(f);
        return ok;
    }
    bool list(const string& d, std::vector<string>* names) override {
        names->clear();
        std::error_code e;
        for (const auto& x : sfs::directory_iterator(d, e)) names->push_back(x.path().filename().string());
        return !e;
    }
    bool write(const string& p, const string& data, unsigned) override {
        tick();
        const int fd = _open(p.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
        if (fd < 0) return false;
        tick();
        const unsigned half = static_cast<unsigned>(data.size() / 2), rest = static_cast<unsigned>(data.size()) - half;
        bool ok = _write(fd, data.data(), half) == static_cast<int>(half);
        tick();
        ok = _write(fd, data.data() + half, rest) == static_cast<int>(rest) && ok;
        ok = _commit(fd) == 0 && ok;
        tick();
        return _close(fd) == 0 && ok;
    }
    bool rename(const string& a, const string& b) override {
        tick();
        const bool ok = MoveFileExA(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        tick();
        return ok;
    }
    bool unlink(const string& p) override {
        tick();
        std::error_code e;
        return sfs::remove(p, e);
    }
    bool mkdir(const string& p, unsigned) override {
        tick();
        std::error_code e;
        return sfs::create_directory(p, e);
    }
    bool sync_dir(const string&) override {
        tick();
        return true;  // Windows cannot flush a folder; power loss is for the simulation
    }
    uint64_t free_bytes(const string&) override { return 1ull << 40; }
    bool lock(const string& p) override {
        return CreateFileA(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr) !=
               INVALID_HANDLE_VALUE;
    }
};

// Exit codes of a child: 0 = the game would start, 1 = held, 77 = killed.
static int child(const string& mode, const string& base, const string& arg) {
    DiskFs fs;
    const re::Config c = make_config(fs, base);
    if (mode == "lock") {
        fs.lock(c.work + "/LOCK");
        std::fclose(std::fopen((base + "/locked").c_str(), "wb"));
        Sleep(60000);
        return 0;
    }
    fs.die_at = std::atol(arg.c_str());
    const re::Outcome o = re::launch(fs, c);
    return o.start ? 0 : 1;
}

static string g_self;
static HANDLE spawn(const string& args) {
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    string line = "\"" + g_self + "\" " + args;
    if (!CreateProcessA(nullptr, &line[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static int wait_for(HANDLE h) {
    DWORD code = 99;
    WaitForSingleObject(h, 60000);
    GetExitCodeProcess(h, &code);
    CloseHandle(h);
    return static_cast<int>(code);
}

struct RealWorld {
    string base;
    Profile old_ = make_profile("old", kOld), new_ = canonical(make_profile("new", kNew));
    DiskFs fs;
    void set(const Profile& p) {
        for (const string& f : kFiles) {
            std::error_code e;
            sfs::remove(base + "/p/" + f, e);
            if (p.count(f) != 0) fs.write(base + "/p/" + f, p.at(f), 0600);
        }
    }
    explicit RealWorld(const string& b) : base(b) {
        std::error_code e;
        sfs::remove_all(base, e);
        sfs::create_directories(base + "/p/shared_prefs");
        sfs::create_directories(base + "/p/files/opg3d-backend");
        sfs::create_directories(base + "/x/redux-backup");
        set(make_profile("new", kNew));
        make_backup(fs, base + "/p", base + "/x/redux-backup", "good");
        set(old_);
        string m;
        fs.read(base + "/x/redux-backup/good/MANIFEST.txt", &m);
        fs.write(base + "/x/redux-restore.txt", "restore 1 good " + re::sha_of(m), 0600);
    }
    Profile profile() {
        Profile p;
        for (const string& f : kFiles) {
            string d;
            if (fs.read(base + "/p/" + f, &d)) p[f] = d;
        }
        return p;
    }
    int launch(long die_at = 0) { return wait_for(spawn("--child run " + base + " " + std::to_string(die_at))); }
    void drop_request() { sfs::remove(base + "/x/redux-restore.txt"); }
};

static string g_scratch;
static void test_processes() {
    const string base = g_scratch + "/w";
    long killed = 0;
    for (long at = 1;; ++at) {
        g_where = "real kill at " + std::to_string(at);
        RealWorld w(base);
        const int code = w.launch(at);
        if (code != 77) {
            CHECK(code == 1);
            break;
        }
        ++killed;
        if (at % 2 == 0) {
            const int next = w.launch(1 + at / 3);  // the next one dies too, or has nothing left
            CHECK(next == 77 || next == 1);
            CHECK(w.launch() == 1);
            CHECK(w.profile() == w.new_);
            w.drop_request();
            CHECK(w.launch() == 0);
            CHECK(w.profile() == w.new_);
        } else {
            w.drop_request();
            CHECK(w.launch() == 0);
            CHECK(w.profile() == w.new_ || w.profile() == w.old_);
        }
    }
    CHECK(killed > 50);
    // Killed from outside, at no particular place.
    std::mt19937 rng(7);
    long outside = 0;
    for (int i = 0; i < 60; ++i) {
        g_where = "outside kill " + std::to_string(i);
        RealWorld w(base);
        for (int k = 0; k < 3; ++k) {
            HANDLE h = spawn("--child run " + base + " 0");
            Sleep(5 + rng() % 60);
            if (TerminateProcess(h, 78)) ++outside;
            wait_for(h);
        }
        CHECK(w.launch() == 1);
        CHECK(w.profile() == w.new_);
        w.drop_request();
        CHECK(w.launch() == 0);
    }
    std::printf("    %ld processes killed at a chosen point, %ld from outside\n", killed, outside);
}

static void test_parallel_processes() {
    const string base = g_scratch + "/w";
    {
        RealWorld w(base);
        sfs::create_directories(base + "/p/no_backup/redux-restore");
        HANDLE h = spawn("--child lock " + base + " 0");
        for (int i = 0; i < 500 && !sfs::exists(base + "/locked"); ++i) Sleep(10);
        CHECK(sfs::exists(base + "/locked"));
        CHECK(w.launch() == 1);
        CHECK(w.profile() == w.old_);  // the second one did nothing
        w.drop_request();
        CHECK(w.launch() == 1);        // nor does the game start meanwhile
        TerminateProcess(h, 78);
        wait_for(h);
        CHECK(w.launch() == 0);        // the lock died with its process
    }
    for (int i = 0; i < 30; ++i) {
        g_where = "race " + std::to_string(i);
        RealWorld w(base);
        std::vector<HANDLE> all;
        for (int k = 0; k < 4; ++k) all.push_back(spawn("--child run " + base + " 0"));
        for (HANDLE h : all) CHECK(wait_for(h) == 1);
        CHECK(w.launch() == 1);
        CHECK(w.profile() == w.new_);
        w.drop_request();
        CHECK(w.launch() == 0);
    }
}

int main(int argc, char** argv) {
    if (argc == 5 && string(argv[1]) == "--child") return child(argv[2], argv[3], argv[4]);
    if (argc != 2 && argc != 3) {
        std::printf("usage: restore_engine_test <empty scratch folder> [the start of a test name]\n");
        return 2;
    }
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    g_self = self;
    g_scratch = argv[1];
    std::replace(g_scratch.begin(), g_scratch.end(), '\\', '/');
    if (g_scratch.find(' ') != string::npos || (sfs::exists(g_scratch) && !sfs::is_empty(g_scratch))) {
        std::printf("the scratch folder must be empty, without spaces in its name\n");
        return 2;
    }
    sfs::create_directories(g_scratch);
    const struct {
        const char* name;
        void (*run)();
    } tests[] = {
        {"1  successful restore", test_success},
        {"2  interruption after every operation", test_single_crash},
        {"3a continuation, interrupted again", test_double_crash},
        {"3c the same over an older journal", test_double_crash_second},
        {"3b twelve interruptions in a row", test_crash_storm},
        {"4a rollback of a partial replacement", test_rollback},
        {"4b undo", test_undo},
        {"5  damaged backup", test_bad_backup},
        {"6  damaged temporary files", test_bad_temporary},
        {"7  damaged journal", test_bad_journal},
        {"7b lost journal, interrupted replace", test_lost_journal},
        {"8  no free space", test_no_space},
        {"9  read and write errors", test_io_errors},
        {"10 repeated and malformed requests", test_repeat},
        {"11a lock held by another", test_locked},
        {"11b two real processes", test_parallel_processes},
        {"12 .bak", test_bak},
        {"12b .bak loaded by Android in between", test_bak_loaded},
        {"13 real processes killed", test_processes},
        {"15 the process", test_process},
        {"14 Unity blocked while unfinished", test_unity_blocked},
    };
    int passed = 0, failed = 0;
    for (const auto& t : tests) {
        if (argc == 3 && string(t.name).rfind(argv[2], 0) != 0) continue;
        const long checks = g_checks, failures = g_failures;
        g_shown = 0;
        g_where.clear();
        const ULONGLONG from = GetTickCount64();
        t.run();
        const bool ok = g_failures == failures;
        ++(ok ? passed : failed);
        std::printf("%s  %s: %ld checks, %ld failures, %.1f s\n", ok ? "PASS" : "FAIL", t.name, g_checks - checks,
                    g_failures - failures, static_cast<double>(GetTickCount64() - from) / 1000);
        std::fflush(stdout);
    }
    std::error_code e;
    sfs::remove_all(g_scratch + "/w", e);
    std::printf("%d tests passed, %d failed; %ld checks, %ld failures\n", passed, failed, g_checks, g_failures);
    return failed == 0 ? 0 : 1;
}
