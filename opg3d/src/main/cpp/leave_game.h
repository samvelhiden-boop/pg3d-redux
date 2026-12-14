#pragma once

// close_game.h on the phone.

#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <unistd.h>

#include <cstdint>

#include "close_game.h"
#include "log.h"

namespace leave_game {
namespace detail {

// Null if this thread is not one of Java's, or before Android 12.
inline JNIEnv* this_env() {
    void* lib = dlopen("libnativehelper.so", RTLD_NOW);
    if (lib == nullptr) return nullptr;
    using Find = jint (*)(JavaVM**, jsize, jsize*);
    const auto find = reinterpret_cast<Find>(dlsym(lib, "JNI_GetCreatedJavaVMs"));
    JavaVM* vm = nullptr;
    jsize n = 0;
    if (find == nullptr || find(&vm, 1, &n) != JNI_OK || n < 1 || vm == nullptr) return nullptr;
    void* env = nullptr;
    return vm->GetEnv(&env, JNI_VERSION_1_6) == JNI_OK ? static_cast<JNIEnv*>(env) : nullptr;
}

inline void* end_soon(void* code) {
    sleep(3);
    _exit(static_cast<int>(reinterpret_cast<intptr_t>(code)));
}

} // namespace detail

// Closes the game's window and ends the process. Never returns.
[[noreturn]] inline void leave(int code) {
    close_game::leave(
        [code] {
            pthread_t thread;
            void* arg = reinterpret_cast<void*>(static_cast<intptr_t>(code));
            return pthread_create(&thread, nullptr, detail::end_soon, arg) == 0;
        },
        [] { LOGW("redux: closed tasks: %d", close_game::close_tasks(detail::this_env())); },
        [code] { _exit(code); });
    _exit(code);
}

} // namespace leave_game
