// The app's calls into the native library (Native.java).
#include <android/native_window_jni.h>
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "../audio_out.h"
#include "../build_info.h"
#include "../crash_info.h"
#include "../deep_thread.h"
#include "../game.h"
#include "../input/layout.h"
#include "../live.h"
#include "../platform.h"
#include "../recomp/build_code.h"
#include "../recomp/loader.h"
#include "../runtime.h"
#include "../setup_songs.h"
#include "../vk/vk_window.h"

extern "C" const char superpaperflip_licenses[], superpaperflip_licenses_end[];
int run_place(char* buf, int cap);  // main.cpp

namespace {

std::string jstr(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c;
    env->ReleaseStringUTFChars(s, c);
    return r;
}

std::unique_ptr<game::Game> g_game;  // the player's copy; there is one game in a process
bool g_started = false;

std::mutex g_disc_mutex;
std::shared_ptr<disc::Partition> g_disc;  // the same copy, for the thread that plays the pages' music

std::shared_ptr<disc::Partition> song_disc() {
    const std::scoped_lock lock(g_disc_mutex);
    return g_disc;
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

// ---- the player's copy of the game

// A path, or "fd:" and the number of an open file, which stays open. null: it can be played; else the name of a text.
JNI_FN(jstring, openGame)(JNIEnv* env, jclass, jstring path, jstring language) {
    config::language = jstr(env, language);
    std::string why;
    g_game = game::open(jstr(env, path), why);
    {
        const std::scoped_lock lock(g_disc_mutex);
        g_disc = g_game ? g_game->disc() : nullptr;
    }
    return g_game ? nullptr : env->NewStringUTF(why.c_str());
}

// Is its code compiled for this device?
JNI_FN(jboolean, isPrepared)(JNIEnv*, jclass) {
    return recomp::code_cache_ready(config::code_dir, recomp::code_cache_key(g_game->source(), config::code_dir));
}

// Compiles it; takes minutes. null: done; "": cancelled; else what went wrong.
JNI_FN(jstring, prepare)(JNIEnv* env, jclass) {
    const std::string key = recomp::code_cache_key(g_game->source(), config::code_dir);
    recomp::begin_code_cache(config::code_dir);
    recomp::g_compile_cancel = false;
    std::vector<std::string> objects;
    std::string error = recomp::compile_code(g_game->source(), config::code_dir, objects);
    if (error.empty() && recomp::finish_code_cache(config::code_dir, key, objects, error)) return nullptr;
    LOG("[setup] %s", error.c_str());
    return env->NewStringUTF(recomp::g_compile_cancel ? "" : error.c_str());
}
JNI_FN(jint, prepared)(JNIEnv*, jclass) { return recomp::g_compile_total ? (jint)recomp::g_compile_progress.load() : 0; }  // of 10000
JNI_FN(void, cancelPreparing)(JNIEnv*, jclass) { recomp::g_compile_cancel = true; }

// ---- the pages' music (setup_songs.h)

JNI_FN(jint, songAfter)(JNIEnv*, jclass, jint song) {
    const auto disc = song_disc();
    return disc ? setup_songs::after(*disc, song) : -1;
}
// 0: it cannot be read
JNI_FN(jlong, openSong)(JNIEnv* env, jclass, jint song, jlong at, jlongArray info) {
    auto s = setup_songs::Song::open(song_disc(), song, (uint64_t)std::max<jlong>(at, 0));
    if (!s) return 0;
    const jlong of[] = {s->rate(), (jlong)s->frames()};
    env->SetLongArrayRegion(info, 0, 2, of);
    return (jlong)s.release();
}
JNI_FN(jint, readSong)(JNIEnv* env, jclass, jlong song, jshortArray pairs) {
    int16_t some[2048];
    const int n = ((setup_songs::Song*)song)->read(some, std::min<int>(env->GetArrayLength(pairs), (int)std::size(some)) / 2);
    env->SetShortArrayRegion(pairs, 0, n * 2, some);
    return n;
}
JNI_FN(void, closeSong)(JNIEnv*, jclass, jlong song) { delete (setup_songs::Song*)song; }

// ---- the running game

JNI_FN(void, start)(JNIEnv*, jclass) {
    if (std::exchange(g_started, true)) return;
    pthread_detach(platform::deep_thread([] {
        platform::set_thread_name("boot");
        game::boot(*g_game);
    }));
}
JNI_FN(jint, started)(JNIEnv*, jclass) { return (jint)(live::started() * 10000); }
JNI_FN(jboolean, gameShown)(JNIEnv*, jclass) { return gfx::game_shown(); }
JNI_FN(void, setSurface)(JNIEnv* env, jclass, jobject surface) {
    ANativeWindow* w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    gfx::set_window(w);
    if (w) ANativeWindow_release(w);
}
JNI_FN(void, setPaused)(JNIEnv*, jclass, jboolean on) {
    live::pause(on);
    audio::set_paused(on);
    if (on && g_started) gfx::save_caches();
}
// The game stops for good; a save that is being written is finished.
JNI_FN(void, stop)(JNIEnv*, jclass) {
    if (g_started) g_game->stop();
    log_flush();
}

// the game log's head: the GPU, how long the game has run, and what a crash log says of the app
JNI_FN(jstring, reportInfo)(JNIEnv* env, jclass) {
    char place[64];
    place[run_place(place, sizeof place)] = 0;
    const bool gpu = *gfx::gpu_name();
    return env->NewStringUTF((std::string("  GPU ") + (gpu ? gfx::gpu_name() : "(renderer not started)") + ", driver " + (gpu ? gfx::driver_info() : "-") +
                              "\n  " + place + "\n" + crash_info::text()).c_str());
}

// ---- what the player does; the tables of input/layout.h say what it means

JNI_FN(void, setPad)(JNIEnv*, jclass, jint buttons, jfloat lx, jfloat ly, jfloat rx, jfloat ry) { live::controls().pad({(uint32_t)buttons, lx, ly, rx, ry}); }
JNI_FN(void, setTouchButtons)(JNIEnv*, jclass, jint held) {
    input::Action all;
    for (size_t i = 0; i < std::size(input::kTouchLayout); i++)
        if (held >> i & 1) all.buttons |= input::kTouchLayout[i].action.buttons, all.shake |= input::kTouchLayout[i].action.shake;
    live::controls().keys(all.buttons, all.shake);
}
JNI_FN(void, setPointer)(JNIEnv*, jclass, jboolean down, jfloat x, jfloat y) { live::point(down, x, y); }
JNI_FN(void, setMotion)(JNIEnv* env, jclass, jfloatArray turning, jfloatArray acceleration, jfloat seconds) {
    float t[3], a[3];
    env->GetFloatArrayRegion(turning, 0, 3, t);
    env->GetFloatArrayRegion(acceleration, 0, 3, a);
    if (!env->ExceptionCheck()) live::controls().motion(t, a, seconds);
}
JNI_FN(void, noMotion)(JNIEnv*, jclass) { live::controls().no_motion(); }

// x, y and radius of each button on the screen, and what is written on it
JNI_FN(jfloatArray, touchPlaces)(JNIEnv* env, jclass) {
    std::vector<jfloat> all;
    for (const auto& b : input::kTouchLayout) all.insert(all.end(), {b.x, b.y, b.radius});
    jfloatArray a = env->NewFloatArray((jsize)all.size());
    if (a) env->SetFloatArrayRegion(a, 0, (jsize)all.size(), all.data());
    return a;
}
JNI_FN(jobjectArray, touchLabels)(JNIEnv* env, jclass) {
    jobjectArray a = env->NewObjectArray((jsize)std::size(input::kTouchLayout), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; a && i < std::size(input::kTouchLayout); i++) env->SetObjectArrayElement(a, (jsize)i, env->NewStringUTF(input::kTouchLayout[i].label));
    return a;
}
