#pragma once

// -----------------------------------------------------------------------------
// Redux: secondary game-thread tick.
//
// The inventory provisioning sweep (hidden_items_2313) originally ran only from
// MainMenuController.Update, so it stopped the moment the player opened the
// armory, the shop or any other menu screen. FriendsController.Update is hooked
// by photon_2313 anyway and runs on the Unity main thread every frame on every
// screen, so it can lend that tick to the sweep.
//
// This header is the only coupling between the two modules: photon_2313 calls
// secondary_tick() from its existing hook, and hidden_items_2313 registers the
// callback when it arms. Until something registers, the call is a no-op.
// -----------------------------------------------------------------------------

#include <atomic>
#include <cstdint>

namespace redux_tick_bus {

// Receives the current PUN ClientState (or -1 if it could not be read), so the
// receiver can stay out of the way while a match is being joined or played.
using TickFn = void (*)(int32_t photon_state);

inline std::atomic<TickFn> g_secondary{nullptr};

inline void set_secondary(TickFn fn) {
    g_secondary.store(fn, std::memory_order_release);
}

// Redux v11.47: a second subscriber (sio_local_2313 delivers its queued
// socket replies on this main-thread tick).
inline std::atomic<TickFn> g_tertiary{nullptr};

inline void set_tertiary(TickFn fn) {
    g_tertiary.store(fn, std::memory_order_release);
}

// Redux v11.48: a second receiver, the social bridge (social_bridge_2313),
// which hands backend replies to the game on the main thread.
inline std::atomic<TickFn> g_social{nullptr};

inline void set_social(TickFn fn) {
    g_social.store(fn, std::memory_order_release);
}

inline bool has_secondary() {
    return g_secondary.load(std::memory_order_acquire) != nullptr ||
           g_tertiary.load(std::memory_order_acquire) != nullptr ||
           g_social.load(std::memory_order_acquire) != nullptr;
}

inline void secondary_tick(int32_t photon_state) {
    const TickFn fn = g_secondary.load(std::memory_order_acquire);
    if (fn != nullptr) fn(photon_state);
    const TickFn third = g_tertiary.load(std::memory_order_acquire);
    if (third != nullptr) third(photon_state);
    const TickFn social = g_social.load(std::memory_order_acquire);
    if (social != nullptr) social(photon_state);
}

}  // namespace redux_tick_bus
