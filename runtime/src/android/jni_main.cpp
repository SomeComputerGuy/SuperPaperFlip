// The app's calls into the native library (Native.java).
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "../build_info.h"
#include "../crash_info.h"
#include "../runtime.h"

extern "C" const char superpaperflip_licenses[], superpaperflip_licenses_end[];

namespace {

std::string jstr(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c;
    env->ReleaseStringUTFChars(s, c);
    return r;
}

}  // namespace

#define JNI_FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_somecomputerguy_superpaperflip_Native_##name

// the app's folders, and crash logs from here on ("captures" in the work folder)
JNI_FN(void, init)(JNIEnv* env, jclass, jstring workDir, jstring saveDir, jstring cacheDir, jstring codeDir) {
    config::save_dir = jstr(env, saveDir);
    config::cache_dir = jstr(env, cacheDir);
    config::code_dir = jstr(env, codeDir);
    for (const std::string& d : {config::save_dir, config::cache_dir, config::code_dir}) mkdir(d.c_str(), 0777);
    if (chdir(jstr(env, workDir).c_str()) != 0) LOG("[boot] cannot use the work folder");
    install_crash_handler();
}

// the crash log's context from the app ("app": version, device), see crash_info.h
JNI_FN(void, setCrashInfo)(JNIEnv* env, jclass, jstring section, jstring text) {
    crash_info::set(jstr(env, section), jstr(env, text));
}

JNI_FN(jstring, buildCommit)(JNIEnv* env, jclass) { return env->NewStringUTF(build::commit()); }

// the licenses of everything in the APK (assembled by CMakeLists.txt)
JNI_FN(jstring, licenses)(JNIEnv* env, jclass) {
    return env->NewStringUTF(std::string(superpaperflip_licenses, superpaperflip_licenses_end).c_str());
}
