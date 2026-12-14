#include <cinttypes>
#include <cstddef>
#include <cstdint>

#include <jni.h>
#include <pthread.h>
#include <unistd.h>

#include <dlfcn.h>

#include "anomaly_trace_2313.h"
#include "armory_list_2313.h"
#include "assets_data_2313.h"
#include "backend_emu_2313.h"
#include "social_bridge_2313.h"
#include "socket_redirect_2313.h"
#include "progress_backup_2313.h"
#include "progress_restore_2313.h"
#include "backend_local_2313.h"
#include "battle_flow_trace_2313.h"
#include "battle_ui_2313.h"
#include "bots_trace_2313.h"
#include "config.h"
#include "crafting_2313.h"
#include "elf_sym.h"
#include "hidden_items_2313.h"
#include "identity_2313.h"
#include "il2cpp.h"
#include "il2cpp_runtime_2313.h"
#include "live_content_2313.h"
#include "offline_sections_2313.h"
#include "offline_nickname_2313.h"
#include "own_player_id_2313.h"
#include "profile_offline_2313.h"
#include "equip_diag_2313.h"
#include "equip_offline_2313.h"
#include "campaign_diag_2313.h"
#include "clans_local_2313.h"
#include "sio_local_2313.h"
#include "boosters_config_2313.h"
#include "arena_maps_2313.h"
#include "weapon_attrs_2313.h"
#include "wear_buffs_2313.h"
#include "gadget_buffs_2313.h"
#include "physics_trace_2313.h"
#include "arena_2313.h"
#include "arena_plus_2313.h"
#include "game_modes_2313.h"
#include "gallery_almanach_2313.h"
#include "lucky_chest_2313.h"
#include "currency_hud_2313.h"
#include "exception_trace_2313.h"
#include "loading_stall_guard_2313.h"
#include "lobby_catalog_2313.h"
#include "log.h"
#include "net_lock_2313.h"
#include "net_stall_guard_2313.h"
#include "obb_provisioner.h"
#include "online_state_2313.h"
#include "photon_2313.h"
#include "photon_default_plugin_2313.h"
#include "photon_trace_2313.h"
#include "pixel_pass_2313.h"
#include "post_match_2313.h"
#include "progression_2313.h"
#include "rank_ui_2313.h"
#include "respawn_repair_2313.h"
#include "startup_guards_2313.h"
#include "startup_trace_2313.h"
#include "version_2313.h"
#include "weapon_modules_2313.h"

namespace {

constexpr const char* kIl2Cpp = "libil2cpp.so";
constexpr int kWaitSteps = 6000;
constexpr useconds_t kWaitStepUs = 10 * 1000;
constexpr int kStableChecks = 25;
constexpr useconds_t kSettleUs = 100 * 1000;

// ============================================================================
// FEATURE CONFIGURATION
// Change only true/false values in this block to isolate a component. Disabled
// components are treated as intentionally skipped, not as initialization
// failures. Keep dependency notes in mind when disabling a driver component.
// ============================================================================
namespace feature_config {

// Startup and diagnostics.
namespace startup {
constexpr bool signature_compatibility = true;
constexpr bool version_traces = true;
constexpr bool startup_guards = true;
constexpr bool switcher_trace = true;
constexpr bool loading_stall_watchdog = true;
constexpr bool anomaly_chain_trace = true;
constexpr bool obb_provisioner = true;
} // namespace startup

// Local backend and multiplayer/network behavior.
namespace network {
constexpr bool local_backend = true;
constexpr bool suppress_technical_works = true;
constexpr bool backend_emulator = true;
// Redux v11.15: socket.io and BestHTTP redirect to a self-hosted server, only
// when redux-server.txt names one; otherwise observe-only (socket_redirect_2313.h).
constexpr bool socket_redirect = true;
constexpr bool photon_online = true;
constexpr bool photon_default_plugin = true;
constexpr bool photon_trace = true;
constexpr bool network_stall_guard = true;
constexpr bool force_online_state = true;
} // namespace network

// Progression, economy and inventory.
namespace progression {
constexpr bool component = true;
// Redux v11.4: off. When on, the progression pump tops coins and gems back up
// to 999 999 999 every ~2 s, which overrides any lower balance (see the
// one-off balance request in progression_2313.h).
constexpr bool currency = false;
constexpr bool xp = REDUX_GRANTS != 0;
constexpr bool fast_level_road = REDUX_GRANTS != 0;
// These pumps use progression's MainMenuController.Update hook as their driver.
constexpr bool inventory_pumps = REDUX_GRANTS != 0;
constexpr bool crafting = true;
constexpr bool lobby_catalog = REDUX_GRANTS != 0;
constexpr bool live_content = true;
// Redux v7.6: Royale / Craft armory sections are not disabled by offline mode.
constexpr bool offline_sections = true;
// Redux v8.6: the profile shows the editable nickname field in offline mode.
constexpr bool offline_nickname = true;
// Redux v8.7: an empty own player id is answered with the local account id.
constexpr bool own_player_id = true;
// Redux v11.5: the own profile fills its General/Stats/League tabs and hides
// "Receiving data..." in offline mode (profile_offline_2313.h).
constexpr bool profile_offline = true;
// Redux v8.8: read-only log of Equip button show/hide (diagnostic, off).
constexpr bool equip_diag = false;
// Redux v8.9: owned wear shows the Equip button in offline mode.
constexpr bool equip_offline = true;
// Redux v9.0-v9.4: read-only campaign diagnostics (scene loads, level
// buttons, exceptions in LevelCompleteScript.Start). Off by default.
constexpr bool campaign_diag = false;
// Redux v9.5: ConfigSystem.GetText hook (v10.8: also hosts the Gallery's
// read-only Collections config log).
constexpr bool boosters_config = true;
// Redux v10.8: answer an empty Boosters config with the reconstructed one. Off:
// v9.5-v10.7 never actually hooked GetText (namespace bug), so turning this on
// would be a first-time campaign/post-match change, separate from the Gallery.
constexpr bool boosters_answer = false;
// Redux v9.6: table-driven weapon attribute rebalance (redux-weapons.txt).
constexpr bool weapon_attrs = true;
// Redux v10.5-v10.8: Gallery (Almanach) in offline mode: stock entry points
// work offline and the offline lobby gets a Gallery button (+diagnostics).
constexpr bool gallery_almanach = true;
// Redux v11.1: the stock Lucky Chest (GiftController) in offline mode; needs
// gallery_almanach for its lobby button.
constexpr bool lucky_chest = true;
// Redux v11.3: the lobby coin/gem counter shows the real (Progress) balance.
constexpr bool currency_hud = true;
constexpr bool live_content_diagnostics = true;
constexpr bool weapon_modules = REDUX_GRANTS != 0;
constexpr bool hidden_items = REDUX_GRANTS != 0;
constexpr bool pixel_pass = true;
constexpr bool pixel_pass_diagnostics = true;
} // namespace progression

// Player identity and bundled data.
namespace player_content {
constexpr bool local_identity = true;
constexpr bool assets_data = true;
} // namespace player_content

// Battle presentation and gameplay adjustments.
namespace gameplay {
constexpr bool battle_ui = true;
constexpr bool rank_ui = true;
constexpr bool post_match = true;
constexpr bool high_tier_bots = true;
// Passive: traces the death -> respawn interface chain and the profile Stats
// tab "receiving data" chain. Turn off to remove both traces entirely.
constexpr bool battle_flow_trace = true;
// Keeps the respawn interface alive when the killer weapon panel misses a
// serialized reference or the event weapon set, and re-arms the respawn
// button if the stock panel raises anyway. Off = stock (throwing) behaviour.
constexpr bool respawn_repair = true;
} // namespace gameplay

} // namespace feature_config

template <typename Installer>
bool install_component(const char* category, const char* name, bool enabled,
                       Installer installer) {
    if (!enabled) {
        LOGI("config: [%s] %s disabled", category, name);
        return true;
    }
    const bool installed = installer();
    LOGI("config: [%s] %s %s", category, name,
         installed ? "enabled" : "failed");
    return installed;
}

size_t assembly_count(void* domain) {
    if (domain == nullptr || il2cpp::domain_get_assemblies == nullptr) return 0u;
    size_t count = 0u;
    il2cpp::domain_get_assemblies(domain, &count);
    if (count > 8192u) return 0u;
    return count;
}

void* init_thread(void*) {
    LOGI("init: libopg3d build %s", OPG3D_BUILD_STAMP);
    LOGI("init: [0/6] 23.1.3 ARM64 local-backend + Photon Cloud bootstrap started");

    uintptr_t base = 0u;
    bool found = false;
    for (int i = 0; i < kWaitSteps && !found; ++i) {
        found = elfsym::find_library(kIl2Cpp, &base);
        if (!found) usleep(kWaitStepUs);
    }
    if (!found) {
        LOGE("init: %s not found after 60 seconds", kIl2Cpp);
        return nullptr;
    }
    LOGI("init: [1/6] %s found, base=0x%" PRIxPTR, kIl2Cpp, base);

    const bool signature_compat = install_component(
        "startup", "signature compatibility",
        feature_config::startup::signature_compatibility,
        [base]() { return version_2313::install_early_signature_patch(base); });
    if (!signature_compat) {
        LOGE("init: exact 23.1.3 APK re-sign compatibility was not installed; "
             "startup remains fail-closed");
    }

    bool resolved = false;
    for (int i = 0; i < kWaitSteps && !resolved; ++i) {
        resolved = il2cpp::resolve();
        if (!resolved) usleep(kWaitStepUs);
    }
    if (!resolved) {
        LOGE("init: required il2cpp_* exports were not resolved");
        return nullptr;
    }
    LOGI("init: [2/6] IL2CPP API resolved");

    // 23.1.3's il2cpp_domain_get() crashes if used as a pre-init poll. Wait
    // on the exact build's validated root-domain publication slot instead.
    void* domain = il2cpp_runtime_2313::wait_for_domain(
        base, kWaitSteps, kWaitStepUs);
    if (domain == nullptr) {
        LOGE("init: IL2CPP root domain did not become safely available");
        return nullptr;
    }
    LOGI("init: [3/6] domain=%p", domain);

    size_t last = 0u;
    int stable = 0;
    for (int i = 0; i < kWaitSteps && stable < kStableChecks; ++i) {
        const size_t now = assembly_count(domain);
        stable = (now != 0u && now == last) ? stable + 1 : 0;
        last = now;
        usleep(kWaitStepUs);
    }
    if (stable < kStableChecks) {
        LOGE("init: assembly list never settled (last count=%zu)", last);
        return nullptr;
    }
    LOGI("init: [4/6] assembly list settled at %zu assemblies", last);
    usleep(kSettleUs);

    void* attached_thread = il2cpp::thread_attach(domain);
    if (attached_thread == nullptr) {
        LOGE("init: il2cpp_thread_attach failed");
        return nullptr;
    }
    LOGI("init: [5/6] thread attached to runtime");

    void* image = nullptr;
    for (int i = 0; i < kWaitSteps && image == nullptr; ++i) {
        image = il2cpp::find_image("Assembly-CSharp.dll");
        if (image == nullptr) usleep(kWaitStepUs);
    }
    if (image == nullptr) {
        LOGE("init: Assembly-CSharp.dll never appeared; nothing to hook");
        if (il2cpp::thread_detach != nullptr) il2cpp::thread_detach(attached_thread);
        return nullptr;
    }
    LOGI("init: [6/6] Assembly-CSharp.dll ready; installing 23.1.3 hooks");

    const progression_2313::Options progression_options{
        feature_config::progression::currency,
        feature_config::progression::xp,
        feature_config::progression::fast_level_road,
        feature_config::progression::inventory_pumps,
        feature_config::progression::live_content_diagnostics,
        feature_config::progression::pixel_pass_diagnostics,
    };

    const bool version_traces = install_component(
        "startup", "version traces", feature_config::startup::version_traces,
        []() { return version_2313::install_runtime_hooks(); });
    const bool startup_guards = install_component(
        "startup", "startup guards", feature_config::startup::startup_guards,
        []() { return startup_guards_2313::install_hooks(); });
    const bool switcher_trace = install_component(
        "startup", "switcher trace", feature_config::startup::switcher_trace,
        []() { return startup_trace_2313::install_hooks(); });
    const bool stall_watchdog = install_component(
        "startup", "loading stall watchdog",
        feature_config::startup::loading_stall_watchdog,
        []() { return loading_stall_guard_2313::start_watchdog(); });

    const bool local_identity = install_component(
        "player-content", "local identity",
        feature_config::player_content::local_identity,
        []() { return identity_2313::install_hooks(); });

    const bool local_backend = install_component(
        "network", "local backend", feature_config::network::local_backend,
        []() {
            return backend_local_2313::install_hooks(
                feature_config::network::suppress_technical_works);
        });
    const bool backend_emu = install_component(
        "network", "backend emulator", feature_config::network::backend_emulator,
        []() { return backend_emu_2313::install_hooks(); });
    install_component(
        "network", "socket redirect", feature_config::network::socket_redirect,
        []() { return socket_redirect_2313::install_hooks(); });
    const bool photon_online = install_component(
        "network", "Photon online", feature_config::network::photon_online,
        []() { return photon_2313::install_hooks(); });
    const bool default_plugin = install_component(
        "network", "Photon default plugin",
        feature_config::network::photon_default_plugin,
        []() { return photon_default_plugin_2313::install_hooks(); });
    const bool photon_trace = install_component(
        "network", "Photon trace", feature_config::network::photon_trace,
        []() { return photon_trace_2313::install_hooks(); });
    const bool net_stall = install_component(
        "network", "network stall guard",
        feature_config::network::network_stall_guard,
        []() { return net_stall_guard_2313::install_hooks(); });
    const bool online_state = install_component(
        "network", "forced online state",
        feature_config::network::force_online_state,
        []() { return online_state_2313::install_hooks(); });
    const bool anomaly_trace = install_component(
        "startup", "anomaly comparison trace",
        feature_config::startup::anomaly_chain_trace,
        []() { return anomaly_trace_2313::install_hooks(); });

    const bool progression = install_component(
        "progression", "core/currency/xp",
        feature_config::progression::component,
        [base, &progression_options]() {
            return progression_2313::install_hooks(base, progression_options);
        });
    const bool crafting = install_component(
        "progression", "crafting", feature_config::progression::crafting,
        []() { return crafting_2313::install_hooks(); });
    const bool lobby_catalog = install_component(
        "progression", "lobby catalog",
        feature_config::progression::lobby_catalog,
        []() { return lobby_catalog_2313::install_hooks(); });
    const bool live_content = install_component(
        "progression", "live content", feature_config::progression::live_content,
        [base]() { return live_content_2313::install_hooks(base); });
    install_component(
        "progression", "offline armory sections",
        feature_config::progression::offline_sections,
        [base]() { return offline_sections_2313::install_hooks(base); });
    install_component(
        "progression", "offline nickname",
        feature_config::progression::offline_nickname,
        [base]() { return offline_nickname_2313::install_hooks(base); });
    install_component(
        "progression", "own player id",
        feature_config::progression::own_player_id,
        [base]() { return own_player_id_2313::install_hooks(base); });
    install_component(
        "progression", "offline profile",
        feature_config::progression::profile_offline,
        [base]() { return profile_offline_2313::install_hooks(base); });
    install_component(
        "progression", "equip diagnostics",
        feature_config::progression::equip_diag,
        [base]() { return equip_diag_2313::install_hooks(base); });
    install_component(
        "progression", "equip button offline",
        feature_config::progression::equip_offline,
        [base]() { return equip_offline_2313::install_hooks(base); });
    install_component(
        "progression", "armory list", true,
        []() { return armory_list_2313::install_hooks(); });
    install_component(
        "progression", "campaign diagnostics",
        feature_config::progression::campaign_diag,
        [base]() { return campaign_diag_2313::install_hooks(base); });
    install_component(
        "progression", "boosters config",
        feature_config::progression::boosters_config,
        [base]() {
            return boosters_config_2313::install_hooks(
                base, feature_config::progression::boosters_answer);
        });
    // Redux v11.50: Terrifying Resort (Paradise_Night) among the Arena maps.
    install_component(
        "gameplay", "arena maps", true,
        [base]() { return arena_maps_2313::install_hooks(base); });
    install_component(
        "progression", "weapon attributes",
        feature_config::progression::weapon_attrs,
        [base]() { return weapon_attrs_2313::install_hooks(base); });
    install_component(
        "progression", "wear buffs",
        feature_config::progression::weapon_attrs,
        [base]() { return wear_buffs_2313::install_hooks(base); });
    install_component(
        "progression", "gadget buffs",
        feature_config::progression::weapon_attrs,
        [base]() { return gadget_buffs_2313::install_hooks(base); });
    install_component(
        "diagnostics", "player movement trace", true,
        [base]() { return physics_trace_2313::install_hooks(base); });
    install_component(
        "gameplay", "arena repairs", true,
        [base]() { return arena_2313::install_hooks(base); });
    install_component(
        "gameplay", "Arena+", true,
        [base]() { return arena_plus_2313::install_hooks(base); });
    install_component(
        "gameplay", "game modes", true,
        [base]() { return game_modes_2313::install_hooks(base); });
    install_component(
        "progression", "gallery almanach",
        feature_config::progression::gallery_almanach,
        [base]() { return gallery_almanach_2313::install_hooks(base); });
    install_component(
        "progression", "lucky chest",
        feature_config::progression::lucky_chest && feature_config::progression::gallery_almanach,
        [base]() { return lucky_chest_2313::install_hooks(base); });
    install_component(
        "progression", "currency hud", feature_config::progression::currency_hud,
        [base]() { return currency_hud_2313::install_hooks(base); });
    const bool weapon_modules = install_component(
        "progression", "weapon modules",
        feature_config::progression::weapon_modules,
        [base]() { return weapon_modules_2313::install_hooks(base); });
    const bool hidden_items = install_component(
        "progression", "hidden items", feature_config::progression::hidden_items,
        [base]() { return hidden_items_2313::install_hooks(base); });
    const bool pixel_pass = install_component(
        "progression", "Pixel Pass", feature_config::progression::pixel_pass,
        [base]() { return pixel_pass_2313::install_hooks(base); });

    const bool assets_payload = install_component(
        "player-content", "assets/data payload",
        feature_config::player_content::assets_data,
        [base]() { return assets_data_2313::install_hooks(base); });

    const bool battle_ui = install_component(
        "gameplay", "battle UI", feature_config::gameplay::battle_ui,
        [base]() { return battle_ui_2313::install_hooks(base); });
    const bool rank_ui = install_component(
        "gameplay", "rank UI", feature_config::gameplay::rank_ui,
        []() { return rank_ui_2313::install_hooks(); });
    exception_trace_2313::install(base);
    // Redux v11.48: friends through the Redux bridge (needs runtime_invoke).
    const bool social_bridge = social_bridge_2313::install_hooks(base);
    (void)social_bridge;
    const bool post_match = install_component(
        "gameplay", "post match", feature_config::gameplay::post_match,
        [base]() { return post_match_2313::install_hooks(base); });
    const bool bots_trace = install_component(
        "gameplay", "high-tier bots", feature_config::gameplay::high_tier_bots,
        [base]() { return bots_trace_2313::install_hooks(base); });
    const bool battle_flow = install_component(
        "gameplay", "battle flow trace",
        feature_config::gameplay::battle_flow_trace,
        []() { return battle_flow_trace_2313::install_hooks(); });
    const bool respawn_repair = install_component(
        "gameplay", "respawn repair",
        feature_config::gameplay::respawn_repair,
        []() { return respawn_repair_2313::install_hooks(); });
    // Redux v11.47: clans over an in-process socket.io answerer.
    install_component(
        "social", "clans (local service)", true,
        [base]() { return clans_local_2313::install_hooks(base); });
    install_component(
        "social", "socket.io local answers", true,
        [base]() { return sio_local_2313::install_hooks(base); });
    if (signature_compat && version_traces && startup_guards &&
        switcher_trace && stall_watchdog && local_backend && photon_online &&
        default_plugin && photon_trace && progression && crafting &&
        lobby_catalog && live_content && weapon_modules && hidden_items &&
        local_identity && assets_payload && net_stall && post_match &&
        online_state && anomaly_trace && battle_ui && rank_ui && bots_trace &&
        battle_flow && respawn_repair && backend_emu && pixel_pass) {
        LOGI("init: all enabled 23.1.3 components installed; "
             "disabled components were intentionally skipped");
    } else {
        LOGE("init: 23.1.3 port incomplete: signature=%d traces=%d "
             "startup-guards=%d switcher-trace=%d stall-watchdog=%d "
             "local-backend=%d photon=%d plugin=%d photon-trace=%d "
             "progression=%d crafting=%d lobby-catalog=%d live-content=%d "
             "modules=%d "
             "hidden-items=%d pixel-pass=%d "
             "identity=%d assets-data=%d net-stall=%d "
             "post-match=%d online-state=%d anomaly-trace=%d battle-ui=%d rank-ui=%d "
             "bots=%d battle-flow=%d respawn-repair=%d backend-emu=%d",
             signature_compat ? 1 : 0, version_traces ? 1 : 0,
             startup_guards ? 1 : 0, switcher_trace ? 1 : 0,
             stall_watchdog ? 1 : 0, local_backend ? 1 : 0,
             photon_online ? 1 : 0, default_plugin ? 1 : 0,
             photon_trace ? 1 : 0, progression ? 1 : 0,
             crafting ? 1 : 0, lobby_catalog ? 1 : 0, live_content ? 1 : 0,
             weapon_modules ? 1 : 0,
             hidden_items ? 1 : 0, pixel_pass ? 1 : 0,
             local_identity ? 1 : 0, assets_payload ? 1 : 0,
             net_stall ? 1 : 0, post_match ? 1 : 0,
             online_state ? 1 : 0, anomaly_trace ? 1 : 0,
             battle_ui ? 1 : 0, rank_ui ? 1 : 0,
             bots_trace ? 1 : 0, battle_flow ? 1 : 0,
             respawn_repair ? 1 : 0, backend_emu ? 1 : 0);
    }

    if (il2cpp::thread_detach != nullptr) il2cpp::thread_detach(attached_thread);
    LOGI("init: 23.1.3 bootstrap initialization finished cleanly");
    return nullptr;
}

} // namespace

__attribute__((constructor)) static void on_load() {
    // Redux: first of all, and whatever the feature flags say: the game must not
    // start on a half-restored profile (progress_restore_2313.h).
    progress_restore_2313::gate();
    // Redux v11.15: before everything else, and before Unity reads any data. Does
    // not return in backup-only mode, nor when a redirect is asked for and its
    // backup failed (progress_backup_2313.h).
    if (feature_config::network::socket_redirect) {
        progress_backup_2313::run();
    }
    // This launch's network mode; run() has chosen it already in the main process.
    namespace sr = socket_redirect_2313::detail;
    if (sr::g_mode == net_rules::Mode::normal) sr::load_mode();
    if (sr::g_mode == net_rules::Mode::bad) {
        LOGE("redux-netlock: wrong redux-server.txt; ending the process before Unity starts");
        leave_game::leave(1);
    }
    if (feature_config::startup::obb_provisioner) {
        obb_provisioner::provision();
    }
    pthread_t thread;
    if (pthread_create(&thread, nullptr, init_thread, nullptr) == 0) {
        pthread_detach(thread);
    } else {
        LOGE("init: pthread_create failed");
    }
}

// Installed by the Redux patcher, this library takes the place of libmain.so and the
// game's own one is next to it as libmainstock.so: no game code has to change, and
// Unity cannot start without the mod. Elsewhere there is no such file.
static jint load_stock_main(JavaVM* vm, void* reserved) {
    void* stock = dlopen("libmainstock.so", RTLD_NOW);
    if (stock == nullptr) {
        LOGI("loader: no libmainstock.so (%s); loaded by the game's code", dlerror());
        return JNI_VERSION_1_6;
    }
    using OnLoad = jint (*)(JavaVM*, void*);
    auto on_load = reinterpret_cast<OnLoad>(dlsym(stock, "JNI_OnLoad"));
    LOGI("loader: stock libmain loaded, JNI_OnLoad %s", on_load != nullptr ? "found" : "absent");
    return on_load != nullptr ? on_load(vm, reserved) : JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* reserved) {
    // Redux v11.22: no official servers from here on, even if the rest of the mod
    // fails (net_lock_2313.h). Not in on_load(): the hook engine's own constructors
    // may run after it. Unity starts only after loadLibrary returns from here.
    if (!net_lock_2313::install(socket_redirect_2313::detail::g_mode == net_rules::Mode::test)) {
        LOGE("redux-netlock: ending the process before Unity starts");
        leave_game::leave(1);
    }
    if (feature_config::startup::obb_provisioner) {
        obb_provisioner::provision();
    }
    return load_stock_main(vm, reserved);
}
