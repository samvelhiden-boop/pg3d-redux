#pragma once

// -----------------------------------------------------------------------------
// Redux -- ending the game before Unity starts, for good. A process that merely
// exits leaves its activity on the screen, and Android starts it again at once, in
// a loop; whoever then removes a request file would find the game starting by
// itself. So the app's tasks are closed first: after that only the player opens it.
//
// Closing is an extra. Whatever happens in it, the process ends.
// Only JNI here, no Android headers: the PC test runs it in a real Java VM.
// -----------------------------------------------------------------------------

#include <jni.h>

namespace close_game {

// For each task of this app: ActivityManager.AppTask.finishAndRemoveTask(). Returns
// how many were closed, -1 on an error. Leaves no Java exception behind.
inline int close_tasks(JNIEnv* env) {
    if (env == nullptr || env->ExceptionCheck() || env->PushLocalFrame(64) != 0) return -1;
    int closed = -1;
    const auto failed = [env] { return env->ExceptionCheck() == JNI_TRUE; };
    const auto run = [&] {
        const jclass thread = env->FindClass("android/app/ActivityThread");
        if (failed() || thread == nullptr) return;
        const jmethodID current =
            env->GetStaticMethodID(thread, "currentApplication", "()Landroid/app/Application;");
        if (failed() || current == nullptr) return;
        const jobject app = env->CallStaticObjectMethod(thread, current);
        if (failed() || app == nullptr) return;
        const jclass context = env->FindClass("android/content/Context");
        if (failed() || context == nullptr) return;
        const jmethodID service = env->GetMethodID(context, "getSystemService",
                                                   "(Ljava/lang/String;)Ljava/lang/Object;");
        if (failed() || service == nullptr) return;
        const jstring name = env->NewStringUTF("activity");
        if (failed() || name == nullptr) return;
        const jobject manager = env->CallObjectMethod(app, service, name);
        if (failed() || manager == nullptr) return;
        const jclass manager_class = env->FindClass("android/app/ActivityManager");
        if (failed() || manager_class == nullptr) return;
        const jmethodID tasks = env->GetMethodID(manager_class, "getAppTasks", "()Ljava/util/List;");
        if (failed() || tasks == nullptr) return;
        const jobject list = env->CallObjectMethod(manager, tasks);
        if (failed() || list == nullptr) return;
        const jclass list_class = env->FindClass("java/util/List");
        const jmethodID size = failed() ? nullptr : env->GetMethodID(list_class, "size", "()I");
        const jmethodID get =
            failed() ? nullptr : env->GetMethodID(list_class, "get", "(I)Ljava/lang/Object;");
        const jclass task_class =
            failed() ? nullptr : env->FindClass("android/app/ActivityManager$AppTask");
        const jmethodID finish =
            failed() ? nullptr : env->GetMethodID(task_class, "finishAndRemoveTask", "()V");
        if (failed() || size == nullptr || get == nullptr || finish == nullptr) return;
        const jint n = env->CallIntMethod(list, size);
        if (failed()) return;
        int done = 0;
        bool error = false;
        for (jint i = 0; i < n && i < 32; ++i) {
            const jobject task = env->CallObjectMethod(list, get, i);
            if (!failed() && task != nullptr) env->CallVoidMethod(task, finish);
            if (failed()) {
                env->ExceptionClear();  // the other tasks all the same
                error = true;
            } else if (task != nullptr) {
                ++done;
            }
        }
        if (!error) closed = done;
    };
    run();
    if (failed()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return closed;
}

// `guard` arranges that the process ends soon even if `close` hangs, and says whether
// it could; without that nothing is tried. `end` ends the process.
template <typename Guard, typename Close, typename End>
void leave(Guard&& guard, Close&& close, End&& end) {
    if (guard()) close();
    end();
}

} // namespace close_game
