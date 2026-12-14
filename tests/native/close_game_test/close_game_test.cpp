// Runs close_game.h on the PC, in a real Java VM with made-up Android classes.
//
//   javac -d <classes> android/app/*.java android/content/*.java
//   g++ -std=c++17 -O2 -fno-exceptions -Wall -Wextra -I ../../../opg3d/src/main/cpp
//       -I "%JAVA_HOME%/include" -I "%JAVA_HOME%/include/win32" close_game_test.cpp -o t.exe -static
//   t.exe <%JAVA_HOME%/bin/server/jvm.dll> <classes>    (an empty folder: no such classes)

#include "close_game.h"

#include <windows.h>

#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;
#define CHECK(c) (++g_checks, (c) ? 0 : (++g_failed, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

static void test_leave() {
    for (bool guarded : {true, false}) {
        std::string did;
        close_game::leave([&] { did += "g"; return guarded; }, [&] { did += "c"; }, [&] { did += "e"; });
        CHECK(did == (guarded ? "gce" : "ge"));  // the end always comes
    }
}

static void test_modes(JNIEnv* env) {
    const jclass c = env->FindClass("android/app/ActivityThread");
    const jfieldID mode = env->GetStaticFieldID(c, "mode", "Ljava/lang/String;");
    const jfieldID tasks = env->GetStaticFieldID(c, "tasks", "I");
    const jfieldID finished = env->GetStaticFieldID(c, "finished", "I");
    const jfieldID attempts = env->GetStaticFieldID(c, "attempts", "I");
    const struct {
        const char* mode;
        int tasks, result, finished;
    } cases[] = {
        {"", 0, 0, 0},           {"", 1, 1, 1},
        {"", 3, 3, 3},           {"null task", 2, 1, 1},
        {"no app", 1, -1, 0},    {"app throws", 1, -1, 0},
        {"no service", 1, -1, 0}, {"service throws", 1, -1, 0},
        {"no list", 1, -1, 0},   {"tasks throw", 1, -1, 0},
        {"finish throws", 2, -1, 0}, {"one finish throws", 3, -1, 2},
        {"finish error", 2, -1, 0},
    };
    for (int round = 0; round < 200; ++round) {  // also: no references pile up
        for (const auto& t : cases) {
            const jstring text = env->NewStringUTF(t.mode);
            env->SetStaticObjectField(c, mode, text);
            env->DeleteLocalRef(text);
            env->SetStaticIntField(c, tasks, t.tasks);
            env->SetStaticIntField(c, finished, 0);
            env->SetStaticIntField(c, attempts, 0);
            CHECK(close_game::close_tasks(env) == t.result);
            CHECK(!env->ExceptionCheck());
            CHECK(env->GetStaticIntField(c, finished) == t.finished);
        }
    }
    // A Java error that is already there is neither lost nor built upon.
    env->SetStaticIntField(c, attempts, 0);
    env->ThrowNew(env->FindClass("java/lang/RuntimeException"), "before");
    CHECK(close_game::close_tasks(env) == -1);
    CHECK(env->ExceptionCheck());
    env->ExceptionClear();
    CHECK(env->GetStaticIntField(c, attempts) == 0);
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    test_leave();
    CHECK(close_game::close_tasks(nullptr) == -1);
    using Create = jint(JNICALL*)(JavaVM**, void**, void*);
    const HMODULE lib = LoadLibraryA(argv[1]);
    const auto create = lib ? reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(lib, "JNI_CreateJavaVM"))) : nullptr;
    if (create == nullptr) return 2;
    std::string path = std::string("-Djava.class.path=") + argv[2], check = "-Xcheck:jni";
    JavaVMOption options[2] = {};
    options[0].optionString = path.data();
    options[1].optionString = check.data();
    JavaVMInitArgs args = {};
    args.version = JNI_VERSION_1_6;
    args.nOptions = 2;
    args.options = options;
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    if (create(&vm, reinterpret_cast<void**>(&env), &args) != JNI_OK) return 2;
    env->FindClass("android/app/ActivityThread");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        CHECK(close_game::close_tasks(env) == -1);  // not Android at all
        CHECK(!env->ExceptionCheck());
        std::printf("without the classes: ");
    } else {
        test_modes(env);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
