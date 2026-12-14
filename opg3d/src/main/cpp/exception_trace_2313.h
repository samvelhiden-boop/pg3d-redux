#pragma once

#include <pthread.h>
#include <shadowhook.h>

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "elf_sym.h"
#include "il2cpp.h"
#include "log.h"

// The game swallows managed exceptions without a log line. invoke() runs a managed
// method through il2cpp_runtime_invoke, which catches what it throws, and logs the
// type, the message and the managed stack.
namespace exception_trace_2313 {

using InvokeFn = void* (*)(const void*, void*, void**, void**);
using FormatFn = void (*)(const void*, char*, int);
inline InvokeFn g_invoke = nullptr;
inline FormatFn g_format_stack = nullptr;

inline std::string describe(void* ex) {
    if (ex == nullptr) return "?";
    void* klass = *static_cast<void**>(ex);
    const char* name = klass != nullptr && il2cpp::class_get_name != nullptr
                           ? il2cpp::class_get_name(klass) : nullptr;
    void* message = *reinterpret_cast<void**>(static_cast<char*>(ex) + 0x18);
    std::string out = name != nullptr ? name : "?";
    if (message != nullptr) out += " '" + il2cpp::to_utf8(message, 120) + "'";
    return out;
}

// The null-reference thrower. While invoke() runs on this thread, the libil2cpp
// return addresses on the stack are logged: the managed stack comes back empty.
constexpr uintptr_t kNullThrowRva = 0x12CD940u;
constexpr uintptr_t kTextEnd = 0x649FD24u;
using ThrowFn = void (*)();
inline ThrowFn g_orig_throw = nullptr;
inline uintptr_t g_base = 0;
inline thread_local int g_depth = 0;

__attribute__((noinline)) inline void log_throw() {
    if (g_depth == 0 || g_base == 0u) return;
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return;
    void* low = nullptr;
    size_t size = 0;
    pthread_attr_getstack(&attr, &low, &size);
    pthread_attr_destroy(&attr);
    const uintptr_t high = reinterpret_cast<uintptr_t>(low) + size;
    std::string out;
    auto* word = static_cast<uintptr_t*>(__builtin_frame_address(0));
    int hits = 0;
    for (int i = 0; i < 2048 && hits < 14; ++i, ++word) {
        if (reinterpret_cast<uintptr_t>(word + 1) > high) break;
        const uintptr_t value = *word & 0x0000FFFFFFFFFFFFull;
        if (value < g_base + 0x1250000u || value >= g_base + kTextEnd || (value & 3u) != 0u) continue;
        const uint32_t call = *reinterpret_cast<const uint32_t*>(value - 4u);
        if ((call & 0xFC000000u) != 0x94000000u && (call & 0xFFFFFC1Fu) != 0xD63F0000u) continue;
        char text[24];
        std::snprintf(text, sizeof(text), " 0x%" PRIxPTR, value - g_base);
        out += text;
        ++hits;
    }
    LOGW("23.1.3-exception: null reference at%s", out.c_str());
}

__attribute__((noinline)) inline void throw_hook() {
    log_throw();
    [[clang::musttail]] return g_orig_throw();
}

// Calls a managed method through il2cpp_runtime_invoke, which catches what the
// method throws. A hooked method is entered again through its hook: the caller
// keeps its own guard. Returns false when the method threw.
inline bool invoke(const void* info, void* self, void** params, const char* label,
                   void** result = nullptr) {
    void* ex = nullptr;
    ++g_depth;
    void* value = g_invoke(info, self, params, &ex);
    --g_depth;
    if (result != nullptr) *result = value;
    if (ex == nullptr) return true;
    LOGE("23.1.3-exception: %s threw %s; contained", label, describe(ex).c_str());
    if (g_format_stack != nullptr) {
        static char text[4096];
        text[0] = 0;
        g_format_stack(ex, text, static_cast<int>(sizeof(text)) - 1);
        text[sizeof(text) - 1] = 0;
        const std::string stack = text;
        for (size_t at = 0; at < stack.size(); at += 600) {
            LOGE("23.1.3-exception: stack %s", stack.substr(at, 600).c_str());
        }
    }
    return false;
}

inline void install(uintptr_t base) {
    g_base = base;
    void* stub = shadowhook_hook_func_addr(reinterpret_cast<void*>(base + kNullThrowRva),
                                           reinterpret_cast<void*>(&throw_hook),
                                           reinterpret_cast<void**>(&g_orig_throw));
    if (stub == nullptr) {
        LOGW("23.1.3-exception: thrower not hooked, shadowhook error %d", shadowhook_get_errno());
    }
    g_invoke = reinterpret_cast<InvokeFn>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_runtime_invoke"));
    g_format_stack = reinterpret_cast<FormatFn>(
        elfsym::find_symbol("libil2cpp.so", "il2cpp_format_stack_trace"));
    LOGI("23.1.3-exception: invoke=%d stack=%d", g_invoke != nullptr ? 1 : 0,
         g_format_stack != nullptr ? 1 : 0);
}

} // namespace exception_trace_2313
