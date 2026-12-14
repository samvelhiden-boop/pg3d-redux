// Native tests for the Redux in-library backend: account store, auth route and
// HTTP layer (Redux v11.5, player profile restoration).
//
// Built with the NDK for arm64 and run ON THE PHONE (tests/native/run.sh), so
// the store runs on the same Android file system, libc and socket stack as the
// game. The store resolves its folder from the process name; a shell binary
// has no app folder, so it uses the development fallback
// /data/local/tmp/opg3d-backend (run.sh moves any existing copy aside first and
// puts it back afterwards).
//
// Usage: backend_emu_test <phase>
//   create   - fresh state: creation, id shape, validation, isolation, auth
//   restart  - a second process over the state "create" left: persistence
//   corrupt  - load a damaged state file without losing the valid entries
//   http     - real sockets on 127.0.0.1: valid and malformed requests
//   threads  - concurrent store and auth access
// Each phase prints "PASS <name>" / "FAIL <name>: <why>" per check and exits
// non-zero when any check failed.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "backend_emu_http.h"
#include "backend_emu_routes.h"
#include "backend_emu_store.h"

namespace {

int g_failed = 0;
int g_passed = 0;

void check(bool ok, const char* name, const std::string& detail = "") {
    if (ok) {
        ++g_passed;
        std::printf("PASS %s\n", name);
    } else {
        ++g_failed;
        std::printf("FAIL %s: %s\n", name, detail.c_str());
    }
}

const char* kDir = "/data/local/tmp/opg3d-backend";
const char* kFile = "/data/local/tmp/opg3d-backend/state.kv";

std::string read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool exists(const char* path) {
    struct stat info {};
    return stat(path, &info) == 0;
}

// Value of a "key":"value" or "key":number member in a flat JSON answer.
std::string json_member(const std::string& body, const char* key) {
    const std::string marker = std::string("\"") + key + "\":";
    const size_t at = body.find(marker);
    if (at == std::string::npos) return "<missing>";
    size_t start = at + marker.size();
    if (start < body.size() && body[start] == '"') {
        const size_t end = body.find('"', start + 1u);
        return body.substr(start + 1u, end - start - 1u);
    }
    size_t end = start;
    while (end < body.size() && body[end] != ',' && body[end] != '}') ++end;
    return body.substr(start, end - start);
}

backend_emu_http::Response call(const std::string& target,
                                const std::string& peer,
                                const std::string& body = "",
                                const std::string& content_type = "") {
    backend_emu_http::Request request;
    request.method = body.empty() ? "GET" : "POST";
    request.target = target;
    const size_t question = target.find('?');
    request.path = question == std::string::npos ? target : target.substr(0, question);
    request.query = question == std::string::npos ? "" : target.substr(question + 1);
    request.body = body;
    request.content_type = content_type;
    request.peer = peer;
    backend_emu_http::Response response;
    backend_emu_http::detail::dispatch(request, &response);
    return response;
}

bool minted_shape(const std::string& id) {
    if (id.size() != 10u || id[0] != '3' || id[1] != '5') return false;
    for (char c : id) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

// ------------------------------------------------------------------- create

void phase_create() {
    check(!exists(kFile), "create.starts_without_state", "state.kv already exists");

    const std::string id = backend_emu_store::player_id();
    check(minted_shape(id), "create.new_id_has_native_shape", id);
    check(backend_emu_store::player_id_source() == "minted",
          "create.new_id_source_is_minted", backend_emu_store::player_id_source());
    check(exists(kFile), "create.state_file_written");
    check(read_file(kFile).find("id_player\t" + id) != std::string::npos,
          "create.state_file_holds_id", read_file(kFile));
    check(std::string(backend_emu_store::player_id()) == id,
          "create.id_is_stable_within_process");

    const std::string nick = backend_emu_store::nickname();
    check(nick == "Player" + id.substr(6), "create.default_nickname_derived", nick);
    check(backend_emu_store::get("nick_auto") == "1", "create.default_nickname_marked_auto");

    // First authentication of a fresh install (no id presented, from the device).
    auto first = call("/@secure.pixelgun3dserver.com/auth_v2/", "127.0.0.1");
    check(first.status == 200, "create.auth_fresh_status_200",
          std::to_string(first.status));
    check(json_member(first.body, "id_player") == id, "create.auth_fresh_returns_stored_id",
          first.body);
    check(json_member(first.body, "is_new") == "1", "create.auth_fresh_is_new", first.body);
    check(json_member(first.body, "nick") == nick, "create.auth_fresh_returns_nick", first.body);
    auto second = call("/@secure.pixelgun3dserver.com/auth_v2/", "127.0.0.1");
    check(json_member(second.body, "is_new") == "0", "create.auth_again_not_new", second.body);
    check(json_member(second.body, "id_player") == id, "create.auth_again_same_id");
    check(json_member(first.body, "session") == json_member(second.body, "session"),
          "create.session_token_stable_within_process");

    // Invalid ids are never adopted, whatever their spelling.
    const char* invalid[] = {"1", "", "abc", "0123456", "1234", "12345678901234567890",
                             "35 0000000", "35000000a0", "-3500000000", "\"; DROP"};
    bool all_rejected = true;
    for (const char* bad : invalid) {
        if (backend_emu_store::adopt_player_id(bad) !=
            backend_emu_store::Adoption::kRejected) {
            all_rejected = false;
            std::printf("  adopted invalid '%s'\n", bad);
        }
    }
    check(all_rejected, "create.invalid_ids_rejected");
    check(std::string(backend_emu_store::player_id()) == id, "create.invalid_ids_change_nothing");
    auto junk = call("/@x/auth_v2/?id_player=%22%3Cscript%3E&uid=1", "127.0.0.1");
    check(junk.status == 200 && json_member(junk.body, "id_player") == id,
          "create.auth_with_junk_id_answers_stored_id", junk.body);

    // While the game has not taken the store as authority (identity hooks off),
    // the game's own id is adopted: the documented pre-v11.5 behaviour.
    const std::string game_id = "3511112222";
    check(backend_emu_store::adopt_player_id(game_id) == backend_emu_store::Adoption::kAdopted,
          "create.game_id_adopted_before_authority");
    check(std::string(backend_emu_store::player_id()) == game_id, "create.adopted_id_active");
    check(backend_emu_store::get("id_player_previous") == id, "create.previous_id_kept");
    check(backend_emu_store::nickname() == "Player2222",
          "create.auto_nickname_follows_adopted_id", backend_emu_store::nickname());
    check(backend_emu_store::adopt_player_id(game_id) == backend_emu_store::Adoption::kUnchanged,
          "create.same_id_unchanged");

    // A nickname the player chose survives later adoption.
    backend_emu_store::set("nick", "Sherrys Home");
    backend_emu_store::set("nick_auto", "0");

    // With authority on (identity_2313 armed), a foreign local id is refused.
    backend_emu_store::set_authoritative(true);
    check(backend_emu_store::adopt_player_id("3599998888") ==
              backend_emu_store::Adoption::kRejected,
          "create.foreign_local_id_refused_under_authority");
    check(std::string(backend_emu_store::player_id()) == game_id,
          "create.foreign_local_id_changes_nothing");
    auto foreign = call("/@x/auth_v2/?id_player=3599998888", "127.0.0.1");
    check(json_member(foreign.body, "id_player") == game_id,
          "create.foreign_local_auth_answers_stored_id", foreign.body);
    check(backend_emu_store::get("id_player_presented") != "3599998888",
          "create.foreign_id_not_recorded_as_presented");
    check(backend_emu_store::adopt_player_id(game_id) == backend_emu_store::Adoption::kUnchanged,
          "create.own_id_still_accepted_under_authority");

    // Isolation: a LAN client is a different player.
    const int64_t logins_before = backend_emu_store::get_int("logins", 0);
    auto lan = call("/@x/auth_v2/?id_player=3577776666", "192.168.10.50");
    check(lan.status == 200, "create.lan_auth_status_200", std::to_string(lan.status));
    check(json_member(lan.body, "id_player") == "3577776666", "create.lan_gets_own_id", lan.body);
    check(json_member(lan.body, "nick") == "Player6666", "create.lan_not_told_host_nick",
          lan.body);
    check(json_member(lan.body, "is_new") == "0", "create.lan_not_new");
    check(std::string(backend_emu_store::player_id()) == game_id, "create.lan_does_not_change_host_id");
    check(backend_emu_store::get_int("logins", 0) == logins_before,
          "create.lan_login_not_counted_for_host");
    auto lan_form = call("/@x/auth_v2/", "10.0.0.7", "player_id=3544443333&x=1",
                         "application/x-www-form-urlencoded");
    check(json_member(lan_form.body, "id_player") == "3544443333",
          "create.lan_form_body_id_read", lan_form.body);
    auto lan_multipart = call(
        "/@x/auth_v2/", "10.0.0.8",
        "--b\r\nContent-Disposition: form-data; name=\"id_player\"\r\n\r\n3533332222\r\n--b--\r\n",
        "multipart/form-data; boundary=b");
    check(json_member(lan_multipart.body, "id_player") == "3533332222",
          "create.lan_multipart_id_read", lan_multipart.body);
    auto lan_noid = call("/@x/auth_v2/", "192.168.10.51");
    check(lan_noid.status == 400, "create.lan_without_id_refused", lan_noid.body);
    check(lan_noid.body.find(game_id) == std::string::npos,
          "create.lan_without_id_gets_no_host_account", lan_noid.body);
    check(backend_emu_store::nickname() == "Sherrys Home", "create.chosen_nickname_kept");

    // Status page reports the same account the game shows.
    auto status = call("/opg3d/status", "127.0.0.1");
    check(json_member(status.body, "id_player") == game_id, "create.status_reports_account",
          status.body);
    check(json_member(status.body, "state_dir") == kDir, "create.status_reports_dir");
    auto lan_status = call("/opg3d/status", "192.168.10.50");
    check(lan_status.body.find(game_id) == std::string::npos &&
              json_member(lan_status.body, "nick") == "<missing>" &&
              json_member(lan_status.body, "state_dir") == "<missing>",
          "create.lan_status_hides_host_account", lan_status.body);
    check(json_member(lan_status.body, "role") != "<missing>",
          "create.lan_status_keeps_transport_fields");

    // Clan: the stored clan is the host player's own.
    backend_emu_store::set("id_clan", "777");
    backend_emu_store::set("clan_name", "HostClan");
    auto clan_local = call("/@x/clan/get_info", "127.0.0.1");
    check(json_member(clan_local.body, "id_clan") == "777" &&
              json_member(clan_local.body, "in_clan") == "1",
          "create.local_clan_reported", clan_local.body);
    auto clan_lan = call("/@x/clan/get_info?id_player=3577776666", "192.168.10.50");
    check(json_member(clan_lan.body, "id_clan").empty() &&
              json_member(clan_lan.body, "in_clan") == "0" &&
              clan_lan.body.find("HostClan") == std::string::npos,
          "create.lan_not_told_host_clan", clan_lan.body);

    // Unknown endpoints are answered (permissive fallback), not crashed on.
    auto unknown = call("/@x/no/such/endpoint?a=%zz&&=&b", "127.0.0.1");
    check(unknown.status == 200 && json_member(unknown.body, "result") == "ok",
          "create.unknown_endpoint_answered", unknown.body);

    backend_emu_store::flush();
    check(!exists("/data/local/tmp/opg3d-backend/state.kv.tmp"), "create.no_temp_file_left");
    std::printf("INFO account=%s\n", game_id.c_str());
}

// ------------------------------------------------------------------ restart

void phase_restart() {
    check(exists(kFile), "restart.state_file_present");
    const std::string id = backend_emu_store::player_id();
    check(id == "3511112222", "restart.account_id_restored", id);
    check(backend_emu_store::player_id_source() == "client", "restart.id_source_restored",
          backend_emu_store::player_id_source());
    check(backend_emu_store::nickname() == "Sherrys Home", "restart.chosen_nickname_restored",
          backend_emu_store::nickname());
    const int64_t logins = backend_emu_store::get_int("logins", -1);
    check(logins == 4, "restart.login_count_restored", std::to_string(logins));
    auto auth = call("/@x/auth_v2/?id_player=3511112222", "127.0.0.1");
    check(json_member(auth.body, "id_player") == id, "restart.reconnect_same_account", auth.body);
    check(json_member(auth.body, "is_new") == "0", "restart.reconnect_not_new");
    check(backend_emu_store::get_int("logins", -1) == 5, "restart.reconnect_counted");
    // Authority is process state: it is set again by identity_2313 on launch.
    check(!backend_emu_store::authoritative(), "restart.authority_not_persisted");
}

// ------------------------------------------------------------------ corrupt

void phase_corrupt() {
    {
        std::ofstream out(kFile, std::ios::binary | std::ios::trunc);
        out << "id_player\t3522221111\n"
            << "garbage line without a tab\n"
            << "\n"
            << "nick\tName\\twith\\\\escapes\\n\n"
            << "id_player_source\tclient\n"
            << "\xff\xfe\x01binary\t\x02\n"
            << "trailing\\";
    }
    const std::string id = backend_emu_store::player_id();
    check(id == "3522221111", "corrupt.valid_id_survives_damage", id);
    check(backend_emu_store::nickname() == "Name\twith\\escapes\n",
          "corrupt.escaped_values_decoded", backend_emu_store::nickname());
    backend_emu_store::set("probe", "x");
    const std::string after = read_file(kFile);
    check(after.find("garbage line") == std::string::npos, "corrupt.rewrite_drops_garbage");
    check(after.find("nick\tName\\twith\\\\escapes\\n") != std::string::npos,
          "corrupt.rewrite_keeps_escaping", after);
}

// --------------------------------------------------------------------- http

std::string raw_request(uint16_t port, const std::string& payload, bool half_close = true) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return "<socket failed>";
    timeval timeout{6, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        close(fd);
        return "<connect failed>";
    }
    size_t sent = 0;
    while (sent < payload.size()) {
        const ssize_t n = send(fd, payload.data() + sent, payload.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
    if (half_close) shutdown(fd, SHUT_WR);
    std::string reply;
    char chunk[4096];
    for (;;) {
        const ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        reply.append(chunk, static_cast<size_t>(n));
    }
    close(fd);
    return reply;
}

void phase_http() {
    backend_emu_routes::install();
    check(backend_emu_http::start(), "http.server_started");
    check(backend_emu_http::is_host(), "http.runs_as_host",
          "joined another backend: is the game running?");
    const uint16_t port = backend_emu_http::port();
    std::printf("INFO port=%u\n", port);
    const std::string id = backend_emu_store::player_id();

    std::string ok = raw_request(port,
        "GET /@secure.pixelgun3dserver.com/auth_v2/?id_player=" + id +
        " HTTP/1.1\r\nHost: x\r\n\r\n");
    check(ok.rfind("HTTP/1.1 200", 0) == 0, "http.valid_auth_200", ok.substr(0, 40));
    check(ok.find("\"id_player\":\"" + id + "\"") != std::string::npos,
          "http.valid_auth_returns_account");

    std::string post = raw_request(port,
        "POST /@x/auth_v2/ HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: 20\r\n\r\nid_player=" + id);
    check(post.find("\"id_player\":\"" + id + "\"") != std::string::npos,
          "http.form_post_auth", post.substr(0, 80));

    std::string status = raw_request(port, "GET /opg3d/status HTTP/1.1\r\n\r\n");
    check(status.find("\"role\":\"host\"") != std::string::npos, "http.status_page");

    // Malformed input: each must be survived (no crash, server keeps serving).
    check(raw_request(port, "GARBAGE\r\n\r\n").empty(), "http.request_line_without_target_closed");
    check(raw_request(port, "\r\n\r\n").empty(), "http.empty_request_closed");
    check(raw_request(port, std::string(40000, 'A')).empty(), "http.oversized_header_closed");
    std::string huge_length = raw_request(port,
        "POST /@x/auth_v2/ HTTP/1.1\r\nContent-Length: 999999999999\r\n\r\nid_player=1");
    check(huge_length.rfind("HTTP/1.1 200", 0) == 0, "http.absurd_content_length_ignored",
          huge_length.substr(0, 40));
    std::string negative = raw_request(port,
        "POST /@x/auth_v2/ HTTP/1.1\r\nContent-Length: -5\r\n\r\n");
    check(negative.rfind("HTTP/1.1 200", 0) == 0, "http.negative_content_length_ignored");
    std::string short_body = raw_request(port,
        "POST /@x/auth_v2/ HTTP/1.1\r\nContent-Length: 500\r\n\r\nid_player=");
    check(short_body.rfind("HTTP/1.1 200", 0) == 0, "http.truncated_body_answered");
    std::string bad_escape = raw_request(port,
        "GET /@x/auth_v2/?id_player=%G1%%%00 HTTP/1.1\r\n\r\n");
    check(bad_escape.find("\"id_player\":\"" + id + "\"") != std::string::npos,
          "http.bad_percent_escapes_answer_stored_id", bad_escape.substr(0, 60));
    std::string no_host = raw_request(port, "GET /@ HTTP/1.1\r\n\r\n");
    check(no_host.rfind("HTTP/1.1 200", 0) == 0, "http.empty_host_prefix_answered");
    // Client that connects and sends nothing: the 5 s I/O timeout frees it.
    std::string silent = raw_request(port, "", false);
    check(silent.empty(), "http.silent_client_released");

    std::string still = raw_request(port, "GET /opg3d/status HTTP/1.1\r\n\r\n");
    check(still.find("\"id_player\":\"" + id + "\"") != std::string::npos,
          "http.server_alive_after_malformed_input");
    check(std::string(backend_emu_store::player_id()) == id, "http.account_unchanged");
}

// ------------------------------------------------------------------ threads

void phase_threads() {
    backend_emu_routes::install();
    const std::string id = backend_emu_store::player_id();
    backend_emu_store::set_authoritative(true);
    const int64_t before = backend_emu_store::get_int("logins", 0);
    constexpr int kThreads = 8;
    constexpr int kPerThread = 50;
    std::atomic<int> wrong_id{0};
    std::atomic<int> lan_leaks{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < kPerThread; ++i) {
                // Local player (counts a login) and a LAN player per round.
                auto mine = call("/@x/auth_v2/?id_player=" + id, "127.0.0.1");
                if (json_member(mine.body, "id_player") != id) ++wrong_id;
                const std::string other = "35" + std::to_string(10000000 + t * 1000 + i);
                auto lan = call("/@x/auth_v2/?id_player=" + other, "192.168.1.2");
                if (json_member(lan.body, "id_player") != other ||
                    json_member(lan.body, "nick") == backend_emu_store::nickname()) {
                    ++lan_leaks;
                }
                // A foreign local id under authority must never win a race.
                backend_emu_store::adopt_player_id("3598765432");
                if (std::string(backend_emu_store::player_id()) != id) ++wrong_id;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    check(wrong_id.load() == 0, "threads.account_id_never_changes",
          std::to_string(wrong_id.load()));
    check(lan_leaks.load() == 0, "threads.lan_players_isolated",
          std::to_string(lan_leaks.load()));
    const int64_t after = backend_emu_store::get_int("logins", 0);
    check(after - before == kThreads * kPerThread, "threads.no_lost_login_updates",
          std::to_string(after - before));
    check(read_file(kFile).find("id_player\t" + id) != std::string::npos,
          "threads.state_file_consistent");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string phase = argc > 1 ? argv[1] : "";
    if (phase == "create") { backend_emu_routes::install(); phase_create(); }
    else if (phase == "restart") { backend_emu_routes::install(); phase_restart(); }
    else if (phase == "corrupt") phase_corrupt();
    else if (phase == "http") phase_http();
    else if (phase == "threads") phase_threads();
    else {
        std::printf("usage: %s create|restart|corrupt|http|threads\n", argv[0]);
        return 2;
    }
    std::printf("SUMMARY %s passed=%d failed=%d\n", phase.c_str(), g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
