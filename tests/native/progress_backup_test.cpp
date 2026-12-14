// Native tests for progress_backup_2313.h and progress_restore_2313.h, on synthetic data only: the package
// name and the base folder are compiled in, so the game's data is out of reach.
//
//   clang++ --target=aarch64-linux-android30 -std=c++17 -O1 -Wall -Wextra -fno-exceptions \
//     -DREDUX_BACKUP_TEST_PACKAGE='"redux.backup.test"' \
//     -DREDUX_BACKUP_TEST_BASE='"/data/local/tmp/redux-bt/base"' \
//     -I opg3d/src/main/cpp tests/native/progress_backup_test.cpp -static-libstdc++ -llog -ldl
//
//   progress_backup_test             the unit tests (run as the shell user, not root)
//   progress_backup_test seed        writes the synthetic app data under the base
//   progress_backup_test load <lib>  dlopens the library as the game would
// Run from /data/local/tmp/redux-bt.

#include "progress_backup_2313.h"
#include "progress_restore_2313.h"

#include <dlfcn.h>
#include <netdb.h>

namespace pb = progress_backup_2313::detail;
namespace re = restore_engine;
namespace sr = socket_redirect_2313::detail;

#ifndef REDUX_BACKUP_TEST_PACKAGE
#error "build with REDUX_BACKUP_TEST_PACKAGE: never against the game's own folders"
#endif

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::printf("  FAIL line %d: %s\n", __LINE__, #cond);       \
        }                                                               \
    } while (0)

static std::vector<pb::Section> S;
static std::string P, D, X, ROOT;  // private, device, external folders; redux-backup

static void put(const std::string& path, const std::string& text) {
    pb::make_dirs(path.substr(0, path.rfind('/')));
    if (!pb::write_text(path, text)) std::printf("  cannot write %s\n", path.c_str());
}
static std::string get(const std::string& path) {
    std::string text;
    return pb::read_text(path, &text) ? text : "<missing>";
}
static std::string prefs() { return P + "/shared_prefs/redux.v2.playerprefs.xml"; }

static void seed() {
    S = pb::game_sections();
    P = S[0].root;
    D = S[1].root;
    X = S[2].root;
    ROOT = X + "/redux-backup";
    std::system((std::string("chmod -R u+rwx ") + pb::kBase + " 2>/dev/null").c_str());
    pb::remove_tree(pb::kBase);
    put(prefs(), "<map><int name=\"level\" value=\"65\"/></map>");
    put(P + "/files/opg3d-backend/state.kv", "coins=10250\n");
    put(P + "/files/empty", "");
    put(P + "/files/odd name:100% \xD0\x96", "odd");
    put(P + "/files/Case", "upper");
    put(P + "/files/case", "lower");
    put(P + "/databases/a.db", "db");
    put(P + "/databases/a.db-wal", "wal");
    put(P + "/app_webview/w", "w");
    put(P + "/cache/tmp", "cache");
    put(P + "/files/big.bin", std::string(5 * 1024 * 1024 + 7, 'b'));
    pb::make_dirs(P + "/no_backup/hollow");
    symlink("/nowhere", (P + "/files/link").c_str());
    put(D + "/shared_prefs/d.xml", "d");
    put(X + "/Library", "0123456789abcdef");
    put(X + "/Cache/bundles/b", "bundle");
    sr::g_server_file_override = X + "/redux-server.txt";
    sr::g_redirect_allowed = false;
    pb::g_test_fault = nullptr;
    pb::g_max_total = pb::kMaxTotalBytes;
}

static bool in_manifest(const std::string& name, const std::string& path) {
    return get(ROOT + "/" + name + "/MANIFEST.txt").find(" " + pb::escape(path) + "\n") !=
           std::string::npos;
}

// The trigger is present and something is wrong: it must fail and publish nothing.
static void expect_failure(const char* what) {
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_failed);
    CHECK(!pb::exists(ROOT + "/manual"));
    CHECK(!pb::exists(ROOT + "/manual.new"));
    const std::string status = get(ROOT + "/STATUS.txt");
    CHECK(status.rfind("FAILED manual: ", 0) == 0);
    CHECK(!sr::g_redirect_allowed);
    std::printf("  %s -> %s", what, status.c_str());
}

static void test_sha() {
    pb::Sha256 empty;
    CHECK(empty.hex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    pb::Sha256 abc;
    abc.update("abc", 3);
    CHECK(abc.hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    pb::Sha256 million;
    for (int i = 0; i < 1000; ++i) million.update(std::string(1000, 'a').data(), 1000);
    CHECK(million.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void test_backup_only() {
    seed();
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
    CHECK(!sr::g_redirect_allowed);
    CHECK(get(ROOT + "/STATUS.txt").rfind("ok manual: ", 0) == 0);
    CHECK(pb::verify_backup(ROOT + "/manual").ok());
    for (const char* path : {"files/empty", "files/big.bin", "files/Case", "files/case",
                             "app_webview/w", "databases/a.db-wal", "Library",
                             "no_backup/hollow", "files/odd name:100% \xD0\x96"}) {
        CHECK(in_manifest("manual", path));
    }
    CHECK(!in_manifest("manual", "cache/tmp"));
    CHECK(get(ROOT + "/manual/MANIFEST.txt").find("x private 0000 0 - cache\n") != std::string::npos);
    CHECK(get(ROOT + "/manual/MANIFEST.txt").find("x external 0000 0 - Cache\n") != std::string::npos);
    // It also wins over a server file, and a good backup is never overwritten.
    put(X + "/redux-server.txt", "127.0.0.1:47318");
    put(prefs(), "<map>newer</map>");
    const std::string before = get(ROOT + "/manual/MANIFEST.txt");
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
    CHECK(get(ROOT + "/manual/MANIFEST.txt") == before);
    CHECK(!pb::exists(ROOT + "/before-redirect"));
    CHECK(!sr::g_redirect_allowed);
}

static void test_failures() {
    seed();
    put(P + "/files/locked/x", "x");
    chmod((P + "/files/locked").c_str(), 0);
    expect_failure("unreadable folder");
    seed();
    chmod((P + "/files/empty").c_str(), 0);
    expect_failure("unreadable file");
    seed();
    pb::remove_tree(D);
    expect_failure("missing folder");
    seed();
    pb::remove_tree(P + "/shared_prefs");
    expect_failure("no PlayerPrefs");
    seed();
    put(prefs(), "");
    expect_failure("empty PlayerPrefs");
    seed();
    pb::g_max_total = 1024;
    expect_failure("too large");
    seed();
    pb::g_test_fault = [](const std::string& staging) {
        const std::string blob = staging + "/data/000001";
        std::string text = get(blob);
        text[0] ^= 1;
        pb::write_text(blob, text);
    };
    expect_failure("copy corrupted (hash mismatch)");
    seed();
    pb::g_test_fault = [](const std::string& staging) { truncate((staging + "/data/000003").c_str(), 0); unlink((staging + "/data/000002").c_str()); };
    expect_failure("copy incomplete");
    seed();
    pb::g_test_fault = [](const std::string&) { put(prefs(), get(prefs()) + " "); };
    expect_failure("original changes meanwhile");
    seed();
    pb::g_test_fault = [](const std::string& staging) { static int n = 0; put(P + "/files/new" + std::to_string(++n), staging); };
    expect_failure("file appears meanwhile");
    seed();
    pb::make_dirs(ROOT);
    chmod(ROOT.c_str(), 0500);
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_failed);  // backup folder not writable
    chmod(ROOT.c_str(), 0700);
    // A one-off change is retried and then succeeds.
    seed();
    pb::g_test_fault = [](const std::string&) { put(prefs(), "<map>late</map>"); };
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
}

static void test_interrupted() {
    seed();
    put(ROOT + "/manual.new/data/000001", "half");  // killed while copying
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
    CHECK(!pb::exists(ROOT + "/manual.new"));
    // Damaged finished backups are rejected, kept aside and replaced.
    const std::string manual = ROOT + "/manual";
    const std::string good = get(manual + "/MANIFEST.txt");
    put(manual + "/data/000001", "tampered");
    CHECK(!pb::verify_backup(manual).ok());
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
    CHECK(pb::exists(manual + ".damaged-1"));
    for (const std::string& bad : {std::string(), good.substr(0, good.size() / 2), good + "x",
                                   std::string("redux-backup 2\nend 0 0 x\n")}) {
        put(manual + "/MANIFEST.txt", bad);
        CHECK(!pb::verify_backup(manual).ok());
    }
    put(manual + "/MANIFEST.txt", good);
    CHECK(pb::verify_backup(manual).ok());
    put(manual + "/data/extra", "x");
    CHECK(!pb::verify_backup(manual).ok());
    unlink((manual + "/data/extra").c_str());
    unlink((manual + "/data/000002").c_str());
    CHECK(!pb::verify_backup(manual).ok());
}

static void test_normal_and_redirect() {
    seed();
    CHECK(pb::decide(S, X) == pb::Next::start);  // neither file: nothing happens
    CHECK(!pb::exists(ROOT));
    CHECK(!sr::g_redirect_allowed);
    put(X + "/redux-server.txt", "127.0.0.1:47318");
    CHECK(sr::configured_server().empty());      // added while running: no redirect
    for (const char* wrong : {"nonsense", "", "example.com:80", "192.168.1.5:47318"}) {
        put(X + "/redux-server.txt", wrong);
        CHECK(pb::decide(S, X) == pb::Next::exit_failed);
        CHECK(get(ROOT + "/STATUS.txt").rfind("FAILED redirect: ", 0) == 0);
        CHECK(!sr::g_redirect_allowed && sr::configured_server().empty());
    }

    put(X + "/redux-server.txt", "127.0.0.1:47318");
    put(P + "/files/session", "one");
    CHECK(pb::decide(S, X) == pb::Next::start);
    CHECK(sr::configured_server() == "127.0.0.1:47318");
    unlink((X + "/redux-server.txt").c_str());   // removed while running: still redirected
    CHECK(sr::configured_server() == "127.0.0.1:47318");
    put(X + "/redux-server.txt", "127.0.0.1:47318");
    CHECK(pb::verify_backup(ROOT + "/before-redirect").ok());
    CHECK(in_manifest("last-launch", "files/session"));
    unlink((P + "/files/session").c_str());
    CHECK(pb::decide(S, X) == pb::Next::start);
    CHECK(!in_manifest("last-launch", "files/session"));     // no stale files
    CHECK(in_manifest("before-redirect", "files/session"));  // never overwritten
    CHECK(!pb::exists(ROOT + "/last-launch.old") && !pb::exists(ROOT + "/last-launch.new"));

    const std::string last = get(ROOT + "/last-launch/MANIFEST.txt");
    chmod((P + "/files/empty").c_str(), 0);
    CHECK(pb::decide(S, X) == pb::Next::exit_failed);        // failed: no redirect
    CHECK(sr::configured_server().empty());
    CHECK(get(ROOT + "/last-launch/MANIFEST.txt") == last);  // the previous one survives
    CHECK(pb::verify_backup(ROOT + "/last-launch").ok());
    // Interrupted between the two renames: the old one comes back.
    chmod((P + "/files/empty").c_str(), 0600);
    rename((ROOT + "/last-launch").c_str(), (ROOT + "/last-launch.old").c_str());
    chmod(prefs().c_str(), 0);
    CHECK(pb::decide(S, X) == pb::Next::exit_failed);
    CHECK(get(ROOT + "/last-launch/MANIFEST.txt") == last);
}

// The restore engine on the phone's own file system. What happens when it is
// interrupted is tested on the PC: restore_engine_test.cpp.
static void test_restore() {
    seed();
    const re::Config c = progress_restore_2313::detail::config();
    const auto launch = [&c] {  // each with its own lock, released as if it ended
        progress_restore_2313::detail::PosixFs fs;
        const re::Outcome o = re::launch(fs, c);
        std::printf("  %s\n", o.text.c_str());
        for (int fd = 3; fd < 64; ++fd) {
            char link[64], path[512] = {0};
            std::snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
            if (readlink(link, path, sizeof(path) - 1) > 0 && std::strstr(path, "/LOCK")) close(fd);
        }
        return o;
    };
    CHECK(launch().start);  // nothing to do: nothing is made
    CHECK(!pb::exists(c.work));
    const std::string prefs_path = c.profile + "/" + c.files[0];
    const std::string state = c.profile + "/" + c.files[2];
    const std::string first = "<?xml version='1.0'?><map>first</map>";
    put(prefs_path, first);
    chmod(prefs_path.c_str(), 0660);
    put(X + "/redux-backup.txt", "");
    CHECK(pb::decide(S, X) == pb::Next::exit_ok);
    const std::string sha = re::sha_of(get(ROOT + "/manual/MANIFEST.txt"));
    put(prefs_path, "newer");
    put(prefs_path + ".bak", "newer bak");
    put(state, "coins=1\n");
    put(c.request, "restore 1 manual " + sha + "\n");
    CHECK(launch().text.rfind("OK: ", 0) == 0);
    CHECK(get(prefs_path) == first);
    CHECK(!pb::exists(prefs_path + ".bak"));
    CHECK(get(state) == "coins=10250\n");
    CHECK(pb::verify_backup(ROOT + "/before-restore-1").ok());
    CHECK(!launch().start);  // the request is still there
    put(c.request, "undo 2 1");
    CHECK(launch().text.rfind("OK: ", 0) == 0);
    CHECK(get(prefs_path) == "newer" && get(prefs_path + ".bak") == "newer bak");
    CHECK(get(state) == "coins=1\n");
    unlink(c.request.c_str());
    CHECK(launch().start);
    // The journal's folder is not part of the backups.
    CHECK(!in_manifest("before-restore-1", "no_backup/redux-restore/LOCK"));
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "seed") == 0) {
        seed();
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "load") == 0) {
        void* lib = dlopen(argv[2], RTLD_NOW);
        std::printf("STILL RUNNING after dlopen: %s\n", lib != nullptr ? "loaded" : dlerror());
        std::fflush(stdout);
        // As loadLibrary does; then the network lock must be on (see also the log).
        using OnLoad = int (*)(void*, void*);
        const auto on_load =
            lib != nullptr ? reinterpret_cast<OnLoad>(dlsym(lib, "JNI_OnLoad")) : nullptr;
        if (on_load != nullptr) {
            on_load(nullptr, nullptr);
            addrinfo* r = nullptr;
            const int official = getaddrinfo("x.lightmap.com", "80", nullptr, &r);
            const int other = getaddrinfo("192.0.2.1", "80", nullptr, &r);
            std::printf("after JNI_OnLoad: official %s, others %s\n",
                        official == EAI_NONAME ? "blocked" : "NOT BLOCKED",
                        other == EAI_NONAME ? "blocked" : "open");
            std::fflush(stdout);
        }
        usleep(500 * 1000);
        _exit(42);
    }
    if (getuid() == 0) {
        std::printf("run as shell, not root\n");
        return 2;
    }
    const struct { const char* name; void (*run)(); } tests[] = {
        {"sha-256", test_sha},           {"backup-only mode", test_backup_only},
        {"failures", test_failures},     {"interrupted and damaged", test_interrupted},
        {"normal and redirect", test_normal_and_redirect}, {"restore", test_restore}};
    for (const auto& test : tests) {
        std::printf("%s\n", test.name);
        test.run();
    }
    seed();
    pb::remove_tree(pb::kBase);
    std::printf("%s: %d checks, %d failures\n", g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
