// The app's calls into the native library (Native.java).
#include <android/native_window_jni.h>
#include <jni.h>
#ifdef __aarch64__
#include <adrenotools/driver.h>
#endif
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <utility>
#include <vector>

#include "../art/scene.h"
#include "../audio_out.h"
#include "../backup.h"
#include "../best_settings.h"
#include "../build_info.h"
#include "../crash_info.h"
#include "../deep_thread.h"
#include "../disc/image.h"
#include "../game.h"
#include "../hud/page.h"
#include "../hud/plan.h"
#include "../input/layout.h"
#include "../live.h"
#include "../map_page.h"
#include "../menu_sounds.h"
#include "../platform.h"
#include "../prepare.h"
#include "../redraw/buttons.h"
#include "../redraw/enlarge.h"
#include "../redraw/make_pictures.h"
#include "../runtime.h"
#include "../states.h"
#include "../setup_songs.h"
#include "../system/ios.h"
#include "../system/captions.h"
#include "../system/map_hold.h"
#include "../system/mods.h"
#include "../system/rate.h"
#include "../system/scenes.h"
#include "../system/sound_mixer.h"
#include "../vk/between.h"
#include "../vk/lsfg.h"
#include "../vk/native_window.h"
#include "../vk/vk_record.h"
#include "../vk/vk_window.h"
#include "unpack.h"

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
JavaVM* g_vm = nullptr;
std::atomic<bool> g_stop_open{false};
std::atomic<int> g_checked{0}, g_check{0};  // the number of the check that may run

std::mutex g_disc_mutex;
std::shared_ptr<disc::Partition> g_disc;  // the same copy, for the thread that plays the pages' music

std::shared_ptr<disc::Partition> song_disc() {
    const std::scoped_lock lock(g_disc_mutex);
    return g_disc;
}

// the picture behind the pages, and the one on the device's second screen; only the app's main thread uses them
struct Shown {
    std::unique_ptr<art::Scene> scene;
    std::vector<art::Sprite> sprites;  // of the last drawScene()
    std::vector<art::Corner> corners;
    std::vector<int> left;  // the pictures of a scene that another one has replaced
};
struct {
    std::shared_ptr<disc::Partition> disc;
    std::shared_ptr<art::Studio> studio, second;  // the second screen's: before the game starts the same one
    Shown at[2], bar, front;  // the pages or the menu, the second screen; the head of the progress bar; what flies in front of the pages
    std::shared_ptr<art::Studio> coming;  // with the redrawn pictures, in place of `studio` once its first picture is there
    int number = 0;
} g_page;

Shown& shown(int at) { return at < 2 ? g_page.at[at] : at == 2 ? g_page.bar : g_page.front; }

art::Scene& page_scene(int at) {
    auto& scene = g_page.at[at].scene;
    if (!scene) {
        scene = std::make_unique<art::Scene>(at == 1 ? g_page.second : g_page.studio);
        scene->ready();
    }
    return *scene;
}

jintArray numbers(JNIEnv* env, const std::vector<int>& from) {
    jintArray r = env->NewIntArray((jsize)from.size());
    if (r) env->SetIntArrayRegion(r, 0, (jsize)from.size(), from.data());
    return r;
}

jobjectArray words(JNIEnv* env, const std::vector<std::string>& from) {
    jobjectArray r = env->NewObjectArray((jsize)from.size(), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; r && i < from.size(); i++) {
        jstring s = env->NewStringUTF(from[i].c_str());
        env->SetObjectArrayElement(r, (jsize)i, s);
        env->DeleteLocalRef(s);
    }
    return r;
}

// the error, "1" with a save, the slots of the states, "1" with settings, the files that stay out, the other version of the game
jobjectArray found(JNIEnv* env, const backup::Found& f) {
    const auto list = [](const std::vector<int>& of) {
        std::string s;
        for (const int n : of) s += (s.empty() ? "" : ", ") + std::to_string(n);
        return s;
    };
    return words(env, {f.error, f.parts.save ? "1" : "", list(f.slots), f.parts.settings ? "1" : "", f.left_out(), f.other});
}

// The settings are Android's own file. Only below a call from Java, as every use of backup.h here.
bool take_settings(const std::string& file) {
    JNIEnv* env = nullptr;
    if (!g_vm || g_vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) return false;
    jclass c = env->FindClass("io/github/somecomputerguy/superpaperflip/Native");
    const jmethodID take = c ? env->GetStaticMethodID(c, "takeSettings", "(Ljava/lang/String;)Z") : nullptr;
    jstring name = take ? env->NewStringUTF(file.c_str()) : nullptr;
    const bool taken = name && env->CallStaticBooleanMethod(c, take, name);
    if (env->ExceptionCheck()) return env->ExceptionDescribe(), env->ExceptionClear(), false;
    env->DeleteLocalRef(name), env->DeleteLocalRef(c);
    return taken;
}

void use_folders(JNIEnv* env, const std::string& save, const std::string& states) {
    env->GetJavaVM(&g_vm);
    config::save_dir = save;
    config::states_dir = states;
    backup::use(save, states, "settings.properties", take_settings);
}

// width, height, then the points as Android's colours
jintArray points(JNIEnv* env, const art::Picture& p) {
    std::vector<jint> all{p.w, p.h};
    for (const uint32_t v : p.pixels) all.push_back((jint)((v & 0xFF00FF00) | (v & 0xFF) << 16 | (v >> 16 & 0xFF)));
    jintArray r = env->NewIntArray((jsize)all.size());
    if (r) env->SetIntArrayRegion(r, 0, (jsize)all.size(), all.data());
    return r;
}

}  // namespace

#define JNI_FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_somecomputerguy_superpaperflip_Native_##name

JNI_FN(void, useFolders)(JNIEnv* env, jclass, jstring saveDir, jstring statesDir) { use_folders(env, jstr(env, saveDir), jstr(env, statesDir)); }

// the app's folders, and crash logs from here on ("captures" in the work folder)
JNI_FN(void, init)(JNIEnv* env, jclass, jstring workDir, jstring saveDir, jstring statesDir, jstring cacheDir, jstring codeDir) {
    use_folders(env, jstr(env, saveDir), jstr(env, statesDir));
    config::cache_dir = jstr(env, cacheDir);
    config::code_dir = jstr(env, codeDir);
    for (const std::string& d : {config::cache_dir, config::code_dir}) mkdir(d.c_str(), 0777);
    if (chdir(jstr(env, workDir).c_str()) != 0) LOG("[boot] cannot use the work folder");
    install_crash_handler();
#ifdef __aarch64__
    if (getenv("SUPERPAPERFLIP_REDRAW_DRIVER_DIR"))
        superpaperflip_vulkan = [] {
            return adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, getenv("SUPERPAPERFLIP_REDRAW_HOOK_DIR"), getenv("SUPERPAPERFLIP_REDRAW_DRIVER_DIR"),
                                              getenv("SUPERPAPERFLIP_REDRAW_DRIVER_LIB"), nullptr, nullptr);
        };
#endif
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

// Before openGame() with false; with true, at any time, its unpacking ends soon.
JNI_FN(void, stopOpening)(JNIEnv*, jclass, jboolean on) { g_stop_open = on; }
JNI_FN(jlongArray, unpacked)(JNIEnv* env, jclass) {
    const jlong v[2] = {(jlong)g_unpacking.read.load(), (jlong)g_unpacking.size.load()};
    jlongArray a = env->NewLongArray(2);
    if (a) env->SetLongArrayRegion(a, 0, 2, v);
    return a;
}

// A path, or "fd:" and the number of an open file, which stays open. null: it can be played; else what game::open() says.
JNI_FN(jstring, openGame)(JNIEnv* env, jclass, jstring path, jstring language) {
    config::language = jstr(env, language);
    preparing::allow();
    std::string why;
    g_game = game::open(jstr(env, path), why, nullptr, [] { return g_stop_open.load(); });
    {
        const std::scoped_lock lock(g_disc_mutex);
        g_disc = g_game ? g_game->disc() : nullptr;
    }
    if (g_game) backup::play(g_game->version().substr(0, 4));
    return g_game ? nullptr : env->NewStringUTF(why.c_str());
}

JNI_FN(jstring, changedGame)(JNIEnv* env, jclass) { return env->NewStringUTF(game::changed().c_str()); }
JNI_FN(void, acceptGame)(JNIEnv* env, jclass, jstring program) { game::accept(jstr(env, program)); }
JNI_FN(jboolean, keepSave)(JNIEnv*, jclass) { return backup::keep_save(); }

JNI_FN(jstring, gameVersion)(JNIEnv* env, jclass) { return env->NewStringUTF(g_game ? g_game->version().c_str() : ""); }

// the image that openGame() took out of an archive; null: the file was one itself
JNI_FN(jstring, unpackedGame)(JNIEnv* env, jclass) {
    const std::string& path = g_game->source().path;
    return path.starts_with("fd:") ? nullptr : env->NewStringUTF(path.c_str());
}

// Can the game start (prepare.h)? Are its pictures redrawn, too?
JNI_FN(jboolean, isPrepared)(JNIEnv*, jclass) { return preparing::ready(*g_game); }
JNI_FN(jboolean, isComplete)(JNIEnv*, jclass) { return preparing::complete(*g_game); }

// Makes both; takes minutes. null: the game can start; "": cancelled since openGame(); else what went wrong.
JNI_FN(jstring, prepare)(JNIEnv* env, jclass) {
    const std::string error = preparing::run(*g_game);
    return error.empty() ? nullptr : env->NewStringUTF(preparing::cancelled() ? "" : error.c_str());
}
JNI_FN(jint, prepared)(JNIEnv*, jclass) { return (jint)preparing::done(); }  // of 10000
JNI_FN(jboolean, drawsPictures)(JNIEnv*, jclass) { return preparing::draws(); }  // that is what it is at
JNI_FN(jboolean, tryPicturesAgain)(JNIEnv*, jclass) { return preparing::try_pictures_again(); }
JNI_FN(void, cancelPreparing)(JNIEnv*, jclass) { preparing::cancel(); }

JNI_FN(jint, newCheck)(JNIEnv*, jclass) {
    g_checked = 0;
    return ++g_check;
}
JNI_FN(jobjectArray, checkGame)(JNIEnv* env, jclass, jstring path, jint check) {
    const auto goes_on = [check](uint64_t done, uint64_t all) {
        if (check != g_check) return false;
        g_checked = (int)(done * 100 / std::max<uint64_t>(all, 1));
        return true;
    };
    disc::Checked c;
    if (goes_on(0, 1)) c = disc::check(jstr(env, path), config::cache_dir + "/disc", goes_on);  // opening the file may have taken long
    return words(env, {c.whole ? "1" : "", c.sums ? "1" : "", c.part, c.why});
}
JNI_FN(jint, checked)(JNIEnv*, jclass) { return g_checked; }
JNI_FN(void, stopCheck)(JNIEnv*, jclass) { ++g_check; }

// ---- backups (backup.h)

JNI_FN(jstring, finishRestore)(JNIEnv* env, jclass) { return env->NewStringUTF(backup::finish().c_str()); }
JNI_FN(jint, backupThere)(JNIEnv*, jclass) {
    const backup::Parts p = backup::there();
    return (p.save ? 1 : 0) | (p.states ? 2 : 0);
}
JNI_FN(jlong, backupStatesSize)(JNIEnv*, jclass) { return (jlong)backup::states_size(); }
JNI_FN(jstring, backupWrite)(JNIEnv* env, jclass, jint file, jint parts, jstring settings) {
    return env->NewStringUTF(backup::write(file, {(parts & 1) != 0, (parts & 2) != 0, settings != nullptr}, jstr(env, settings)).c_str());
}
JNI_FN(jstring, backupWriteTo)(JNIEnv* env, jclass, jstring file, jint parts, jstring settings, jstring note) {
    return env->NewStringUTF(backup::write_to(jstr(env, file), {(parts & 1) != 0, (parts & 2) != 0, settings != nullptr}, jstr(env, settings), jstr(env, note)).c_str());
}
JNI_FN(void, backupRemoveUnfinished)(JNIEnv* env, jclass, jstring note) { backup::remove_unfinished(jstr(env, note)); }
JNI_FN(jboolean, backupHasRoom)(JNIEnv*, jclass, jint file, jlong size) { return backup::has_room(file, (uint64_t)size); }
JNI_FN(jboolean, backupCopyOver)(JNIEnv*, jclass, jint whole, jint file) { return backup::copy_over(whole, file); }
// The looks have rising numbers: whoever gives one up has given up those before it, too.
static std::atomic<jint> g_given_up{0};
JNI_FN(void, backupStop)(JNIEnv*, jclass, jint look) { g_given_up = look; }
static backup::Stopped given_up(jint look) { return [look] { return look <= g_given_up; }; }
JNI_FN(jobjectArray, backupRead)(JNIEnv* env, jclass, jobjectArray names, jintArray fds, jint look) {
    std::vector<jint> open((size_t)env->GetArrayLength(fds));
    env->GetIntArrayRegion(fds, 0, (jsize)open.size(), open.data());
    std::vector<backup::File> files;
    for (size_t i = 0; i < open.size(); i++) files.push_back({jstr(env, (jstring)env->GetObjectArrayElement(names, (jsize)i)), open[i]});
    return found(env, backup::read(files, given_up(look)));
}
JNI_FN(jobjectArray, backupReadFolder)(JNIEnv* env, jclass, jstring folder, jint look) { return found(env, backup::read_folder(jstr(env, folder), given_up(look))); }
JNI_FN(jobjectArray, backupReadKept)(JNIEnv* env, jclass, jstring id) { return found(env, backup::read_kept(jstr(env, id))); }
JNI_FN(jobjectArray, backupRestore)(JNIEnv* env, jclass, jint parts, jstring settings) {
    std::vector<std::string> all;
    const std::string error = backup::restore({(parts & 1) != 0, (parts & 2) != 0, settings != nullptr}, jstr(env, settings), all);
    all.insert(all.begin(), error);
    return words(env, all);
}
JNI_FN(jstring, backupSettle)(JNIEnv* env, jclass) { return env->NewStringUTF(backup::settle().c_str()); }
JNI_FN(void, backupForget)(JNIEnv*, jclass) { backup::forget(); }
JNI_FN(jobjectArray, backupKept)(JNIEnv* env, jclass) {
    std::vector<std::string> all;
    for (const backup::Kept& k : backup::kept()) {
        std::string files;
        for (const auto& f : k.files) files += (files.empty() ? "" : " ") + std::to_string(f.file) + ":" + std::to_string(f.look.level) + ":" + std::to_string(f.look.minutes);
        all.insert(all.end(), {k.id, std::to_string(k.saved), k.whole ? "1" : "", files});
    }
    return words(env, all);
}

JNI_FN(jint, freeFile)(JNIEnv*, jclass) { return backup::free_file(); }

// ---- the pages' music (setup_songs.h)

JNI_FN(jint, songAfter)(JNIEnv*, jclass, jint song) {
    const auto disc = song_disc();
    return disc ? setup_songs::after(*disc, song) : -1;
}
JNI_FN(jint, songStep)(JNIEnv*, jclass, jint song, jboolean forward, jlong played) {
    const auto disc = song_disc();
    return disc ? setup_songs::step(*disc, song, forward, (uint64_t)std::max<jlong>(played, 0)) : -1;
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

// a sound of the game's menu as a WAV file (menu_sounds.h); empty: there is none
JNI_FN(jbyteArray, menuSound)(JNIEnv* env, jclass, jint which) {
    const auto disc = song_disc();
    const std::vector<uint8_t> wav = disc ? menu_sounds::wav(*disc, which) : std::vector<uint8_t>();
    jbyteArray r = env->NewByteArray((jsize)wav.size());
    if (r) env->SetByteArrayRegion(r, 0, (jsize)wav.size(), (const jbyte*)wav.data());
    return r;
}

// ---- the pages' picture (art/scene.h)

static art::Larger larger() { return g_game ? redraw::larger(config::pictures_file(), g_game->version()) : art::Larger(); }

static void look_at_disc() {
    std::shared_ptr<disc::Partition> disc = song_disc();
    if (disc == g_page.disc) return;
    for (Shown* s : {&g_page.at[0], &g_page.at[1], &g_page.bar, &g_page.front}) *s = {};
    g_page.studio = g_page.second = g_page.coming = nullptr;
    g_page.disc = std::move(disc);
}
// Closes the scene of `at`. Returns the pictures that only it and its studio had.
static std::vector<int> leave(int at, const std::shared_ptr<art::Studio>& its, const std::shared_ptr<art::Studio>& other) {
    std::vector<int> gone = std::move(g_page.at[at].left);
    if (auto& scene = g_page.at[at].scene) {
        scene->leave();
        const std::vector<int> more = scene->gone();
        gone.insert(gone.end(), more.begin(), more.end());
    }
    g_page.at[at] = {};
    if (its && its != other) {
        const std::vector<int> more = its->shared();
        gone.insert(gone.end(), more.begin(), more.end());
    }
    return gone;
}
// Its number, another one for every game that is opened; 0: there is none, or not yet. All others only while it is not 0.
JNI_FN(jint, scene)(JNIEnv*, jclass) {
    look_at_disc();
    if (g_page.disc && !g_page.studio) {
        g_page.studio = art::Studio::open(g_page.disc, config::cache_dir + "/pages", g_started ? art::Studio::For::Menu : art::Studio::For::Pages, larger());
        g_page.number++;
    }
    if (!g_started && g_page.coming && g_page.coming->backdrop()) {
        for (Shown* s : {&g_page.at[0], &g_page.at[1], &g_page.bar, &g_page.front}) *s = {};
        if (g_page.second) g_page.second = g_page.coming;
        g_page.studio = std::move(g_page.coming);
        g_page.number++;
    }
    return g_page.studio && g_page.studio->backdrop() ? g_page.number : 0;
}
// The pictures were redrawn meanwhile: the pages show them, too.
JNI_FN(void, picturesDone)(JNIEnv*, jclass) {
    if (g_started || !g_page.studio || g_page.studio->redrawn()) return;
    if (art::Larger now = larger()) g_page.coming = art::Studio::open(g_page.disc, config::cache_dir + "/pages", art::Studio::For::Pages, std::move(now));
}
// the same for the second screen, which has Pixls and hearts while the menu of the running game has its own few figures
JNI_FN(jboolean, secondScene)(JNIEnv* env, jclass self) {
    if (!g_started) Java_io_github_somecomputerguy_superpaperflip_Native_scene(env, self);
    else look_at_disc();
    if (g_started && g_page.second && g_page.coming && g_page.coming->backdrop()) {
        const auto before = std::exchange(g_page.second, std::move(g_page.coming));
        g_page.at[1].left = leave(1, before, g_page.studio);
    }
    if (g_page.disc && !g_page.second) g_page.second = g_started ? art::Studio::open(g_page.disc, config::cache_dir + "/pages", art::Studio::For::Calm, larger()) : g_page.studio;
    return g_page.second && g_page.second->backdrop();
}
JNI_FN(jboolean, sceneFailed)(JNIEnv*, jclass) { return g_page.studio && g_page.studio->failed(); }  // there will be none
// `taken`: x, y, width, height of each button in a corner and of what else covers the page. Returns where the card's top belongs.
JNI_FN(jfloat, placeScene)(JNIEnv* env, jclass, jfloat w, jfloat h, jfloat side, jfloatArray taken, jfloat cardWide, jfloat cardTall) {
    std::vector<art::Place> all((size_t)env->GetArrayLength(taken) / 4);
    env->GetFloatArrayRegion(taken, 0, (jsize)all.size() * 4, (jfloat*)all.data());
    art::Scene& scene = page_scene(0);
    scene.place(w, h, side, all, cardWide, cardTall);
    return scene.card_top();
}
// In place of placeScene(), behind the menu. `places`: x, y, width, height of its card, then of the room between the buttons below, and the least gap there.
JNI_FN(void, placeMenuScene)(JNIEnv* env, jclass, jfloat w, jfloat h, jfloatArray places) {
    jfloat p[9];
    env->GetFloatArrayRegion(places, 0, 9, p);
    page_scene(0).place_menu(w, h, {p[0], p[1], p[2], p[3]}, {p[4], p[5], p[6], p[7]}, p[8]);
}
JNI_FN(void, changeMenuScene)(JNIEnv*, jclass) { page_scene(0).change_menu(); }  // others stand there and look in
// `at`, here and below: 0 the pages and the menu, 1 the second screen.
// Ten numbers for each sprite: its picture, the x and y of its middle, width, height, degrees, alpha; or its first corner and how
// many it has, and 1 if its light is added. Returns how many sprites.
static jint tell(JNIEnv* env, const std::vector<art::Sprite>& sprites, jfloatArray to) {
    const int n = std::min((int)sprites.size(), env->GetArrayLength(to) / 10);
    for (int i = 0; i < n; i++) {
        const art::Sprite& s = sprites[(size_t)i];
        const jfloat of[] = {(float)s.picture->id, s.x, s.y, s.w, s.h, s.degrees, s.alpha, (float)s.from, (float)s.count, s.adds ? 1.0f : 0.0f};
        env->SetFloatArrayRegion(to, i * 10, 10, of);
    }
    return n;
}
JNI_FN(jint, drawScene)(JNIEnv* env, jclass, jint at, jfloat seconds, jfloatArray to) {
    Shown& s = g_page.at[at];
    page_scene(at).draw(seconds, s.sprites, s.corners);
    return tell(env, s.sprites, to);
}
// what flies in front of the pages, at the time of the last drawScene()
JNI_FN(jint, drawFront)(JNIEnv* env, jclass, jfloatArray to) {
    Shown& s = g_page.front;
    page_scene(0).front(s.sprites, s.corners);
    return tell(env, s.sprites, to);
}
// Dashell; 0: this disc has other files
JNI_FN(jint, drawDash)(JNIEnv* env, jclass, jfloat seconds, jfloat x, jfloat y, jfloat wide, jfloatArray to) {
    Shown& s = g_page.bar;
    if (!page_scene(0).has_dash()) return 0;
    page_scene(0).dash(seconds, x, y, wide, s.sprites, s.corners);
    return tell(env, s.sprites, to);
}
// All corners of the last drawScene(), or with `at` 2 of drawDash(), 3 of drawFront(): two numbers each for the place and for the pixel of the picture, and the colour.
JNI_FN(void, sceneCorners)(JNIEnv* env, jclass, jint at, jfloatArray places, jfloatArray parts, jintArray colours) {
    const std::vector<art::Corner>& all = shown(at).corners;
    if (env->GetArrayLength(colours) < (jsize)all.size() || env->GetArrayLength(places) < 2 * (jsize)all.size() || env->GetArrayLength(parts) < 2 * (jsize)all.size()) return;
    auto* const to = (jfloat*)env->GetPrimitiveArrayCritical(places, nullptr);
    auto* const part = (jfloat*)env->GetPrimitiveArrayCritical(parts, nullptr);
    auto* const colour = (jint*)env->GetPrimitiveArrayCritical(colours, nullptr);
    for (size_t i = 0; i < all.size() && to && part && colour; i++) {
        const art::Corner& c = all[i];
        to[2 * i] = c.x, to[2 * i + 1] = c.y;
        part[2 * i] = c.u, part[2 * i + 1] = c.v;
        colour[i] = (jint)((c.colour & 0xFF00FF00) | (c.colour & 0xFF) << 16 | (c.colour >> 16 & 0xFF));
    }
    if (colour) env->ReleasePrimitiveArrayCritical(colours, colour, 0);
    if (part) env->ReleasePrimitiveArrayCritical(parts, part, 0);
    if (to) env->ReleasePrimitiveArrayCritical(places, to, 0);
}
// the picture of a sprite of the last drawScene(), or with `at` 2 of drawDash(), 3 of drawFront()
JNI_FN(jintArray, scenePicture)(JNIEnv* env, jclass, jint at, jint sprite) { return points(env, *shown(at).sprites.at((size_t)sprite).picture); }
// the game's red X; its width is 0 if there is none
JNI_FN(jintArray, sceneCross)(JNIEnv* env, jclass) { return points(env, g_page.studio->backdrop()->cross); }
// the pictures that are not needed any more
JNI_FN(jintArray, sceneGone)(JNIEnv* env, jclass, jint at) {
    std::vector<int> gone = page_scene(at).gone();
    for (const int id : std::exchange(g_page.at[at].left, {})) gone.push_back(id);
    return numbers(env, gone);
}
// Nobody sees it any more. Returns the pictures that only it had, or null: nobody else shows the game either, all of them go.
JNI_FN(jintArray, closeScene)(JNIEnv* env, jclass, jint at) {
    const std::shared_ptr<art::Studio> its = std::move(at == 1 ? g_page.second : g_page.studio), other = at == 1 ? g_page.studio : g_page.second;
    const std::vector<int> gone = leave(at, its, other);
    if (!g_page.studio && !g_page.second) g_page.coming = nullptr;  // nobody waits for it: it would go on drawing beside the game
    if (!g_page.at[1 - at].scene) return nullptr;
    return numbers(env, gone);
}

// ---- what the second screen shows

// the app's main thread
static hud::Device g_screens;
static struct {
    hud::Plan plan;
    hud::State state;
    std::shared_ptr<const hud::Live> live;
    std::unique_ptr<hud::LevelPage> page;
    const std::vector<hud::Piece>* pieces = nullptr;
    hud::Choices choices;
    map_page::Over over;
    bool over_open = false;
    std::atomic<bool> disc_back{false};  // what could not be read meanwhile is asked for again, by a new page
} g_second;
JNI_FN(void, placeSecondScene)(JNIEnv*, jclass, jfloat w, jfloat h) {
    if (g_second.plan.page == hud::Page::Dark) page_scene(1).place_dark(w, h);
    else if (g_second.plan.page == hud::Page::Files) page_scene(1).place_files(w, h);
    else page_scene(1).place_alone(w, h, g_started);
}
// Its pictures are read beside the game, which takes seconds: it is made in the black of the game's start, or anew when a lost disc is back.
void level_page() {
    if (g_second.page) return;
    g_second.page = map_page::make(g_game->disc(), larger(), g_second.choices);
}
static void drop_page() {
    g_second.pieces = nullptr;
    if (g_second.page) std::thread([old = std::move(g_second.page)] {}).detach();
}
static bool disc_came_back() {
    if (!g_second.disc_back.exchange(false)) return false;
    if (g_second.page) drop_page(), level_page();
    return true;
}
// The shapes of the game's fades. The app's main thread draws them and must not wait for the disc.
static struct Fades {
    enum State { None, Reading, There, Failed };  // Failed: until the disc is back
    std::atomic<State> state{None};
    std::atomic<bool> again{false};  // the disc is back: a read from before that fails now is tried once more
    std::array<art::Picture, 3> shapes;
    void read(std::shared_ptr<disc::Partition> disc) {
        if (state != None) return;
        state = Reading;
        std::thread([this, disc = std::move(disc)] {
            static constexpr std::array<uint32_t, 3> kWhich = {0, 2, 1};  // in the file, for hud::Fade::Shape from kMario on
            std::vector<uint8_t> file;
            bool good = disc->file("sptexture.tpl", file);
            for (size_t i = 0; good && i < shapes.size(); i++) {
                good = art::picture(art::Bytes(file), kWhich[i], shapes[i]);
                for (uint32_t& v : shapes[i].pixels) v = (v & 0xFF) * 0x01010101;  // as a bitmap has it: multiplied
            }
            state = good ? There : Failed;
            look_again();
        }).detach();
    }
    void look_again() { if (state == Failed && again.exchange(false)) state = None; }
} g_fades;
JNI_FN(jint, secondPage)(JNIEnv* env, jclass, jboolean there, jboolean dark, jboolean on_tv, jboolean front, jboolean menu, jfloat seconds, jfloatArray look) {
    hud::Plan& plan = g_second.plan;
    hud::Device& d = g_screens;
    if (disc_came_back()) g_fades.again = true, g_fades.look_again();
    d.second = there, d.dark = dark, d.on_tv = on_tv, d.front = front, d.menu = menu, d.game_there = gfx::picture_shared(), d.level_there = !g_second.page || g_second.page->there();
    d.phase = !g_started ? hud::Device::kSetup : gfx::game_shown() ? hud::Device::kPlaying : hud::Device::kStarting;
    d.known = hud::connected();
    hud::watch(hud::reads(d) || g_second.over_open);
    const hud::State& s = g_second.state = hud::shown(g_started ? live::drawn() : 0, &g_second.live);
    plan = hud::next(plan, d, s, seconds);
    gfx::share_picture(plan.wants_game);
    if (g_game && hud::reads(d) && d.phase == hud::Device::kPlaying && !live::disc_lost()) g_fades.read(g_game->disc());
    if (g_game && hud::reads(d) && d.phase == hud::Device::kPlaying && d.known && d.level_page && plan.black >= 1) level_page();
    const hud::Fade& f = plan.fade;
    const jfloat is[] = {plan.plain, plan.dim, (jfloat)f.shape, f.closed, f.x, f.y, (jfloat)f.colour, (jfloat)s.files_ground[0], (jfloat)s.files_ground[1]};
    env->SetFloatArrayRegion(look, 0, (jsize)std::size(is), is);
    return (jint)plan.page;
}
// The game's picture for a shape of its fades (hud::Fade): white, and clear where the room is still seen. Null: it isn't there (yet).
JNI_FN(jobject, fadeShape)(JNIEnv* env, jclass, jint shape, jintArray size) {
    if (g_fades.state != Fades::There || shape < 1 || shape > (jint)g_fades.shapes.size()) return nullptr;
    art::Picture& p = g_fades.shapes[(size_t)shape - 1];
    const jint is[] = {p.w, p.h};
    env->SetIntArrayRegion(size, 0, 2, is);
    return env->NewDirectByteBuffer(p.pixels.data(), (jlong)(p.pixels.size() * 4));
}
// What is on the level's page, after secondPage(). In `to` for each piece the numbers of hud::Piece in their order; if they don't fit, how many pieces there are and nothing in it.
static jint give_pieces(JNIEnv* env, const std::vector<hud::Piece>& all, jfloatArray to) {
    g_second.pieces = &all;
    std::vector<jfloat> out;
    for (const hud::Piece& p : all) out.insert(out.end(), {(jfloat)p.kind, p.x, p.y, p.w, p.h, p.alpha, (jfloat)p.colour, (jfloat)p.which, p.size, (jfloat)p.align, (jfloat)p.count});
    if ((jsize)out.size() <= env->GetArrayLength(to)) env->SetFloatArrayRegion(to, 0, (jsize)out.size(), out.data());
    return (jint)all.size();
}
JNI_FN(jint, secondPieces)(JNIEnv* env, jclass, jint w, jint h, jfloat seconds, jfloatArray to) {
    if (!g_game || !g_started || (!g_screens.level_page && !map_hold::on())) return 0;
    level_page();
    return give_pieces(env, g_second.page->show(g_second.plan, g_second.state, g_second.live, (float)w, (float)h, seconds), to);
}
JNI_FN(jint, overPieces)(JNIEnv* env, jclass, jint w, jint h, jfloat seconds, jfloatArray to) {
    if (!g_second.page) return 0;
    return give_pieces(env, g_second.over.show(*g_second.page, (float)w, (float)h, seconds), to);
}
JNI_FN(void, overPage)(JNIEnv* env, jclass, jboolean open, jfloat seconds, jfloatArray look) {
    g_second.over_open = open;
    hud::watch(hud::reads(g_screens) || open);
    if (open && disc_came_back()) g_fades.again = true, g_fades.look_again();
    std::shared_ptr<const hud::Live> live;
    const hud::State state = open ? hud::shown(live::drawn(), &live) : hud::State{};
    g_second.over.step(open, g_second.page && g_second.page->there(), state, std::move(live), seconds);
    const jfloat is[] = {g_second.over.ground(), g_second.over.page()};
    env->SetFloatArrayRegion(look, 0, (jsize)std::size(is), is);
}
// The picture of a piece of the last secondPieces(), as a bitmap has it; it is there until the next one.
JNI_FN(jobject, secondPicture)(JNIEnv* env, jclass, jint piece, jintArray size) {
    const hud::Image& i = *g_second.pieces->at((size_t)piece).image;
    const jint is[] = {i.w, i.h};
    env->SetIntArrayRegion(size, 0, 2, is);
    return env->NewDirectByteBuffer((void*)i.pixels.data(), (jlong)i.pixels.size());
}
JNI_FN(jstring, secondText)(JNIEnv* env, jclass, jint which) { return env->NewStringUTF(g_second.page ? g_second.page->text(which).c_str() : ""); }
// What is read aloud of the last secondPieces(): for each the numbers of hud::Spoken in their order. Returns how many there are; none is in `to` if they don't fit.
JNI_FN(jint, secondSpoken)(JNIEnv* env, jclass, jfloatArray to) {
    if (!g_second.page) return 0;
    std::vector<jfloat> out;
    const std::vector<hud::Spoken> all = g_second.page->spoken();
    for (const hud::Spoken& p : all) out.insert(out.end(), {(jfloat)p.id, p.x, p.y, p.w, p.h, p.word == hud::Word::None ? -1.0f : (jfloat)p.word, (jfloat)p.text, (jfloat)p.state, (jfloat)p.taps});
    if ((jsize)out.size() <= env->GetArrayLength(to)) env->SetFloatArrayRegion(to, 0, (jsize)out.size(), out.data());
    return (jint)all.size();
}
// A finger on the level's page (hud::Finger). Returns what the app has to do for it: the sound of its menus (hud::Order::Sound), 16 to open or close its own menu, 32 to keep what is from bit 8 on: "page_filters".
static jint order_done(const hud::Order& order) {
    map_page::carry_out(order);
    if (order.what == hud::Order::Filters) g_second.choices.hidden = (uint32_t)order.value;
    return order.sound | (order.what == hud::Order::OwnMenu ? 16 : 0) | (order.what == hud::Order::Filters ? 32 | order.value << 8 : 0);
}
JNI_FN(jint, secondTouch)(JNIEnv*, jclass, jint what, jfloat x, jfloat y, jint fingers, jfloat apart) { return g_second.page ? order_done(g_second.page->touch((hud::Finger)what, x, y, fingers, apart)) : 0; }
JNI_FN(jint, steerPage)(JNIEnv*, jclass, jint keys, jfloat x, jfloat y, jfloat zoom, jfloat seconds) { return g_second.page ? order_done(g_second.page->steer({(uint32_t)keys, x, y, zoom}, seconds)) : 0; }
JNI_FN(void, handPage)(JNIEnv* env, jclass, jboolean on, jobjectArray marks) {
    if (!g_second.page) return;
    std::string is[8];
    for (jsize i = 0; i < (jsize)std::size(is) && i < env->GetArrayLength(marks); i++) is[i] = jstr(env, (jstring)env->GetObjectArrayElement(marks, i));
    g_second.page->hand(on, {is[0], is[1], is[2], is[3], is[4], is[5], is[6], is[7]});
}
JNI_FN(void, askMap)(JNIEnv*, jclass, jboolean open) {
    if (!open) return map_hold::close();
    if (!g_game || !g_started || !hud::connected()) return;
    level_page();
    map_hold::open();
}
JNI_FN(jboolean, mapOpen)(JNIEnv*, jclass) { return map_hold::is_open(); }
JNI_FN(jboolean, mapAsked)(JNIEnv*, jclass) { return map_hold::wanted(); }
JNI_FN(void, secondWheel)(JNIEnv*, jclass, jfloat steps, jfloat x, jfloat y) {
    if (g_second.page) g_second.page->wheel(steps, x, y);
}

// ---- the running game

JNI_FN(void, start)(JNIEnv*, jclass) {
    if (std::exchange(g_started, true)) return;
    watch_driver();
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
    live::look_again();
    if (w) ANativeWindow_release(w);
}
JNI_FN(void, setSecondSurface)(JNIEnv* env, jclass, jobject surface) {
    ANativeWindow* w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    gfx::set_drc_window(w);
    live::look_again();
    if (w) ANativeWindow_release(w);
}
JNI_FN(void, setPaused)(JNIEnv*, jclass, jboolean on) {
    live::pause(on);
    audio::set_paused(on);
}
JNI_FN(void, saveCaches)(JNIEnv*, jclass) {
    if (g_started) gfx::save_caches(std::chrono::seconds(1));
}
// save states: states.h
JNI_FN(void, saveState)(JNIEnv*, jclass, jint slot) { states::save(slot); }
JNI_FN(void, loadState)(JNIEnv*, jclass, jint slot, jboolean keep) { states::load(slot, keep); }
JNI_FN(jboolean, removeState)(JNIEnv*, jclass, jint slot) { return states::remove(slot); }
JNI_FN(jobjectArray, stateInfo)(JNIEnv* env, jclass, jint slot) {
    const states::Slot s = states::slot(slot);
    const std::string all[] = {s.used ? "1" : "", s.compatible ? "1" : "", std::to_string(s.created), s.place, s.picture};
    jobjectArray out = env->NewObjectArray((jsize)std::size(all), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < std::size(all); i++) {
        jstring t = env->NewStringUTF(all[i].c_str());
        env->SetObjectArrayElement(out, (jsize)i, t);
        env->DeleteLocalRef(t);
    }
    return out;
}
JNI_FN(jint, savesNotWritten)(JNIEnv*, jclass) { return (jint)console::nand::not_kept(); }
JNI_FN(jintArray, stateResult)(JNIEnv* env, jclass) {
    const states::Last r = states::last_result();
    const jint all[] = {(jint)r.number, r.slot, (jint)r.result};
    jintArray out = env->NewIntArray(3);
    env->SetIntArrayRegion(out, 0, 3, all);
    return out;
}
JNI_FN(jobjectArray, bestOptions)(JNIEnv* env, jclass) {
    const std::vector<std::string>& all = best_settings::options();
    jobjectArray out = env->NewObjectArray((jsize)all.size(), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; out && i < all.size(); i++) env->SetObjectArrayElement(out, (jsize)i, env->NewStringUTF(all[i].c_str()));
    return out;
}
JNI_FN(jboolean, bestStart)(JNIEnv* env, jclass, jintArray now) {
    const std::vector<std::string>& all = best_settings::options();
    std::vector<jint> v((size_t)env->GetArrayLength(now));
    env->GetIntArrayRegion(now, 0, (jsize)v.size(), v.data());
    best_settings::Values values;
    for (size_t i = 0; i < std::min(v.size(), all.size()); i++) values[all[i]] = v[i];
    return best_settings::start(values);
}
JNI_FN(void, bestStop)(JNIEnv*, jclass) { best_settings::cancel(); }
JNI_FN(jintArray, bestReport)(JNIEnv* env, jclass) {
    const best_settings::Report r = best_settings::report();
    std::vector<int> v = {(int)r.state, r.percent, r.left, r.memory};
    for (const std::string& o : best_settings::options()) {
        const auto it = r.values.find(o);
        v.push_back(it == r.values.end() ? INT32_MIN : it->second);
    }
    return numbers(env, v);
}
JNI_FN(jboolean, moreThan60Possible)(JNIEnv*, jclass) { return rate::possible(); }
JNI_FN(jint, frameRate)(JNIEnv*, jclass) { return live::frame_rate(); }
JNI_FN(jboolean, statesWorking)(JNIEnv*, jclass) { return g_started && states::working(); }
JNI_FN(void, holdStart)(JNIEnv*, jclass, jboolean on) { states::hold_start(on); }
JNI_FN(jboolean, waitsAtStart)(JNIEnv*, jclass) { return states::waits_at_start(); }
JNI_FN(jboolean, readsState)(JNIEnv*, jclass) { return states::reads(); }
JNI_FN(jint, newestState)(JNIEnv*, jclass) { return states::newest(); }
JNI_FN(void, saveOnLeave)(JNIEnv*, jclass) { if (g_started) states::save_on_leave(); }
// the game writes a file now
JNI_FN(jboolean, saving)(JNIEnv*, jclass) { return g_started && live::saving(); }
JNI_FN(jboolean, inRoom)(JNIEnv*, jclass) { return (scenes::state() & scenes::kInRoom) != 0; }
JNI_FN(void, toTitle)(JNIEnv*, jclass) { scenes::to_title(); }
JNI_FN(jboolean, discLost)(JNIEnv*, jclass) { return live::disc_lost(); }
// openGame() for the running game, whose file could not be read any more; it goes on then. null: done; else the name of a text
JNI_FN(jstring, renewGame)(JNIEnv* env, jclass, jstring path) {
    const std::string why = g_game->renew(jstr(env, path));
    if (why.empty()) live::disc_back(), g_second.disc_back = true;
    return why.empty() ? nullptr : env->NewStringUTF(why.c_str());
}
// bits of live::news()
JNI_FN(jint, waitForNews)(JNIEnv*, jclass, jint known) { return (jint)live::wait_for_news((uint32_t)known); }
// ---- the player's settings; the running game takes them on at once

JNI_FN(jobjectArray, items)(JNIEnv* env, jclass) {
    const std::vector<mods::Item> all = mods::items();
    jobjectArray out = env->NewObjectArray((jsize)all.size() * 3, env->FindClass("java/lang/String"), nullptr);
    jsize at = 0;
    for (const mods::Item& i : all)
        for (const std::string& s : {std::to_string(i.number), i.name, std::to_string(i.held)}) {
            jstring t = env->NewStringUTF(s.c_str());
            env->SetObjectArrayElement(out, at++, t);
            env->DeleteLocalRef(t);
        }
    return out;
}
// each: < or > or -, the side it comes from, and its name in the app's texts
JNI_FN(jobjectArray, soundTexts)(JNIEnv* env, jclass) {
    const std::vector<captions::Caption> all = captions::now();
    jobjectArray out = env->NewObjectArray((jsize)all.size(), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < all.size(); i++) env->SetObjectArrayElement(out, (jsize)i, env->NewStringUTF((std::string(1, "<->"[all[i].side + 1]) + all[i].text).c_str()));
    return out;
}
JNI_FN(jboolean, giveItem)(JNIEnv*, jclass, jint number) { return mods::give_item((uint32_t)number); }
JNI_FN(void, setOption)(JNIEnv* env, jclass, jstring name, jint value) {
    const std::string n = jstr(env, name);
    if (n == "lines") live::set_lines(value);
    else if (n == "redrawn") live::set_redrawn(value != 0), preparing::want_pictures(value != 0);
    else if (n == "auto_state") states::set_auto(value);
    else if (n == "memory_left") states::set_memory_left(value);
    else if (n == "memory_threshold") gfx::set_memory_threshold(value);
    else if (n == "dyn_res") gfx::set_dynamic_resolution_min(value ? 0.75f : 0);  // 540 lines
    else if (n == "tv_aspect") gfx::set_tv_aspect(value);
    else if (n == "vsync") gfx::set_vsync(value != 0);
    else if (n == "display_hz") gfx::native_window::g_display_rate = value;
    else if (n == "volume") audio::set_volume(value);
    else if (n == "music_volume") console::set_music_volume(value);
    else if (n == "effects_volume") console::set_effects_volume(value);
    else if (n == "record_thread") gfx::rec::use(value != 0);
    else if (n == "mono") audio::set_mono(value != 0);
    else if (n == "muted") audio::set_muted(value != 0);
    else if (n == "audio_boost_db") audio::set_boost_db(value);
    else if (n == "detailed_log") platform::set_detailed_log(value != 0);
    else if (n == "level_page") {
        g_screens.level_page = value != 0;
        if (!value && !map_hold::on()) drop_page();
    }
    else if (n == "level_map") {
        mods::set_option(n, value);
        if (!value && !g_screens.level_page) drop_page();
    }
    else if (n == "page_spoilers" || n == "page_filters" || n == "page_boss_hp") {
        if (n == "page_spoilers") g_second.choices.spoilers = std::clamp(value, 0, hud::kSpoilers - 1);
        else if (n == "page_boss_hp") g_second.choices.boss_hp = value != 0;
        else g_second.choices.hidden = (uint32_t)value;
        if (g_second.page) g_second.page->choose(g_second.choices);
    }
    else if (!live::set_look(n, value) && !mods::set_option(n, value)) LOG("[settings] there is no %s", n.c_str());
}
JNI_FN(jfloatArray, perfStats)(JNIEnv* env, jclass) {
    float n[gfx::kPerfStats];
    gfx::perf_stats(n);
    jfloatArray out = env->NewFloatArray(gfx::kPerfStats);
    if (out) env->SetFloatArrayRegion(out, 0, gfx::kPerfStats, n);
    return out;
}
JNI_FN(jboolean, dynamicResolutionPossible)(JNIEnv*, jclass) { return gfx::dynamic_resolution_possible(); }
JNI_FN(jboolean, vsyncMatters)(JNIEnv*, jclass) { return gfx::vsync_matters(); }

JNI_FN(jstring, checkFrameGenDll)(JNIEnv* env, jclass, jstring path) {
    const std::string error = gfx::fg::check_dll(jstr(env, path));
    return error.empty() ? nullptr : env->NewStringUTF(error.c_str());
}
JNI_FN(jboolean, frameGenDllTested)(JNIEnv* env, jclass, jstring path) {
    bool tested = false;
    return gfx::fg::check_dll(jstr(env, path), &tested).empty() && tested;
}
JNI_FN(void, setBetween)(JNIEnv*, jclass, jint times) { gfx::between::set(times); }
JNI_FN(jstring, betweenError)(JNIEnv* env, jclass) { return env->NewStringUTF(gfx::between::last_error().c_str()); }
JNI_FN(jstring, tellFrameGenError)(JNIEnv* env, jclass) { return env->NewStringUTF(gfx::fg::tell_error().c_str()); }
JNI_FN(jstring, frameGenError)(JNIEnv* env, jclass) { return env->NewStringUTF(gfx::fg::last_error().c_str()); }
JNI_FN(jboolean, frameGenRiskyGpu)(JNIEnv*, jclass) { return gfx::fg::risky_gpu(); }
JNI_FN(void, setFrameGenRiskAccepted)(JNIEnv*, jclass, jboolean on) { gfx::fg::set_risk_accepted(on); }
JNI_FN(void, applyFrameGen)(JNIEnv* env, jclass, jboolean on, jstring dll, jboolean quality, jfloat flow, jint times, jboolean keepsTexts) {
    gfx::request_frame_generation(on, jstr(env, dll).c_str(), quality, flow, times, keepsTexts);
}

// The game stops for good; a save that is being written is finished, which can take a minute.
JNI_FN(void, stop)(JNIEnv*, jclass) {
    if (g_started) g_game->stop();
}
JNI_FN(void, endProcess)(JNIEnv*, jclass) { end_process(0); }  // at once: a thread may hang in a read of a drive that is gone

// the game log's head: the GPU, how long the game has run, and what a crash log says of the app
JNI_FN(jstring, reportInfo)(JNIEnv* env, jclass) {
    char place[64];
    place[run_place(place, sizeof place)] = 0;
    const bool gpu = *gfx::gpu_name();
    return env->NewStringUTF((std::string("  GPU ") + (gpu ? gfx::gpu_name() : "(renderer not started)") + ", driver " + (gpu ? gfx::driver_info() : "-") +
                              "\n  " + place + "\n" + crash_info::text()).c_str());
}

JNI_FN(jstring, gpuDriver)(JNIEnv* env, jclass) { return env->NewStringUTF(gfx::driver_info()); }
JNI_FN(jstring, gpuName)(JNIEnv* env, jclass) { return env->NewStringUTF(gfx::gpu_name()); }
JNI_FN(jboolean, gpuDriverFailed)(JNIEnv*, jclass) { return gfx::driver_fallback(); }

// ---- what the player does; the tables of input/layout.h say what it means

JNI_FN(void, setPad)(JNIEnv*, jclass, jint buttons, jfloat lx, jfloat ly, jfloat rx, jfloat ry, jboolean oneStick, jboolean keys) {
    live::controls().pad({(uint32_t)buttons, lx, ly, rx, ry, oneStick != 0, keys != 0});
}
JNI_FN(void, setButtonMarks)(JNIEnv* env, jclass, jstring two, jstring one, jstring flip, jint brand) {
    redraw::buttons::use({jstr(env, two), jstr(env, one), jstr(env, flip), redraw::buttons::Brand(brand)});
}
JNI_FN(void, setTouchButtons)(JNIEnv*, jclass, jint held) {
    input::Action all;
    for (size_t i = 0; i < std::size(input::kTouchLayout); i++)
        if (held >> i & 1) all.buttons |= input::kTouchLayout[i].action.buttons, all.shake |= input::kTouchLayout[i].action.shake;
    live::controls().keys(all.buttons, all.shake);
}
JNI_FN(void, setPointer)(JNIEnv*, jclass, jboolean down, jfloat x, jfloat y) { live::point(down, x, y); }
JNI_FN(void, setMotion)(JNIEnv* env, jclass, jfloatArray turning, jfloatArray acceleration, jfloat seconds) {
    float t[3], a[3];
    if (turning) env->GetFloatArrayRegion(turning, 0, 3, t);
    env->GetFloatArrayRegion(acceleration, 0, 3, a);
    if (!env->ExceptionCheck()) live::controls().motion(turning ? t : nullptr, a, seconds);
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
