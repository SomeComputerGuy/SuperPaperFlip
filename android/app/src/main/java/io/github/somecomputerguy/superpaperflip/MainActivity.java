package io.github.somecomputerguy.superpaperflip;

import android.Manifest;
import android.app.Activity;
import android.app.Dialog;
import android.app.UiModeManager;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.database.Cursor;
import android.graphics.Insets;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.StateListDrawable;
import android.hardware.display.DisplayManager;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.StatFs;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.system.ErrnoException;
import android.system.Os;
import android.text.TextUtils;
import android.text.util.Linkify;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Callable;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.BiConsumer;
import java.util.function.BooleanSupplier;
import java.util.function.Consumer;

/** The start pages, and the game. */
public final class MainActivity extends Activity implements SurfaceHolder.Callback, InputManager.InputDeviceListener {
    static final int ALLOW_FILES = 2, ALLOW_FOLDERS = 8, PICK_FOLDER = 9;
    private static final int GAME_PAGE = 1;
    static final int WITH = 8;  // above these bits a request says what its answer is for: Android may have ended the app by then
    private static final String TAG = "superpaperflip";
    static final String GAME = "game", GAME_NAME = "game_name", ACCEPTED = "game_accepted";
    private static final long SAVE_WAIT_MS = 15000;
    private static final Set<String> KEPT_ON_RESET = Set.of(GAME, GAME_NAME, ACCEPTED, "crash_seen_ms", "exit_seen_ms");
    private static final int CHOOSE = 1, NOTIFICATIONS = 3, CHOOSE_DRIVER = 4, TV_LINES = 1440, LOW_MEMORY_MB = 4608;
    private static final int PICTURE_RUNS = 3;  // a graphics driver may crash at them: make_pictures.cpp goes on without it
    private static final long COMPILE_SPACE = 150L << 20;
    private static final String[] GAME_FILES = {".rvz", ".wbfs", ".iso", ".wia", ".gcz", ".ciso", ".nfs", ".zip", ".7z", ".rar", ".gz", ".xz", ".bz2",
            ".zst", ".tar", ".tgz"};

    static MainActivity instance;
    private static boolean loaded, playing;
    private static boolean opened, ready, complete;  // the player's copy; whether its code is prepared; its pictures, too, or the player wants to play now
    private static boolean trial;          // see load()
    private static boolean crashOffered, gpuLossDecided;  // once per process
    private static String notPlaced = "";  // why a restored save is not in place, the name of a text
    private static boolean notDeleted;

    private Pads pads;
    private final Handler handler = new Handler(Looper.getMainLooper());
    SharedPreferences prefs;
    private final Motion motion = new Motion(this);
    private TouchView touch;
    private SecondScreen second;
    private TvOutput onTv;
    private DarkCover dark;
    private FrameLayout pagePlace;  // the page of the second screen here: over all while the game is on the TV, or below the game
    private boolean both;  // that
    private Surface ownSurface;
    private boolean resumed;
    boolean tv;
    private int dpi;

    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(AppDensity.wrap(base));
        dpi = getResources().getConfiguration().densityDpi;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        instance = this;
        prefs = getSharedPreferences("settings", MODE_PRIVATE);
        tv = isTv(this);
        applyOrientation();
        pads = new Pads(prefs, this::openOptions, this::shortcut, this::handsChanged, () -> touch.use(false));
        getWindow().setDecorFitsSystemWindows(false);
        second = new SecondScreen(this);  // load() asks it for what is usual here
        load();
        pads.show();
        getSystemService(InputManager.class).registerInputDeviceListener(this, null);
        onTv = new TvOutput(this);
        if (playing) {
            play();
            stillAsks();
        } else {
            checkAndStart();
            if (prefs.contains(GAME) && !WorkService.gameEnds()) PageMotion.await(getWindow().getDecorView());
        }
        jobs.here(this);
    }

    private void load() {
        if (loaded) return;
        loaded = true;
        Backup.forgetOtherDevice(prefs, Settings.Secure.getString(getContentResolver(), Settings.Secure.ANDROID_ID));
        Backup.inUse = prefs;
        CrashLogs.deleteShared(this, prefs);  // shared in an earlier run
        // for tests of the page that shows the preparation: it works in a folder of its own, the prepared code stays
        trial = BuildConfig.DEBUG && getIntent().getBooleanExtra("prepare_apart", false);
        loadLibrary(this, trial);
        SafeStart.on = SafeStart.asked(getIntent());
        CrashLogs.updateInfo(this, prefs);
    }

    private static boolean foldersAsked, foldersReady;  // startFolders() has begun, has ended
    private static boolean foldersWait;  // one of them was not there then

    private record Start(java.util.Properties settings, List<Integer> missing) {}

    /** The player's own folders, before anything uses them or the settings. Those can be in one, too. */
    private void startFolders() {
        foldersAsked = true;
        final Context app = getApplicationContext();
        final boolean own = !Folders.customOnes().isEmpty();  // the app's folders cannot be done without
        jobs.start(R.string.files_reading, own ? SLOW_MS : PAGE_SLOW_MS, () -> {
            final java.util.Properties settings = Folders.ownSettings(app);
            Folders.start(app);
            return new Start(settings, Folders.missing(CrashLogs.work(app)));
        }, (a, start) -> {
            if (start == null) {
                a.foldersGivenUp();
                return;
            }
            if (start.settings != null) Folders.take(a, start.settings);
            if (start.missing.isEmpty()) a.endLastRun();
            else a.foldersMissing(start.missing);
        }, own ? MainActivity::foldersGivenUp : null);
    }

    /** What the last run left to be done with the player's files. Not while one of the folders is not there. */
    private void endLastRun() {
        final Context app = getApplicationContext();
        jobs.start(R.string.files_reading, PAGE_SLOW_MS, () -> {
            notDeleted = !Folders.delete(app);
            placeFolders(app);
            Folders.watchSettings(app);  // before a restore that gives them back
            notPlaced = Native.finishRestore();
            Backup.removeUnfinished(app);
            return true;
        }, (a, done) -> {
            a.useSettings();
            a.checkAndStart();
            a.takeResults();
        }, null);
    }

    private static final List<Consumer<MainActivity>> results = new ArrayList<>();  // of other activities, which came before the folders were ready

    private void takeResults() {
        final List<Consumer<MainActivity>> all = new ArrayList<>(results);
        results.clear();
        for (Consumer<MainActivity> r : all) r.accept(this);
    }

    /** They are all there now: what has used them before does it again. */
    private void useSettings() {
        foldersReady = true;
        setenv("SUPERPAPERFLIP_AUDIO_LOW_LATENCY", prefs.getBoolean("low_latency_audio", false) ? "1" : "0");
        CrashLogs.updateInfo(this, prefs);
        applySettings();
        applyOrientation();
        pads.changed();
        pads.show();
    }

    private void foldersMissing(List<Integer> missing) {
        foldersWait = true;
        final boolean first = !foldersReady;
        if (first) useSettings();
        showFoldersMissing(missing);
        if (first) takeResults();
    }

    /** The player does not wait for them: they count as not there until the app starts again. */
    private void foldersGivenUp() {
        Native.foldersGiveUp();
        foldersMissing(Folders.customOnes());
    }

    /** One of the player's own that is gone is not made again: it may be on a card that is not there. */
    static void placeFolders(Context c) {
        for (int kind : new int[] {Folders.SAVE, Folders.STATES})
            if (!Folders.custom(kind) && !Folders.at(CrashLogs.work(c), kind).isDirectory() && !Folders.at(CrashLogs.work(c), kind).mkdirs()) Log.w(TAG, "no folder for " + kind);
        Native.useFolders(Folders.save(c).getAbsolutePath(), Folders.states(c).getAbsolutePath());
    }

    final FolderPage folderPage = new FolderPage(this);
    Runnable folderMenu = () -> {};

    /** Not started before: settings changed in the game would be lost when the next start completes or undoes the restore. */
    private void showRestoreNotEnded() {
        LinearLayout box = card();
        box.addView(cardText(getText(Backup.text(notPlaced))));
        box.addView(cardButton(R.string.opt_quit, v -> quitApp(), false));
        box.addView(cardButton(R.string.folder_try_again, v -> restartFresh(), true));
        setContentView(bannerScreen(box, null));
    }

    void showFoldersMissing(List<Integer> missing) {
        Log.i(TAG, "folders not there: " + missing + ", allowed " + Folders.allowed());
        LinearLayout box = card();
        TextView t = cardText("");
        t.setText(folderPage.missingText(missing));
        box.addView(t);
        box.addView(cardButton(R.string.opt_quit, v -> quitApp(), false));
        box.addView(cardButton(R.string.folder_usual, v -> folderPage.askStandard(missing), false));
        if (Folders.allowed()) box.addView(cardButton(R.string.folder_try_again, v -> folderPage.tryAgain(), true));
        else box.addView(cardButton(R.string.folder_allow, v -> folderPage.askAccess(), true));
        setContentView(bannerScreen(box, null));
    }

    /** For this process: the one with the pages and the game, or the one of PrepareService. */
    static void loadLibrary(Context c, boolean apart) {
        setenv("SUPERPAPERFLIP_APP_VERSION", BuildConfig.VERSION_NAME);
        if (BuildConfig.DEBUG) setenv("SUPERPAPERFLIP_PERF_LOG", "1");
        // the library reads these once (recomp/build_code.cpp, vk/vk_dynres.cpp)
        if (isTv(c)) setenv("SUPERPAPERFLIP_TV", "1");
        if (CrashLogs.memory(c).totalMem >> 20 < LOW_MEMORY_MB) setenv("SUPERPAPERFLIP_LOW_MEMORY", "1");
        // The phone's own driver for these chips may enlarge the pictures wrongly: that is done with the one of the app, whichever the game uses.
        GpuDrivers.Driver ours = GpuDrivers.supported() ? GpuDrivers.bundled(c) : null;
        if (ours != null && GpuDrivers.prepareHooks(c)) {
            setenv("SUPERPAPERFLIP_REDRAW_DRIVER_DIR", ours.dir.getAbsolutePath() + "/");
            setenv("SUPERPAPERFLIP_REDRAW_DRIVER_LIB", ours.library);
            setenv("SUPERPAPERFLIP_REDRAW_HOOK_DIR", GpuDrivers.hookDir(c).getAbsolutePath() + "/");
        }
        System.loadLibrary("superpaperflip");
        Folders.loadOnce(c);
        File work = CrashLogs.work(c);
        // not in the cache folder: Android empties that when storage runs low, and preparing the code again takes minutes
        File code = new File(c.getNoBackupFilesDir(), "code"), before = new File(c.getCacheDir(), "code");
        if (!code.exists() && before.exists() && !before.renameTo(code)) Log.w(TAG, "the prepared code stays behind");
        if (apart) code = new File(c.getCacheDir(), "code-apart");
        Native.init(work.getAbsolutePath(), Folders.save(c).getAbsolutePath(), Folders.states(c).getAbsolutePath(), new File(c.getCacheDir(), "shaders").getAbsolutePath(),
                code.getAbsolutePath());
    }

    private void applySettings() {
        SafeStart.option("lines", lines());
        applyAspect();
        lossless.apply();
        if (prefs.contains("vsync") || SafeStart.on) SafeStart.option("vsync", prefs.getBoolean("vsync", false) ? 1 : 0);
        SafeStart.option("redrawn", redrawn() ? 1 : 0);
        for (String name : SafeStart.SWITCHES)
            if (prefs.contains(name) || SafeStart.on) SafeStart.option(name, prefs.getBoolean(name, false) ? 1 : 0);
        for (String name : SafeStart.NUMBERS)
            if (prefs.contains(name)) SafeStart.option(name, prefs.getInt(name, 0));
        SafeStart.option("auto_state", prefs.getInt("auto_state", 0));
        SafeStart.option("detailed_log", prefs.getBoolean("detailed_log", false) ? 1 : 0);
        SafeStart.option("mono", prefs.getBoolean("mono", false) ? 1 : 0);
        SafeStart.option("record_thread", prefs.getBoolean("record_thread", true) ? 1 : 0);
        applyLevelPage();
        SafeStart.option("level_map", levelMap() ? 1 : 0);
        applySound();
    }

    void applySound() {
        int volume = MenuRules.volume(prefs.getInt("volume", 100)), db = MenuRules.boost(prefs.getInt("audio_boost_db", 0));
        SafeStart.option("volume", volume);
        SafeStart.option("audio_boost_db", db);
        int music = MenuRules.volume(prefs.getInt("music_volume", 100));
        SafeStart.option("music_volume", music);
        SafeStart.option("effects_volume", MenuRules.volume(prefs.getInt("effects_volume", 100)));
        MenuMusic.volume = MenuRules.volumeGain(volume) * MenuRules.volumeGain(music);
        MenuMusic.gain = MenuRules.boostGain(db);
    }

    private static void setenv(String k, String v) {
        try {
            Os.setenv(k, v, true);
        } catch (ErrnoException e) {
            Log.w(TAG, "setenv " + k, e);
        }
    }

    /** a TV, or another device without a touch screen */
    static boolean isTv(Context c) {
        PackageManager pm = c.getPackageManager();
        UiModeManager ui = c.getSystemService(UiModeManager.class);
        return pm.hasSystemFeature(PackageManager.FEATURE_LEANBACK)
                || (ui != null && ui.getCurrentModeType() == Configuration.UI_MODE_TYPE_TELEVISION)
                || !pm.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
    }

    // ---- from the player's copy to the running game

    void checkAndStart() {
        startWaits = false;
        if (WorkService.gameEnds()) {
            if (openDialogs.isEmpty()) new GameDialog(this).message(R.string.quit_saving).cancelable(false).show();
            return;
        }
        if (!foldersReady) {
            if (prefs.contains(GAME)) showWorkScreen(WorkService.Work.OPEN);
            if (!foldersAsked) startFolders();
            return;
        }
        if (WorkService.Work.running() != 0) {  // opened again while it works
            if (WorkService.Work.running() == WorkService.Work.OPEN && WorkService.Work.stopping() && chosen == null) showSetup(null);
            else showWorkScreen(WorkService.Work.running());
            return;
        }
        if (WorkService.Work.takeFinished(this) || WorkService.Work.waits()) return;
        if (jobs.working()) {
            startWaits = true;
            return;
        }
        if (Folders.customOnes().isEmpty()) {
            checkAndStartHere();
            return;
        }
        final Context app = getApplicationContext();
        read(() -> Folders.missing(CrashLogs.work(app)), (a, missing) -> {
            if (missing == null) a.foldersGivenUp();
            else if (!missing.isEmpty()) a.foldersMissing(missing);
            else if (foldersWait) a.restartFresh();  // they are back, in a process that began without them
            else a.checkAndStartHere();
        }, MainActivity::foldersGivenUp);
    }

    /** the rest of checkAndStart(): the folders are there */
    private void checkAndStartHere() {
        startWaits = false;
        if (Folders.copyWaits() >= 0) {
            folderPage.copy(Folders.copyWaits());
            return;
        }
        if (notPlaced.equals("restore_not_ended")) {
            showRestoreNotEnded();
            return;
        }
        if (stillAsks()) return;
        if (!opened) {
            final Uri next = chosen;
            chosen = null;
            String game = prefs.getString(GAME, "");
            if (next != null) open(next);
            else if (game.isEmpty()) showSetup(null);
            else open(Uri.parse(game));
            return;
        }
        // the last run ended unexpectedly: offer its log before its code is prepared again or the game starts (a game that closes
        // again right after loading leaves no time to share it later)
        if (!crashOffered) {
            crashOffered = true;
            final boolean marked = FrontMark.take(this);
            jobs.start(0, 0, () -> CrashLogs.recordExit(this, prefs, marked), (a, inFront) -> {
                if (!CrashLogs.offerNew(a, Boolean.TRUE.equals(inFront))) a.checkAndStart();
            }, null);
            return;
        }
        if (!gpuLossDecided && offerDriverAfterLoss()) return;
        if (!PrepareService.Job.goesOn(this) && updater.atStart(RestartActivity.justNow(getIntent()))) return;
        if (!complete || PrepareService.Job.goesOn(this)) {
            runCompile();
            return;
        }
        play();
    }

    void startSafe() {
        SafeStart.on = true;
        startWithSettings();
    }

    /** "Reset picture": what a slow or faulty graphics chip may not take goes back to its start. */
    void startWithPictureReset() {
        final SharedPreferences.Editor e = prefs.edit();
        for (String name : new String[] {"res_lines", "dyn_res", "tv_aspect", "frame_rate", "between", "vsync", "record_thread"}) e.remove(name);
        SafeStart.resetLooks(e);
        e.commit();
        Native.setOption("vsync", 0);
        startWithSettings();
    }

    private void startWithSettings() {
        applySettings();
        CrashLogs.updateInfo(this, prefs);
        complete = Native.isComplete();
        answered();
    }

    // ---- updates

    final Updater updater = new Updater(this);

    boolean gameStarted() { return playing; }

    void showPage(Consumer<Consumer<View>> page) { page.accept(this::setContentView); }

    void showLooking(Consumer<View> show) {
        LinearLayout box = card();
        TextView detail = cardText("");
        box.addView(statusLine(cardText(getString(R.string.update_looking)), detail));
        show.accept(bannerScreen(box, workFooter(new ArtProgressBar(this), null)));
        keepScreenOn();
    }

    void showQuestion(String text, int left, Runnable no, int right, Runnable yes, Runnable notes, Runnable skip, Consumer<View> show) {
        setupMusic(null);
        LinearLayout box = card();
        box.addView(cardText(text));
        if (notes != null) {
            box.addView(cardButton(R.string.update_notes, v -> notes.run(), false));
            box.addView(cardButton(R.string.update_skip, v -> skip.run(), false));
        }
        box.addView(cardButton(left, v -> no.run(), false));
        box.addView(cardButton(right, v -> yes.run(), true));
        show.accept(bannerScreen(box, null));
        keepScreenOn();
    }

    void restartForUpdate() { restartFresh(); }

    void restartFresh() { restart(null, false); }

    private static volatile Uri tried;  // the file opened last
    private static Uri chosen;  // while another one is still being opened

    /** A changed copy of the game that fits: whether to play it is for the player to say. */
    private void askChanged(String text) {
        new GameDialog(this).title(R.string.game_changed_title).message(text).cancelable(false).button(R.string.opt_cancel, null)
                .button(R.string.load_anyway, () -> open(tried, Native.changedGame())).destructive().show();
    }

    private void open(Uri file) { open(file, null); }

    /** `accepted`: the changed program that the player has just said yes to; the save from before is kept */
    private void open(Uri file, String accepted) {
        Context app = getApplicationContext();
        String language = getResources().getConfiguration().getLocales().get(0).getLanguage();
        if (WorkService.Work.running() == 0) Native.stopOpening(false);
        if (WorkService.Work.start(this, WorkService.Work.OPEN, () -> {
            SharedPreferences p = app.getSharedPreferences("settings", MODE_PRIVATE);
            tried = file;
            Native.acceptGame(accepted != null ? accepted : p.getString(ACCEPTED, ""));
            String why = openGame(app, file, language);
            if (WorkService.Work.stopping()) return null;
            if (why == null && accepted != null) {
                if (Native.keepSave()) p.edit().putString(ACCEPTED, accepted).commit();
                else why = "save_not_kept";
            } else if (why == null && Native.changedGame().isEmpty()) p.edit().remove(ACCEPTED).commit();  // the next time with a changed copy the save from then is kept, too
            if (why == null) {
                ready = Native.isPrepared();
                complete = Native.isComplete();
                p.edit().putString(GAME, file.toString()).putString(GAME_NAME, fileName(app, file)).commit();
            }
            return why == null ? null : why + "\n" + (file.toString().equals(p.getString(GAME, "")) && p.contains(GAME_NAME) ? p.getString(GAME_NAME, "") : fileName(app, file));
        })) chosen = null;
        else chosen = file;
        showWorkScreen(WorkService.Work.OPEN);
    }

    static String fileName(Context c, Uri file) {
        if (!"file".equals(file.getScheme()))
            try (Cursor q = c.getContentResolver().query(file, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                if (q != null && q.moveToFirst() && q.getString(0) != null) return q.getString(0);
            } catch (RuntimeException e) {
                Log.w(TAG, "the name of the game's file: " + CrashReport.kind(e));
            }
        String s = file.getLastPathSegment();
        return s == null ? "" : s.substring(Math.max(s.lastIndexOf('/'), s.lastIndexOf(':')) + 1);
    }

    static String nativePath(Uri file, ParcelFileDescriptor open) {
        return ContentResolver.SCHEME_FILE.equals(file.getScheme()) ? file.getPath() : "fd:" + open.getFd();
    }

    /** null: it is open; else why not, for notOpened() */
    static String openGame(Context c, Uri file, String language) {
        try (ParcelFileDescriptor f = c.getContentResolver().openFileDescriptor(file, "r")) {
            return f == null ? "game_unreadable" : Native.openGame(nativePath(file, f), language);
        } catch (FileNotFoundException | SecurityException e) {
            Log.w(TAG, "the game's file: " + CrashReport.kind(e));
            return "game_gone";
        } catch (IOException | RuntimeException e) {  // also what the app that holds the file threw
            Log.w(TAG, "the game's file: " + CrashReport.kind(e));
            return "game_unreadable";
        }
    }

    /** the text for it; `file`: the name of the game's file */
    String notOpened(String why, String file) {
        if (why.startsWith("space ")) return getString(R.string.space_title) + "\n\n" + spaceText(why);
        return getString(switch (why) {
            case "game_gone" -> R.string.game_gone;
            case "game_wrong" -> R.string.game_wrong;
            case "game_unknown" -> R.string.game_unknown;
            case "game_changed" -> R.string.game_changed;
            case "game_locked" -> R.string.game_locked;
            case "game_over_4gb" -> R.string.game_over_4gb;
            case "save_not_kept" -> R.string.save_not_kept;
            default -> R.string.game_unreadable;
        }, file);
    }

    private boolean again;  // the preparation was begun once more

    private void runCompile() {
        String full = ready || PrepareService.Job.goesOn(this) ? null : spaceText();  // the pictures leave out what has no room
        if (full != null) {
            showCompileStopped(full);
            return;
        }
        askNotifications();
        Context app = getApplicationContext();
        Bundle what = PrepareService.Job.of(Uri.parse(prefs.getString(GAME, "")), Native.unpackedGame(), prefs.getString(ACCEPTED, ""), CrashLogs.appInfo(this, prefs), SafeStart.used("redrawn", redrawn() ? 1 : 0) != 0, trial);
        if (WorkService.Work.start(this, WorkService.Work.COMPILE, () -> {
            String err;
            int runs = 0;
            do {
                err = PrepareService.Job.run(app, what);
                ready = Native.isPrepared();  // also if it ended at the pictures
            } while (ready && "why_ended".equals(err) && !WorkService.Work.stopping() && ++runs < PICTURE_RUNS);
            return err;
        })) showWorkScreen(WorkService.Work.COMPILE);
    }

    private String spaceText() {
        long need = COMPILE_SPACE;  // in all; the code from before that still fits is used again
        final File[] code = new File(getNoBackupFilesDir(), "code").listFiles();
        if (code != null) for (File f : code) need -= f.length();
        long free = new StatFs(getNoBackupFilesDir().getAbsolutePath()).getAvailableBytes();
        // without its code the game can't start; the pictures can be redrawn again
        if (free < need && new File(getNoBackupFilesDir(), "code-pictures").delete()) free = new StatFs(getNoBackupFilesDir().getAbsolutePath()).getAvailableBytes();
        if (free >= need) return null;
        return getString(R.string.space_title) + "\n\n" + spaceText(need, free);
    }

    String spaceText(long need, long free) {
        long needs = (need + (1 << 20) - 1) >> 20, has = free >> 20;
        return getString(R.string.space_text, needs, has, Math.max(1, needs - has));
    }

    /** of "space <bytes needed> <bytes free>", as the native side says it (prepare.h) */
    String spaceText(String why) {
        final String[] bytes = why.split(" ");
        return spaceText(Long.parseLong(bytes[1]), Long.parseLong(bytes[2]));
    }

    /** A job of WorkService.Work finished (called on the main thread, possibly in a later activity). */
    void workFinished(int kind, String err, boolean cancelled) {
        if (stopDialog != null) {
            stopDialog.dismiss();
            stopDialog = null;
        }
        if (kind == WorkService.Work.UPDATE) updater.finished(err, cancelled);
        else if (kind == WorkService.Work.COPY) folderPage.copied(err);
        else if (kind == WorkService.Work.OPEN) {
            opened = err == null && chosen == null && !cancelled;
            if (opened || chosen != null) checkAndStart();
            else if (cancelled) {
                if (setupPage == null || setupPage != screenRoot) showSetup(null);
            } else {
                String[] why = err.split("\n", 2);  // what openGame() said, and the file's name
                final String text = notOpened(why[0], why[1]);
                showSetup(text);
                if (why[0].equals("game_changed") && tried != null) askChanged(text);
            }
        } else if (err == null && !ready && !again) {  // what an app before this one had begun, for another game
            again = true;
            runCompile();
        } else if (err == null && !ready) showCompileStopped(getString(R.string.compile_failed, getString(R.string.why_ended)));
        else if (err == null) {
            again = false;
            complete = true;
            Native.picturesDone();
            checkAndStart();
        } else if (ready && !cancelled) showPicturesLeft(err);
        else {
            String full = cancelled ? null : spaceText();
            showCompileStopped(full != null ? full : cancelled || err.isEmpty() ? getString(R.string.compile_cancelled) : getString(R.string.compile_failed, getString(why(err))));
        }
    }

    // the progress notification needs the permission on Android 13+ (the work runs without it); asked once
    private boolean notificationsAsked, notificationsPending;

    private void askNotifications() {
        if (tv || Build.VERSION.SDK_INT < 33 || notificationsAsked
                || checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED) return;
        notificationsPending = !hasWindowFocus();
        if (notificationsPending) return;
        notificationsAsked = true;
        requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, NOTIFICATIONS);
    }

    // ---- choosing a file

    File importDir() { return new File(CrashLogs.work(this), "import"); }

    private FilePage filePage;

    private void choose() {
        if (hasPicker())
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), CHOOSE);
                return;
            } catch (ActivityNotFoundException e) {
                Log.w(TAG, "no file chooser: " + e);
            }
        gamePage().ask();
    }

    private FilePage gamePage() {
        return filePage = new FilePage(this, R.string.setup_choose, GAME_FILES, true, f -> { if (f != null) open(Uri.fromFile(f)); }).request(ALLOW_FILES | GAME_PAGE << WITH);
    }

    /** the player's files in importDir() that end so */
    File[] imported(String[] endings) {
        File[] files = importDir().listFiles(f -> f.isFile() && !f.isHidden() && FilePage.fits(f.getName(), endings));
        return files == null ? new File[0] : files;
    }

    static boolean stub(Context c, Intent i) {
        ComponentName n = i.resolveActivity(c.getPackageManager());
        return n != null && n.getPackageName().contains("frameworkpackagestubs");
    }

    /** whether this device has a file chooser for other apps (many TVs do not) */
    boolean hasPicker() { return opens(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")); }

    boolean hasTreePicker() { return opens(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)); }

    private boolean opens(Intent i) {
        return i.resolveActivity(getPackageManager()) != null && !stub(this, i);
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (foldersReady) took(code, result, data);
        else results.add(a -> a.took(code, result, data));
    }

    private void took(int code, int result, Intent data) {
        final int request = code & (1 << WITH) - 1, with = code >> WITH;
        if (request == ALLOW_FILES) {
            if (filePage != null) filePage.allowed();
            else if (with == GAME_PAGE && !playing) gamePage().allowed();
        }
        if (request == Updater.ALLOW || request == Updater.INSTALL) {
            updater.back(request, result);
            return;
        }
        if (backup.back(request, with, result == RESULT_OK, data)) return;
        if (request == Lossless.PICK) {
            if (result == RESULT_OK && data != null && data.getData() != null) lossless.take(data.getData());
            return;
        }
        if (request == ALLOW_FOLDERS || request == PICK_FOLDER) {
            folderPage.back(request == PICK_FOLDER, with - 1, data == null ? null : data.getData());
            return;
        }
        if (request == CHOOSE_DRIVER) {
            if (with != 0) ask(a -> {});  // until the driver is installed
            if (result == RESULT_OK && data != null && data.getData() != null) installDriver(data.getData(), with != 0);
            else driverChosen(with != 0);
            return;
        }
        if (request != CHOOSE || result != RESULT_OK || data == null || data.getData() == null) return;
        try {
            getContentResolver().takePersistableUriPermission(data.getData(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "the file has to be chosen again next time: " + CrashReport.kind(e));
        }
        open(data.getData());
    }

    /** A TV has no share menu: the files go into a folder the player chooses. */
    void saveFiles(List<File> files, boolean withSaves, Consumer<MainActivity> saved, Consumer<MainActivity> cancelled) {
        filePage = new FilePage(this, R.string.folder_choose, null, !withSaves, folder -> {
            if (folder == null) {
                cancelled.accept(this);
                return;
            }
            final String place = FilePage.shown(this, folder);
            withProgress(R.string.folder_copying, () -> {
                for (File f : files) Backup.copyWhole(this, f, new File(folder, f.getName()));
                return folder;
            }, (now, there) -> now.tellWithin(a -> new GameDialog(a).title(R.string.backup_save_file)
                    .message(there != null ? a.getString(R.string.folder_now, place) : a.getString(R.string.folder_not_written)).cancelable(false)
                    .button(R.string.opt_ok, () -> (there != null ? saved : cancelled).accept(a)).show()));
        });
        filePage.ask();
    }

    final Backup backup = new Backup(this);
    final Lossless lossless = new Lossless(this);

    /** Without a file chooser: a file with one of these endings, or a folder when there are none. */
    void pickFile(int title, String[] endings, Consumer<File> then) {
        filePage = new FilePage(this, title, endings, true, f -> { if (f != null) then.accept(f); });
        filePage.ask();
    }

    /** The same for a folder that stays when the app goes. */
    void pickPlace(int title, Consumer<File> then) {
        filePage = new FilePage(this, title, null, false, f -> { if (f != null) then.accept(f); });
        filePage.ask();
    }

    /** "USA (R8PE01, revision 0)" */
    String gameVersion() { return region(Native.gameVersion()) + " (" + Native.gameVersion() + ")"; }

    String region(String game) {
        switch (game.length() > 3 ? game.charAt(3) : 0) {
            case 'E': return getString(R.string.region_usa);
            case 'P': return getString(R.string.region_eur);
            case 'J': return getString(R.string.region_jpn);
            case 'K': return getString(R.string.region_kor);
            default: return game;
        }
    }

    // ---- what goes on when Android, or the app itself, builds the activity anew

    static final long SLOW_MS = 400;
    // PAGE_SLOW_MS: where a page says already that something goes on
    private static final long QUIT_AFTER_MS = 15000, PAGE_SLOW_MS = 3000, STATE_WAIT_MS = 5000;

    private static final Jobs<MainActivity> jobs = new Jobs<>(new Jobs.Host<>() {
        private final Handler main = new Handler(Looper.getMainLooper());

        @Override public void onMain(Runnable r, long afterMs) { main.postDelayed(r, afterMs); }
        @Override public void onOwnThread(Runnable r) { new Thread(r, "files").start(); }
        @Override public Jobs.Window show(MainActivity a, int message, Runnable cancel) { return a.showWaiting(message, cancel); }
        @Override public void failed(Exception e) { Log.w(TAG, "files: " + CrashReport.kind(e)); }
        @Override public void idle(MainActivity a) { if (a.startWaits) a.checkAndStart(); }
    });
    private boolean startWaits;  // for the jobs

    private Jobs.Window showWaiting(int message, Runnable cancel) {
        final GameDialog d = new GameDialog(this).message(message).cancelable(cancel != null);
        if (cancel != null) {
            d.button(R.string.opt_cancel, cancel);
            d.setOnCancelListener(x -> cancel.run());
        } else if (message == R.string.files_reading) {  // short, unless the drive is gone: then the app can only be ended
            d.button(R.string.opt_quit, this::quitWithoutFiles, false);
            handler.postDelayed(() -> { if (d.isShowing()) d.enable(0, true); }, QUIT_AFTER_MS);
        }
        showHeld(d);
        return d::dismiss;
    }

    private void quitWithoutFiles() {
        saveOnLeave();
        whenNot(Native::statesWorking, STATE_WAIT_MS, () -> {
            finishAndRemoveTask();
            Process.killProcess(Process.myPid());
        });
    }

    /** The running game stands still behind `d`. */
    void showHeld(GameDialog d) {
        if (playing && Native.gameShown()) {
            holdForDialog(true);
            d.setOnDismissListener(x -> holdForDialog(false));
        }
        d.show();
    }

    /** What is pressed now is not meant for what comes: see Jobs. The running game gets it all the same. */
    static boolean ignoresInput() { return jobs.begins(); }

    /**
     * Reads files apart from the main thread. `done` gets what `files` returned, null when it failed, and the activity that is there by then.
     * When it takes long the player can cancel it, and `givenUp` is called instead.
     */
    <T> void read(Callable<T> files, BiConsumer<MainActivity, T> done, Consumer<MainActivity> givenUp) { jobs.start(R.string.files_reading, SLOW_MS, files, done, givenUp); }

    <T> void read(Callable<T> files, BiConsumer<MainActivity, T> done) { read(files, done, a -> {}); }

    /** The same for what the page can show later: the player sees nothing of it and goes on. */
    <T> void readLater(Callable<T> files, BiConsumer<MainActivity, T> done) { jobs.start(0, 0, files, done, a -> {}); }

    /** The same for a change of files that takes no time where the drive answers. It is always finished, and only one is made at a time. */
    <T> void change(Callable<T> work, BiConsumer<MainActivity, T> done) { withProgress(R.string.files_reading, work, done); }

    /** The same for what can take long; `message` says what it is. */
    <T> void withProgress(int message, Callable<T> work, BiConsumer<MainActivity, T> done) {
        if (jobs.changing()) Log.w(TAG, "another change of files is not finished");
        else jobs.start(message, SLOW_MS, work, done, null);
    }

    /** The same for reading with a message of its own. */
    <T> void readLong(int message, Callable<T> files, BiConsumer<MainActivity, T> done, Consumer<MainActivity> givenUp) { jobs.start(message, SLOW_MS, files, done, givenUp); }

    /**
     * Copies the player's `file` into the cache folder, where it does not depend on its drive any more. `then` gets the copy, which is its own
     * to delete, or null and why: the name of a text, or "too_large".
     */
    void fetch(int message, Uri file, long most, Fetched then, Consumer<MainActivity> givenUp) {
        final Context app = getApplicationContext();
        final AtomicBoolean stop = new AtomicBoolean();
        readLong(message, () -> {
            File to = null;
            String problem = "why_not_written";
            try {
                to = File.createTempFile(FETCHED, null, app.getCacheDir());
                problem = copy(app, file, to, most, stop);
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "a file to copy: " + CrashReport.kind(e));
            }
            if (to != null && (problem != null || stop.get()) && !to.delete()) Log.w(TAG, "not deleted: " + to);
            return Map.entry(problem == null ? "" : problem, to == null ? "" : to.getPath());
        }, (a, got) -> {
            final String why = got == null ? "why_file" : got.getKey();
            then.take(a, why.isEmpty() ? new File(got.getValue()) : null, why);
        }, a -> {
            stop.set(true);
            givenUp.accept(a);
        });
    }

    static final String FETCHED = "fetched";

    interface Fetched { void take(MainActivity a, File copy, String why); }

    private static String copy(Context c, Uri from, File to, long most, AtomicBoolean stop) throws IOException {
        try (FileOutputStream out = new FileOutputStream(to)) {
            final byte[] some = new byte[1 << 16];
            try (InputStream in = c.getContentResolver().openInputStream(from)) {
                if (in == null) return "why_file";
                for (long size = 0; !stop.get(); ) {
                    final int n;
                    try {
                        n = in.read(some);
                    } catch (IOException e) {
                        Log.w(TAG, "a file to copy: " + CrashReport.kind(e));
                        return "why_file";
                    }
                    if (n <= 0) break;
                    if ((size += n) > most) return "too_large";
                    out.write(some, 0, n);
                }
            } catch (FileNotFoundException | SecurityException e) {
                Log.w(TAG, "a file to copy: " + CrashReport.kind(e));
                return "why_file";
            }
        }
        return null;
    }

    private static Consumer<MainActivity> stands;  // a question that has to be answered
    private boolean asking;  // it is shown here

    /** Shown again by an activity built anew, until answered() or a restart. */
    void ask(Consumer<MainActivity> question) {
        stands = question;
        asking = true;
        if (playing && menusPausing == 0) holdGame(true);
        question.accept(this);
    }

    private boolean stillAsks() {
        if (stands != null && !asking) ask(stands);
        return stands != null;
    }

    void answered() {
        stands = null;
        asking = false;
        checkAndStart();
    }

    /** What came of an answer: if it belongs to the question that stands, it takes its place. */
    private void tellWithin(Consumer<MainActivity> words) {
        if (stands != null) ask(words);
        else words.accept(this);
    }

    // ---- the pages: our banner, below its title a card with text, a progress bar and buttons

    private View screenRoot;
    private PageMotion.Stage screenStage;
    private Rect bannerDialogBox;

    private View bannerScreen(LinearLayout content, LinearLayout footer) {
        float d = getResources().getDisplayMetrics().density;
        FrameLayout root = new FrameLayout(this);
        screenRoot = root;
        root.setBackgroundColor(getColor(R.color.page));
        ImageView banner = new ImageView(this);
        banner.setImageResource(R.drawable.setup_background);
        banner.setScaleType(ImageView.ScaleType.MATRIX);
        root.addView(banner, new FrameLayout.LayoutParams(-1, -1));
        PageMotion.Stage stage = new PageMotion.Stage(this, banner);
        screenStage = stage;
        root.addView(stage, new FrameLayout.LayoutParams(-1, -1));
        stage.bar = footer == null ? null : (ArtProgressBar) footer.getChildAt(0);
        List<TextView> buttons = new ArrayList<>();
        for (int i = content.getChildCount() - 1; i >= 0 && isCardButton(content.getChildAt(i)); i--) buttons.add(0, (TextView) content.getChildAt(i));
        for (View b : buttons) content.removeView(b);
        boolean oneRow = footer == null && !buttons.isEmpty() && buttons.size() <= GameUi.ButtonRows.ONE_ROW;
        if (oneRow)
            for (int i = 0; i < content.getChildCount(); i++)
                if (content.getChildAt(i) instanceof TextView) ((TextView) content.getChildAt(i)).setGravity(Gravity.CENTER_HORIZONTAL);
        ScrollView sv = new ScrollView(this);
        GameUi.themeScroll(sv);
        sv.addView(content, new FrameLayout.LayoutParams(-1, -2));
        LinearLayout card = new LinearLayout(this) {
            @Override protected int getSuggestedMinimumHeight() { return stage.leastCard(); }
        };
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(GameUi.Plate.box(this));
        card.addView(sv, new LinearLayout.LayoutParams(-1, -2, 1));
        if (footer != null) card.addView(footer, new LinearLayout.LayoutParams(-1, -2));
        if (!buttons.isEmpty()) {
            LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(-1, -2);
            glp.topMargin = content.getChildCount() > 0 || footer != null ? (int) (10 * d) : 0;
            card.addView(new ButtonGrid(this, buttons, oneRow ? buttons.size() : 2, (int) (52 * d), (int) (8 * d)), glp);
        }
        FrameLayout slot = new FrameLayout(this) {
            @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
                super.onLayout(changed, l, t, r, b);
                View c = getChildAt(0);
                int free = Math.max(0, getHeight() - c.getMeasuredHeight());
                int top = (int) BannerFit.cardTop(getHeight(), c.getMeasuredHeight());
                if (free > 0) c.layout(c.getLeft(), top, c.getRight(), top + c.getMeasuredHeight());
                sv.setFocusable(content.getHeight() > sv.getHeight());  // else the remote gets stuck on it
            }
        };
        stage.slot = slot;
        stage.card = card;
        root.addView(slot, new FrameLayout.LayoutParams(0, 0));
        PageMotion.Mark mark = new PageMotion.Mark(this);
        mark.setElevation(1);  // above the corner buttons, which come later
        root.addView(mark, new FrameLayout.LayoutParams(-1, -1));
        stage.mark = mark;
        View front = PageMotion.front(this, stage);
        front.setElevation(1.5f);  // above the mark
        root.addView(front, new FrameLayout.LayoutParams(-1, -1));
        if (oneRow) card.setMinimumWidth((int) (360 * d));
        slot.addView(card, new FrameLayout.LayoutParams(oneRow ? -2 : -1, -2, oneRow ? Gravity.TOP | Gravity.CENTER_HORIZONTAL : Gravity.TOP));
        root.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int w = r - l, h = b - t;
            if (w == or - ol && h == ob - ot) return;
            float[] p = BannerFit.place(w, h, 0, 0, w, h);
            Matrix fit = new Matrix();
            fit.setScale(p[0] * BannerFit.IMAGE_W / banner.getDrawable().getIntrinsicWidth(), p[0] * BannerFit.IMAGE_H / banner.getDrawable().getIntrinsicHeight());
            fit.postTranslate(p[1], p[2]);
            banner.setImageMatrix(fit);
            float[] box = BannerFit.box(p, w, h, 12 * d);
            FrameLayout.LayoutParams slp = (FrameLayout.LayoutParams) slot.getLayoutParams();
            slp.width = (int) Math.min(box[2] - box[0], 560 * d);
            slp.height = (int) (box[3] - box[1]);
            slp.leftMargin = (int) ((box[0] + box[2] - slp.width) / 2);
            slp.topMargin = (int) box[1];
            slot.post(slot::requestLayout);
            int[] at = new int[2];
            root.getLocationOnScreen(at);
            float[] dlg = BannerFit.dialog(new float[] {slp.leftMargin, slp.topMargin, slp.leftMargin + slp.width, 0}, h, 12 * d);
            bannerDialogBox = new Rect(at[0] + (int) dlg[0], at[1] + (int) dlg[1], at[0] + (int) dlg[2], at[1] + (int) dlg[3]);
        });
        // a TV: the remote's d-pad starts on the main button (else its first press goes to the scrolling text)
        if (tv || Pads.connected()) {
            if (!buttons.isEmpty()) focusWhenLaidOut(buttons.get(mainButton(buttons)));
            else if (footer != null) focusWhenLaidOut(footer.getChildAt(footer.getChildCount() - 1));
        }
        Lettering.on(root);
        return root;
    }

    private static int mainButton(List<TextView> buttons) {
        for (int i = 0; i < buttons.size(); i++) if (buttons.get(i).isFocusedByDefault()) return i;
        return 0;
    }

    static void focusWhenLaidOut(View v) {
        v.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
            @Override
            public void onLayoutChange(View x, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
                if (r == l || b == t) return;
                v.removeOnLayoutChangeListener(this);
                v.post(v::requestFocusFromTouch);
            }
        });
    }

    private LinearLayout card() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        return box;
    }

    /** what is going on, and at its right how far it is */
    private LinearLayout statusLine(TextView status, TextView detail) {
        int gap = GameUi.px(this, 12);
        float full = status.getTextSize();
        // both in smaller letters if they do not fit side by side
        LinearLayout row = new LinearLayout(this) {
            @Override
            protected void onMeasure(int w, int h) {
                android.graphics.Paint p = new android.graphics.Paint(status.getPaint());
                p.setTextSize(full);
                float needs = p.measureText(status.getText().toString()) + p.measureText(detail.getText().toString()), room = MeasureSpec.getSize(w) - gap - 4;
                float size = needs > room ? full * Math.max(0.7f, room / needs) : full;
                if (Math.abs(size - status.getTextSize()) > 0.25f)
                    for (TextView t : new TextView[] {status, detail}) t.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX, size);
                super.onMeasure(w, h);
            }
        };
        status.setSingleLine(true);
        status.setEllipsize(TextUtils.TruncateAt.END);
        row.addView(status, new LinearLayout.LayoutParams(0, -2, 1));
        detail.setSingleLine(true);
        LinearLayout.LayoutParams dlp = new LinearLayout.LayoutParams(-2, -2);
        dlp.leftMargin = gap;
        row.addView(detail, dlp);
        return row;
    }

    private LinearLayout workFooter(ArtProgressBar bar, TextView cancel) {
        LinearLayout f = card();
        f.addView(bar, new LinearLayout.LayoutParams(-1, -2));
        if (cancel == null) return f;
        cancel.setTextSize(15);
        cancel.setMinWidth(GameUi.px(this, 130));
        LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(-2, GameUi.px(this, 46));
        clp.gravity = Gravity.CENTER_HORIZONTAL;
        clp.topMargin = GameUi.px(this, 4);
        f.addView(cancel, clp);
        return f;
    }

    private static boolean isCardButton(View v) { return v.getBackground() instanceof StateListDrawable; }

    private TextView cardText(CharSequence text) {
        TextView t = new TextView(this);
        t.setTextSize(15);
        t.setTextColor(GameUi.INK);
        t.setText(text);
        return t;
    }

    private TextView cardButton(int text, View.OnClickListener click, boolean main) { return cardButton(getString(text), click, main); }

    private TextView cardButton(String text, View.OnClickListener click, boolean main) {
        TextView b = GameUi.artButton(this, text, click, main);
        b.setFocusedByDefault(main);
        return b;
    }

    private int cornerSize() {
        android.util.DisplayMetrics m = getResources().getDisplayMetrics();
        return BannerFit.cornerSize(AppDensity.side(this, m.widthPixels, m.heightPixels));
    }

    private View corner(View screen, int art, int label, Runnable tap, boolean left) {
        int size = cornerSize();
        ImageView b = new ImageView(this);
        GameUi.pictureButton(b, art);
        b.setContentDescription(getString(label));
        b.setOnClickListener(v -> tap.run());
        addCorner(screen, b, size, size, left);
        return screen;
    }

    private void addCorner(View screen, View b, int width, int height, boolean left) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(width, height, Gravity.TOP | (left ? Gravity.LEFT : Gravity.RIGHT));
        b.setOnApplyWindowInsetsListener((v, in) -> {
            placeCorner(v, lp, in, left);
            return in;
        });
        ((FrameLayout) screen).addView(b, lp);
        screenStage.buttons[left ? 0 : 1] = b;
    }

    private GameUi.Speaker musicButton;

    /** The game's music on `page`, with its button; null: on none, it fades out. */
    private void setupMusic(View page) {
        musicButton = null;
        if (page != null && SetupMusic.there()) {
            musicButton = new GameUi.Speaker(this);
            musicButton.setOnClickListener(v -> {
                SetupMusic.tap(this);
                musicShown();
            });
            addCorner(page, musicButton, cornerSize(), cornerSize(), true);
        }
        if (resumed || musicButton == null) setupMusicGoesOn();
        musicShown();
    }

    private void setupMusicGoesOn() {
        if (musicButton == null) SetupMusic.stop(this, true);
        else SetupMusic.play(this, false);
        musicShown();
    }

    /** ON: it can be heard */
    private void musicShown() {
        if (musicButton == null) return;
        musicButton.show(SetupMusic.playing());
    }

    /** Returns where it begins. */
    int placeCorner(View v, FrameLayout.LayoutParams lp, WindowInsets in, boolean left) {
        Insets bars = in.getInsets(WindowInsets.Type.systemBars());
        List<float[]> cuts = new ArrayList<>();
        if (in.getDisplayCutout() != null)
            for (Rect c : in.getDisplayCutout().getBoundingRects()) cuts.add(new float[] {c.left, c.top, c.right, c.bottom});
        int[] p = BannerFit.corner(getWindowManager().getCurrentWindowMetrics().getBounds().width(), lp.width, GameUi.px(this, 12), bars.left, bars.top, bars.right,
                left, cuts);
        lp.topMargin = p[1];
        if (left) lp.leftMargin = p[2];
        else lp.rightMargin = p[2];
        v.setLayoutParams(lp);
        return p[0];
    }

    private View setupPage;

    /** The first page: the player's copy is chosen here. `problem`: why the last one cannot be played, or null. */
    private void showSetup(String problem) {
        setupMusic(null);
        boolean picker = hasPicker();
        LinearLayout box = card();
        if (problem != null) {
            TextView t = cardText(problem);
            t.setTextSize(17);
            box.addView(t);
            t.setTextColor(0xFFB3261E);
            t.setTypeface(t.getTypeface(), Typeface.BOLD);
        }
        if (tv || !picker) importDir().mkdirs();  // (there for adb push to copy into)
        box.addView(cardButton(R.string.setup_choose, v -> choose(), true));
        File[] here = tv ? imported(GAME_FILES) : new File[0];
        if (here.length == 1) box.addView(cardButton(getString(R.string.tv_open_one, here[0].getName()), v -> open(Uri.fromFile(here[0])), false));
        else if (here.length > 1) box.addView(cardButton(getString(R.string.tv_open_several), v -> gamePage().show(importDir()), false));
        View screen = bannerScreen(box, null);
        corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showSetupDetails(problem), true);
        setContentView(corner(screen, R.drawable.setup_help, R.string.menu_about, this::showLicenses, false));
        setupPage = screenRoot;
        keepScreenOn();
    }

    private void showSetupDetails(String problem) {
        String text = getString(R.string.setup_welcome);
        if (problem != null) text += "\n\n" + problem;
        if (tv) text += "\n\n" + getString(R.string.tv_setup_text, importDir().getAbsolutePath());
        showInfo(text);
    }

    private void showInfo(String text) {
        final boolean keys = Pads.connected() || getResources().getConfiguration().keyboard == Configuration.KEYBOARD_QWERTY;
        if (musicButton != null && keys) text += "\n\n" + getString(R.string.song_keys);
        new GameDialog(this).title(R.string.setup_details).message(text).within(bannerDialogBox).button(R.string.opt_ok, null).show();
    }

    void showLicenses() {
        TextView t = new TextView(this);
        t.setTextSize(13);
        t.setTextColor(GameUi.INK);
        t.setLinkTextColor(0xFF1F5FA8);
        t.setTextIsSelectable(!tv);
        t.setText(getString(R.string.app_name) + " " + CrashLogs.versionAndBuild(this) + (opened ? "\n" + getString(R.string.game_in_use, gameVersion()) : "") + "\n\n" + Native.licenses());
        if (!tv) Linkify.addLinks(t, Linkify.WEB_URLS);
        List<File> logs = CrashLogs.list(this, prefs);
        new GameDialog(this).title(R.string.menu_about).content(t).within(bannerDialogBox)
                .button(tv ? R.string.crash_save : R.string.crash_share_all, () -> CrashLogs.share(this, prefs, logs, a -> {}, a -> {}), !logs.isEmpty())
                .button(R.string.game_log_share, () -> CrashLogs.askGameLog(this, prefs))
                .button(R.string.opt_ok, null).show();
    }

    private TextView workCancel;
    private GameDialog stopDialog;

    /** How far the work of WorkService.Work is, also when the app is opened again while it runs. */
    void showWorkScreen(int kind) {
        boolean compile = kind == WorkService.Work.COMPILE, update = kind == WorkService.Work.UPDATE, copy = kind == WorkService.Work.COPY, open = kind == WorkService.Work.OPEN;
        LinearLayout box = card();
        TextView detail = cardText("");
        box.addView(statusLine(cardText(update ? updater.runningTitle() : getString(copy ? R.string.folder_copying : compile ? R.string.compile_running : opened || !prefs.contains(GAME) ? R.string.check_running : R.string.game_starting)), detail));
        if (update) box.addView(cardText(updater.runningText()));
        ArtProgressBar bar = new ArtProgressBar(this);
        bar.setMax(10000);
        workCancel = compile ? GameUi.redButton(cardButton(R.string.opt_cancel, v -> askStopWork(), false)) : update ? cardButton(R.string.update_play, v -> stopWork(), false)
                : copy ? GameUi.redButton(cardButton(R.string.opt_cancel, v -> askStopWork(), false)) : cardButton(R.string.opt_cancel, v -> stopWork(), false);
        if (open) workCancel.setVisibility(View.GONE);  // mostly it is done at once
        View screen = bannerScreen(box, workFooter(bar, workCancel));
        if (compile) corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(PrepareService.Job.draws() ? R.string.pictures_info : R.string.compile_info)), false);
        if (update) corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(R.string.update_info)), false);
        if (copy) corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(R.string.folder_copy_info)), false);
        if ((compile || update || copy) && WorkService.Work.stopping()) showStopping();
        final TextView words = (TextView) ((ViewGroup) box.getChildAt(0)).getChildAt(0);
        setupMusic(screen);
        setContentView(screen);
        keepScreenOn();
        final View mine = screenRoot;
        handler.post(new Runnable() {
            private boolean drawing;

            @Override
            public void run() {
                if (WorkService.Work.running() != kind || screenRoot != mine || isDestroyed()) return;
                if (open) {
                    final long[] p = chosen == null ? Native.unpacked() : new long[2];
                    if (p[1] > 0) {
                        bar.setProgress(WorkService.of10000(p));
                        detail.setText(getString(R.string.extract_detail_short, p[0] >> 20, (p[1] + (1 << 20) - 1) >> 20));
                    }
                    if (WorkService.Work.takesLong()) workCancel.setVisibility(View.VISIBLE);
                    musicShown();
                    handler.postDelayed(this, 500);
                    return;
                }
                if (copy) {
                    bar.setProgress(WorkService.copied());
                    detail.setText(getString(R.string.work_detail, WorkService.percent(WorkService.copied()), WorkService.Work.elapsedSeconds() / 60, WorkService.Work.elapsedSeconds() % 60));
                    handler.postDelayed(this, 500);
                    return;
                }
                if (update) {
                    long[] p = Updater.progress();
                    bar.setProgress((int) (p[0] * 10000 / p[1]));
                    detail.setText(Updater.installing() ? getString(R.string.update_installing) : getString(R.string.extract_detail_short, p[0] >> 20, (p[1] + (1 << 20) - 1) >> 20));
                    if (WorkService.Work.stopping()) showStopping();
                    else {
                        workCancel.setEnabled(Updater.canStop());
                        workCancel.setAlpha(Updater.canStop() ? 1 : 0.5f);
                    }
                    musicShown();
                    handler.postDelayed(this, 500);
                    return;
                }
                int done = PrepareService.Job.done();
                if (PrepareService.Job.draws() && !drawing) {
                    drawing = true;
                    words.setText(R.string.pictures_running);
                    if (stopDialog != null) stopDialog.dismiss();
                    if (!WorkService.Work.stopping()) {
                        workCancel.setText(R.string.pictures_play);
                        workCancel.setOnClickListener(v -> stopWork());
                    }
                }
                bar.setProgress(done);
                detail.setText(WorkService.detail(MainActivity.this, done, PrepareService.Job.draws(), WorkService.Work.elapsedSeconds()));
                if (WorkService.Work.stopping() && workCancel.isEnabled()) showStopping();
                musicShown();
                handler.postDelayed(this, 500);
            }
        });
    }

    private void stopWork() {
        WorkService.Work.markCancelled();
        if (WorkService.Work.running() == WorkService.Work.OPEN) {
            chosen = null;
            Native.stopOpening(true);
            showSetup(null);  // what is chosen there waits until the one before has ended
            return;
        }
        if (WorkService.Work.running() == WorkService.Work.UPDATE) Updater.stop(this);
        else if (WorkService.Work.running() == WorkService.Work.COPY) Native.folderStop(true);
        else PrepareService.Job.stop();
        showStopping();
    }

    /** the text for a reason that the native side names, or PrepareService */
    static int why(String name) {
        return switch (name) {
            case "why_chip" -> R.string.why_chip;
            case "why_no_memory" -> R.string.why_no_memory;
            case "why_not_written" -> R.string.why_not_written;
            case "why_unread" -> R.string.why_unread;
            case "why_file" -> R.string.why_file;
            case "why_dll" -> R.string.why_dll;
            default -> R.string.why_ended;
        };
    }

    /** The game can start, but `why` tells what kept some of its pictures from being redrawn. */
    private void showPicturesLeft(String why) {
        why = why.startsWith("space ") ? spaceText(why) : getString(why(why));
        setupMusic(null);
        LinearLayout box = card();
        box.addView(cardText(getString(R.string.pictures_failed, why)));
        box.addView(cardButton(R.string.pictures_go_on, v -> {
            if (Native.tryPicturesAgain()) runCompile();
            else showPicturesLeft("why_not_written");
        }, false));
        box.addView(cardButton(R.string.pictures_play, v -> {
            complete = true;
            checkAndStart();
        }, true));
        setContentView(corner(bannerScreen(box, null), R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(R.string.pictures_info)), false));
        keepScreenOn();
    }

    private void askStopWork() {
        final boolean copy = WorkService.Work.running() == WorkService.Work.COPY;
        if (!copy && PrepareService.Job.draws()) {
            stopWork();
            return;
        }
        if (stopDialog != null && stopDialog.isShowing() || WorkService.Work.running() == 0) return;
        stopDialog = new GameDialog(this).title(copy ? R.string.folder_stop_title : R.string.compile_stop_title).message(copy ? R.string.folder_stop_text : R.string.compile_stop_text)
                .button(R.string.work_keep_going, null)
                .button(R.string.work_stop, this::stopWork).destructive();
        stopDialog.show();
    }

    private void showStopping() {
        workCancel.setEnabled(false);
        workCancel.setAlpha(0.5f);
        workCancel.setText(R.string.compile_stopping);
    }

    private void showCompileStopped(String message) {
        setupMusic(null);
        LinearLayout box = card();
        box.addView(cardText(message));
        box.addView(cardButton(R.string.opt_quit, v -> finishAndRemoveTask(), false));
        box.addView(cardButton(R.string.setup_choose, v -> choose(), false));
        box.addView(cardButton(R.string.compile_continue, v -> checkAndStart(), true));
        setContentView(corner(bannerScreen(box, null), R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(R.string.compile_info)), false));
        keepScreenOn();
    }

    // ---- the app's dialogs on this device, the newest last

    private static final List<Dialog> openDialogs = new ArrayList<>();

    static void dialogShown(Dialog d) {
        openDialogs.remove(d);
        openDialogs.add(d);
        if (instance != null) instance.tvChanged();
    }

    static void dialogGone(Dialog d) {
        openDialogs.remove(d);
        if (instance != null) instance.tvChanged();
    }

    /** The game's lettering is there now. */
    static void letterDialogs() {
        for (Dialog d : openDialogs) if (d instanceof GameDialog && d.isShowing()) Lettering.on(d.getWindow().getDecorView());
    }

    private boolean openedHere(Dialog d) {
        Context c = d.getContext();
        while (c != this && c instanceof ContextWrapper) c = ((ContextWrapper) c).getBaseContext();
        return c == this;
    }

    // ---- the options menu

    private OptionsMenu openMenu;
    private int menusOpen, menusPausing;
    private static boolean heldBefore;

    boolean inFront() { return resumed; }
    boolean menuIsOpen() { return menusOpen > 0; }
    /** the game stands still behind something of ours */
    boolean gameHeld() { return menusPausing > 0 || !openDialogs.isEmpty(); }
    boolean hasSecondScreen() { return second.there() || tvConnected() && tvRole() == Displays.IN_HAND; }

    /** The options open at once, whatever the game is doing, or close again. A save that it writes is finished behind them (live.cpp). */
    void onMenu() {
        if (openMenu != null && openMenu.isShowing()) {
            openMenu.closeToGame();
            return;
        }
        if (touch != null && touch.editing()) {
            touch.endEdit();
            return;
        }
        if (!playing || !Native.gameShown() || isFinishing() || isDestroyed()) return;
        if (slowHint.shown() && slowHintNamesButton) {
            followSlowHint();
            return;
        }
        if (optionsOnce.shown()) optionsOnce.done();
        endMap();
        showMenu(new OptionsMenu(this));
    }

    void openOptions() { if (openDialogs.isEmpty()) onMenu(); }

    /** They are open and nothing lies over them. */
    boolean optionsOnTop() { return openMenu != null && openMenu.isShowing() && !openDialogs.isEmpty() && openDialogs.get(openDialogs.size() - 1) == openMenu; }

    /** They open, or close if nothing lies over them. */
    void switchOptions() {
        final Dialog newest = openDialogs.isEmpty() ? null : openDialogs.get(openDialogs.size() - 1);
        if (newest == null || newest == openMenu) onMenu();
    }

    private void afterGameSave(Runnable then) {
        final long until = SystemClock.uptimeMillis() + SAVE_WAIT_MS;
        new Runnable() {
            @Override
            public void run() {
                if (resumed && Native.saving() && SystemClock.uptimeMillis() < until) handler.postDelayed(this, 100);
                else then.run();
            }
        }.run();
    }

    private void showMenu(OptionsMenu m) {
        m.setOnDismissListener(x -> { if (openMenu == m) openMenu = null; });
        openMenu = m;
        m.show();
    }

    /** The window has another shape: the menu is built again in the place of `m`. */
    void menuAgain(OptionsMenu m) {
        if (openMenu != m || !m.isShowing() || isFinishing() || isDestroyed()) return;
        showMenu(new OptionsMenu(this).inPlaceOf(m));
    }

    void menuShown(boolean open) {
        menusOpen += open ? 1 : -1;
        holdGame(open);
        if (open) {
            pads.release();
            touch.release();
        }
        MenuMusic.play(this, menusOpen > 0 && resumed);
        if (menusOpen == 0) PageScene.close(PageScene.PAGES);
    }

    private void holdGame(boolean on) {
        menusPausing += on ? 1 : -1;
        pauseGame();
    }

    private void pauseGame() {
        if (!playing || isDestroyed()) return;
        Native.setPaused(!resumed || menusPausing > 0);
        if (perf != null) perf.resetAverage();
        showNews();
    }

    // ---- another app has the buttons: on a second screen it does while this one is still shown

    private static final long AWAY_MS = 300, AWAY_RESUME_MS = 1000;
    private boolean topResumed = true;
    private View away;  // the line that says so; the game stands still meanwhile
    private final Runnable awayCheck = () -> setAway(playing && resumed && !topResumed && !isFinishing());

    @Override
    public void onTopResumedActivityChanged(boolean top) {
        super.onTopResumedActivityChanged(top);
        topResumed = top;
        handler.removeCallbacks(awayCheck);
        handler.postDelayed(awayCheck, AWAY_MS);
    }

    private void setAway(boolean on) {
        if (on == (away != null)) return;
        holdGame(on);
        if (!on) {
            final View was = away;
            away = null;  // first: the touch that ends it is cancelled by removeView() and comes here again
            ((ViewGroup) was.getParent()).removeView(was);
            return;
        }
        final Dialog top = openDialogs.isEmpty() ? null : openDialogs.get(openDialogs.size() - 1);
        final ViewGroup over = (ViewGroup) (top != null ? top.getWindow() : getWindow()).getDecorView();
        final TextView line = new TextView(this);
        line.setText(R.string.away_touch);
        line.setTextColor(0xFFFFFFFF);
        line.setTextSize(24);
        line.setPadding(GameUi.px(this, 24), GameUi.px(this, 10), GameUi.px(this, 24), GameUi.px(this, 10));
        line.setBackground(GameUi.slot(this, 0xD0101820, 0));
        final FrameLayout cover = new FrameLayout(this);
        final FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        at.topMargin = GameUi.px(this, 24);
        cover.addView(line, at);
        Lettering.on(cover);
        // the touch that brings the buttons back does nothing else
        cover.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_UP || e.getActionMasked() == MotionEvent.ACTION_CANCEL) setAway(false);
            return true;
        });
        over.addView(away = cover, new ViewGroup.LayoutParams(-1, -1));
    }

    // who leaves the app comes back to the menu, not into the middle of a fight
    void menuForReturn() {
        if (openMenu != null && openMenu.closing()) openMenu.dismiss();
        if (!playing || !openDialogs.isEmpty() || isFinishing() || isChangingConfigurations() || touch == null || touch.editing()) return;
        slowHint.hide();
        onMenu();
    }

    private boolean userLeaves;

    @Override
    protected void onUserLeaveHint() {
        super.onUserLeaveHint();
        userLeaves = true;
    }

    /** onDestroy() ends the game; the last session is on the device by then. */
    void quitApp() {
        saveOnLeave();
        whenWritten(this::finishAndRemoveTask);
    }

    // ---- save states

    private static final int[] STATE_RESULTS = {R.string.state_saved, R.string.state_loaded, R.string.state_no_memory, R.string.state_not_saved,
            R.string.state_not_written, R.string.state_not_loaded, R.string.why_no_memory, R.string.why_busy, R.string.why_not_written};
    private static final int STATE_SAVED = 1, STATE_NOT_SAVED = 4, STATE_NOT_LOADED = 6, STATE_UNKEPT = 7, LAST_SESSION = 8, QUICK_SLOT = 9, BEFORE_SLOT = 10;
    private static final long RUNS_FINE_MS = 20000, WRITE_WAIT_MS = 60000;
    private static boolean begun;  // the game, in this process
    private static boolean toGoOn;  // it still waits for the state it goes on from
    private boolean leaveSaved;

    String stateLabel(int slot) {
        if (slot == QUICK_SLOT || slot == BEFORE_SLOT) return getString(slot == QUICK_SLOT ? R.string.opt_quick_slot : R.string.opt_before_slot);
        return slot == LAST_SESSION ? getString(R.string.opt_last_slot) : slot > 5 ? getString(R.string.opt_auto_slot, slot - 5) : getString(R.string.opt_slot, slot);
    }

    private String stateText(int slot, int result) { return getString(STATE_RESULTS[result - 1], stateLabel(slot)); }

    void saveState(int slot, Runnable then) {
        final GameDialog saving = new GameDialog(this).title(stateLabel(slot)).message(R.string.state_saving).cancelable(false);
        saving.show();
        whenStateDone(slot, 700, 30000, () -> Native.saveState(slot), r -> {
            if (isFinishing() || isDestroyed()) return;
            final int result = r == null ? STATE_NOT_SAVED : r[2];
            GameDialog done = new GameDialog(this).message(stateText(slot, result)).button(R.string.opt_ok, null);
            if (result == STATE_SAVED) done.title(stateLabel(slot));
            done.show();
            saving.dismiss();
            then.run();
        });
    }

    void loadState(int slot) { loadState(slot, true, 15000, loaded -> {}); }

    private void loadState(int slot, boolean keep, long atMost, Consumer<Boolean> done) {
        whenStateDone(slot, 0, atMost, () -> Native.loadState(slot, keep), r -> {
            if (r == null) Native.holdStart(false);
            if (r != null && r[2] >= STATE_UNKEPT) {
                loadUnkept(slot, r[2]);
                return;
            }
            done.accept(r != null && r[2] != STATE_NOT_LOADED);
            tell(stateText(slot, r == null ? STATE_NOT_LOADED : r[2]));
        });
    }

    private GameDialog unkept;

    private void loadUnkept(int slot, int result) {
        if (isFinishing() || isDestroyed() || unkept != null && unkept.isShowing()) return;
        unkept = new GameDialog(this).title(R.string.act_load_state).message(getString(R.string.state_not_kept, stateText(slot, result)))
                .button(R.string.opt_cancel, null).button(R.string.load_anyway, () -> loadState(slot, false, 15000, loaded -> {})).destructive();
        holdForDialog(true);
        unkept.setOnDismissListener(x -> holdForDialog(false));
        unkept.show();
    }

    private void tell(String text) { Toast.makeText(getApplicationContext(), text, Toast.LENGTH_LONG).show(); }

    /** `then` gets Native.stateResult() for this slot, or null when there is none after `atMost`. */
    private void whenStateDone(int slot, long atLeast, long atMost, Runnable start, Consumer<int[]> then) {
        final int before = Native.stateResult()[0];
        final long begun = SystemClock.uptimeMillis();
        start.run();
        handler.postDelayed(new Runnable() {
            @Override
            public void run() {
                int[] r = Native.stateResult();
                long passed = SystemClock.uptimeMillis() - begun;
                boolean done = r[0] != before && r[1] == slot;
                if (passed < (done ? atLeast : atMost)) handler.postDelayed(this, 100);
                else then.accept(done ? r : null);
            }
        }, 100);
    }

    private boolean leaveState() { return SafeStart.used("leave_state", prefs.getBoolean("leave_state", false) ? 1 : 0) != 0; }

    // ---- what the game wants to show beside its picture

    private static int news;
    private Rumble rumble;
    private final Hint fastHint = new Hint(Gravity.BOTTOM);  // speech bubbles are at the top
    private int fastShown;
    private String fastButton;

    private static void listen() {
        final Thread t = new Thread(() -> {
            for (int known = 0; ; ) {
                final int now = known = Native.waitForNews(known);
                new Handler(Looper.getMainLooper()).post(() -> {
                    news = now;
                    if (instance != null) instance.showNews();
                });
            }
        }, "news");
        t.setDaemon(true);
        t.start();
    }

    Rumble rumble() {
        if (rumble == null) {
            rumble = new Rumble(this);
            rumble.enabled = prefs.getBoolean("rumble", true);
            rumble.strength(rumbleStrength());
        }
        return rumble;
    }

    int rumbleStrength() { return MenuRules.pick(prefs.getInt("rumble_strength", Rumble.NORMAL), 3, Rumble.NORMAL); }

    private FrameLayout overGame() { return allOnTv() ? onTv.frame() : touch != null && touch.getParent() instanceof FrameLayout ? (FrameLayout) touch.getParent() : null; }

    /** for what belongs to the picture, on the TV or here */
    private FrameLayout overPicture() { return onTv != null && onTv.surface() != null ? onTv.frame() : overGame(); }

    private void showNews() {
        if (!playing || isDestroyed()) return;
        final boolean here = resumed && menusPausing == 0;
        rumble().run(here && (news & Native.RUMBLES) != 0);
        showFastScene(here ? news : 0);
        showSlowHint(here ? news : 0);
        final boolean none = (news & Native.NONE_BETWEEN) != 0;
        if (none && !noneBetween) tell(getString(R.string.fg_error, getString(why(Native.betweenError()))));
        noneBetween = none;
        if ((news & Native.LOSSLESS_FAILED) != 0) {
            final String why = Native.tellFrameGenError();
            if (!why.isEmpty()) tell(getString(R.string.fg_error, getString(why(why))));
        }
        showSounds();
        if (here && lostDisc == null && Native.discLost()) askLostDisc(null);
    }

    // ---- the game's file can't be read any more: its drive is gone

    private static final long TRYING_MS = 3000;
    private GameDialog lostDisc;  // the game is held for it until the file can be read again

    /** `why`: the text for what came of the last try, null before the first one */
    private void askLostDisc(Integer why) {
        if (lostDisc == null) holdForDialog(true);
        final GameDialog before = lostDisc;
        lostDisc = new GameDialog(this).title(R.string.disc_lost_title).message(why != null && why == R.string.disc_lost_damaged ? getString(why) : (why == null ? "" : getString(why) + "\n\n") + getString(R.string.disc_lost_text)).cancelable(false)
                .button(R.string.opt_quit, this::quitApp).button(R.string.folder_try_again, this::tryLostDisc);
        lostDisc.show();
        if (before != null) before.dismiss();
    }

    private void tryLostDisc() {
        // the button comes late: a second press of "Try again" must not end the game
        final GameDialog trying = new GameDialog(this).title(R.string.disc_lost_title).message(R.string.disc_trying).cancelable(false).button(R.string.opt_quit, this::quitApp, false);
        trying.show();
        lostDisc = trying;
        handler.postDelayed(() -> { if (trying.isShowing()) trying.enable(0, true); }, TRYING_MS);
        final Context app = getApplicationContext();
        final Uri file = Uri.parse(prefs.getString(GAME, ""));
        new Thread(() -> {
            final Integer why = renewGame(app, file);
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || !trying.isShowing()) return;
                if (why != null) {
                    askLostDisc(why);
                    return;
                }
                trying.dismiss();
                lostDisc = null;
                holdForDialog(false);
            });
        }, "disc").start();
    }

    /** null: the game goes on */
    private static Integer renewGame(Context c, Uri file) {
        try (ParcelFileDescriptor f = c.getContentResolver().openFileDescriptor(file, "r")) {
            final String why = f == null ? "" : Native.renewGame(nativePath(file, f));
            return why == null ? null : why.equals("disc_lost_damaged") ? R.string.disc_lost_damaged : why.equals("disc_lost_other") || why.equals("game_wrong") ? R.string.disc_lost_other : R.string.disc_lost_still;
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "the game's file: " + CrashReport.kind(e));
            return R.string.disc_lost_still;
        }
    }

    private void showFastScene(int state) {
        final int now = state & Native.SCENE_FAST | (prefs.getBoolean("fast_scene_used", false) ? 0 : state & Native.SCENE_HINT);
        final String button = (now & Native.SCENE_HINT) == 0 ? "" : fastButton();
        if (now == fastShown && button.equals(fastButton)) return;
        fastShown = now;
        fastButton = button;
        final boolean fast = (now & Native.SCENE_FAST) != 0;
        if (fast) prefs.edit().putBoolean("fast_scene_used", true).apply();
        fastHint.show(overPicture(), fast ? getString(R.string.fast_scene_on) : button.isEmpty() ? null : getString(R.string.fast_scene_hint, button));
    }

    private final Hint slowHint = new Hint(Gravity.BOTTOM);
    private boolean slow, slowHintNamesButton, noneBetween;

    /** "Find the best settings" for a few seconds while the game is too slow: what opens the settings, or a tap, starts it */
    private void showSlowHint(int state) {
        final boolean now = (state & Native.SLOW) != 0;
        if (now == slow) return;
        slow = now;
        if (!now) slowHint.hide();
        else if (inPlay() && !SafeStart.on && prefs.getBoolean("slow_hint", true)) placeSlowHint();
    }

    private void placeSlowHint() {
        final String button = touching() ? "" : pads.optionsInUse(this);
        slowHintNamesButton = !button.isEmpty();
        slowHint.show(overGame(), getString(R.string.slow_hint, button.isEmpty() ? getString(R.string.slow_hint_tap) : button, getString(R.string.opt_best)), touch.taken(), this::followSlowHint);
    }

    /** another button in use, or the touch buttons came or went; not under a finger */
    private void renewSlowHint() {
        if (!slowHint.shown()) return;
        if (slowHint.pressed()) handler.postDelayed(this::renewSlowHint, 100);
        else placeSlowHint();
    }

    private void followSlowHint() {
        slowHint.hide();
        BestSettings.offer(this);
    }

    private final Hint soundHint = new Hint(Gravity.BOTTOM, 18, 80);  // above the other
    private String soundsShown = "";
    private final Runnable lookSounds = this::showSounds;

    private void showSounds() {
        handler.removeCallbacks(lookSounds);
        final boolean on = resumed && menusPausing == 0 && prefs.getBoolean("sound_texts", false);
        final StringBuilder all = new StringBuilder();
        if (on)
            for (String s : Native.soundTexts()) {
                final String words = getString(getResources().getIdentifier(s.substring(1), "string", getPackageName()));
                if (all.length() > 0) all.append('\n');
                all.append(s.charAt(0) == '<' ? "« " + words : s.charAt(0) == '>' ? words + " »" : words);
            }
        final String now = all.toString();
        if (!now.equals(soundsShown)) soundHint.show(overPicture(), now.isEmpty() ? null : now);
        soundsShown = now;
        if (on) handler.postDelayed(lookSounds, 100);
    }

    /** the player plays with the buttons on the screen */
    private boolean touching() { return touch != null && touch.used() && touch.shown(); }

    private String fastButton() {
        if (touching()) return "X";
        for (int f : new int[] {InputMapper.FAST, InputMapper.FLIP_TOO, InputMapper.FLIP}) {
            final String name = pads.inUse(this, f);
            if (!name.isEmpty()) return name;
        }
        return "";
    }

    private void handsChanged() {
        if (!playing || touch == null) return;
        pads.touching(touching());
        final InputDevice hands = touch.used() ? null : pads.inUse();
        rumble().setController(hands);
        motion.setController(hands);
        showNews();
        offerSetup();
        lookOptionsHint.run();
        touch.post(this::renewSlowHint);
    }

    private final Hint optionsHint = new Hint(Gravity.TOP);
    private final OnceHint optionsOnce = new OnceHint(8000);
    private final Runnable lookOptionsHint = this::showOptionsHint;

    /** as nothing on the screen tells a player with a controller or a keyboard; after the question about a new controller */
    private void showOptionsHint() {
        handler.removeCallbacks(lookOptionsHint);
        if (prefs.getBoolean("options_hint", false)) return;
        final String name = pads.inUse() == null && !pads.keysUsed() ? "" : pads.optionsInUse(this);
        final boolean free = inPlay() && !touch.shown() && !name.isEmpty() && !setupWaits(pads.inUse());
        final boolean shown = optionsOnce.look(free, SystemClock.uptimeMillis());
        optionsHint.show(overPicture(), shown ? getString(R.string.options_hint, name) : null);
        if (shown) handler.postDelayed(lookOptionsHint, optionsOnce.lasts);
        if (optionsOnce.seen()) prefs.edit().putBoolean("options_hint", true).apply();
    }

    /** nothing lies over the running game */
    private boolean inPlay() { return resumed && openDialogs.isEmpty() && hasWindowFocus() && Native.gameShown() && !touch.editing(); }

    // ---- a controller that is new, and one that is gone

    private GameDialog padLost;

    /** a dialog over the running game: it stands still, and nothing stays pressed */
    void holdForDialog(boolean on) {
        holdGame(on);
        if (!on) return;
        pads.release();
        touch.release();
    }

    private boolean setupWaits(InputDevice d) { return d != null && ControllerSetup.isNew(this, d); }

    private void offerSetup() {
        if (!inPlay() || !setupWaits(pads.inUse())) return;
        handler.post(() -> {
            final InputDevice d = pads.inUse();
            if (!inPlay() || !setupWaits(d)) return;  // it comes when the game has the player's attention again
            ControllerSetup.offer(this, d, this::handsChanged);
        });
    }

    private void padGone() {
        if (!playing || !resumed || padLost != null || Pads.connected() || !Native.gameShown()) return;
        final boolean over = openDialogs.isEmpty();
        if (over) holdForDialog(true);
        final GameDialog d = new GameDialog(this).title(R.string.pad_lost_title).message(R.string.pad_lost_text).button(R.string.opt_ok, null);
        d.setOnDismissListener(x -> {
            padLost = null;
            if (over) holdForDialog(false);
        });
        padLost = d;
        d.show();
    }

    // ---- the device lies face down

    private static final long FACE_DOWN_AWAKE_MS = 10 * 60_000;
    private FaceDown faceDown;
    private boolean lying, lyingLong;  // lyingLong: Android may switch the device off
    private final Runnable faceDownSleep = () -> {
        lyingLong = true;
        keepScreenOn();
        brightness(WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_OFF);
        faceDown.sleep();
    };

    void brightness(float value) {
        final WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (lp.screenBrightness == value) return;
        lp.screenBrightness = value;
        getWindow().setAttributes(lp);
    }

    boolean faceDownOffered() {
        if (tv) return false;
        if (faceDown == null) faceDown = new FaceDown(this, this::lies);
        return faceDown.possible() && !otherScreen();
    }

    /** `saved` or, when there is none, what is usual: a handheld with a second screen stays as it is held. */
    int orientation(int saved) { return MenuRules.pick(saved, 3, otherScreen() ? MenuRules.ORIENT_LANDSCAPE : MenuRules.ORIENT_AUTO); }

    void applyOrientation() {
        if (tv) return;
        int o = orientation(prefs.getInt("screen_orientation", -1));
        setRequestedOrientation(o == MenuRules.ORIENT_LANDSCAPE ? android.content.pm.ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                : o == MenuRules.ORIENT_UPSIDE_DOWN ? android.content.pm.ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE : android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    /** a second one of the device itself */
    boolean otherScreen() { return Displays.other(this, getDisplay().getDisplayId(), false) != null; }

    private void lies(boolean down) {
        if (down == lying) return;
        lying = down;
        lyingLong = false;
        handler.removeCallbacks(faceDownSleep);
        brightness(WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE);
        if (down) handler.postDelayed(faceDownSleep, FACE_DOWN_AWAKE_MS);
        keepScreenOn();
        holdGame(down);
        if (down) {
            pads.release();
            touch.release();
            saveOnLeave();
        } else leaveSaved = false;
    }

    void watchFaceDown() {
        final boolean here = playing && resumed && !tv && prefs.getBoolean("face_down", false) && !otherScreen() && !tvConnected();
        if (faceDown == null && !here) return;
        faceDownOffered();
        faceDown.run(here);
    }

    // ---- shortcuts

    private static boolean muted;

    void shortcut(int function) {
        if (!openDialogs.isEmpty() || !Native.gameShown()) return;
        switch (function) {
            case InputMapper.SAVE_STATE:
                whenStateDone(QUICK_SLOT, 0, 30000, () -> Native.saveState(QUICK_SLOT), r -> say(stateText(QUICK_SLOT, r == null ? STATE_NOT_SAVED : r[2])));
                break;
            case InputMapper.LOAD_STATE:
                read(() -> Native.stateInfo(QUICK_SLOT)[0].equals("1"), (a, there) -> {
                    if (!openDialogs.isEmpty()) return;
                    if (Boolean.TRUE.equals(there)) a.loadState(QUICK_SLOT);
                    else a.say(a.stateLabel(QUICK_SLOT) + ": " + a.getString(R.string.opt_slot_empty));
                });
                break;
            case InputMapper.MUTE:
                muted = !muted;
                Native.setOption("muted", muted ? 1 : 0);
                say(getString(muted ? R.string.sound_off : R.string.sound_on));
                break;
            case InputMapper.LEVEL_MAP: switchMap(); break;
            case InputMapper.NEXT_CHARACTER: if (!Native.mapOpen()) Native.setOption("switch", Native.NEXT_CHARACTER); break;
            case InputMapper.NEXT_PIXL: if (!Native.mapOpen()) Native.setOption("switch", Native.NEXT_PIXL); break;
            default: break;
        }
    }

    static boolean muted() { return muted; }

    private MapOver mapOver;

    boolean levelMap() { return prefs.getBoolean("level_map", true); }

    private void switchMap() {
        if (!Native.mapOpen()) {
            openMap();
            return;
        }
        MenuSounds.play(this, MenuSounds.CANCEL);
        Native.askMap(false);
    }

    void openMap() {
        final FrameLayout over = overPicture();
        if (!levelMap() || SafeStart.on || over == null) return;
        if (mapOver != null && mapOver.getParent() != over) mapGone(mapOver);
        if (mapOver == null) over.addView(mapOver = new MapOver(this, pads), new FrameLayout.LayoutParams(-1, -1));
        Native.askMap(true);
    }

    private void endMap() {
        Native.askMap(false);
        if (mapOver != null) mapGone(mapOver);
    }

    LevelPage levelPageBelow() { return second.levelPage(); }

    void mapGone(MapOver which) {
        which.end();
        if (which.getParent() != null) ((ViewGroup) which.getParent()).removeView(which);
        if (which == mapOver) mapOver = null;
    }

    private void say(String words) { if (!isFinishing() && !isDestroyed()) Toast.makeText(this, words, Toast.LENGTH_SHORT).show(); }

    /** The game waits at its start for the state it goes on from. One that ended the app at once is not tried again. */
    private void goOnWhereLeft() {
        Native.holdStart(true);
        handler.post(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                if (!resumed || !Native.waitsAtStart()) {
                    handler.postDelayed(this, 100);
                    return;
                }
                if (!toGoOn) return;
                toGoOn = false;  // from here on the answer comes in any case, to the activity that is there by then
                read(() -> {
                    final int slot = Native.newestState();
                    return Map.entry(slot, slot == 0 ? "" : Native.stateInfo(slot)[2]);
                }, (a, newest) -> {
                    if (newest == null) Native.holdStart(false);
                    else a.goOn(newest.getKey(), newest.getValue());
                }, a -> Native.holdStart(false));
            }
        });
    }

    private void goOn(int slot, String made) {
        if (slot == 0 || made.equals(prefs.getString("start_skip", ""))) {
            Native.holdStart(false);
            return;
        }
        if (made.equals(prefs.getString("start_trying", ""))) {
            prefs.edit().putString("start_skip", made).remove("start_trying").commit();
            tell(getString(R.string.start_last_unusable));
            Native.holdStart(false);
            return;
        }
        prefs.edit().putString("start_trying", made).commit();
        tell(getString(R.string.start_last_loading));
        final boolean[] givenUp = {false};
        // a device that first gets the known shaders ready can need minutes for it
        loadState(slot, true, Long.MAX_VALUE, loaded -> {
            if (loaded) {
                handler.postDelayed(this::runsFine, RUNS_FINE_MS);
                return;
            }
            final SharedPreferences.Editor e = prefs.edit().remove("start_trying");
            if (!givenUp[0]) e.putString("start_skip", made);
            e.commit();
        });
        jobs.start(R.string.files_reading, PAGE_SLOW_MS, () -> {
            while (Native.readsState()) Thread.sleep(50);
            return true;
        }, (a, read) -> {}, a -> {
            givenUp[0] = true;
            Native.holdStart(false);
        });
    }

    private void runsFine() { if (prefs.contains("start_trying")) prefs.edit().remove("start_trying").commit(); }

    /** Android may end the app any time once it is left, without a word: this is the last chance for a state. */
    private void saveOnLeave() {
        if (!playing) return;
        runsFine();
        if (Native.gameShown() && leaveState()) {
            leaveSaved = true;
            Native.saveOnLeave();
        }
        if (Native.statesWorking()) WorkService.keepForStates(this);
    }

    // the overview of all apps, from where this one can be swiped away, takes the focus first
    private final Runnable leaveCheck = () -> {
        if (leaveSaved || hasWindowFocus()) return;
        for (Dialog d : openDialogs) if (d.isShowing() && d.getWindow() != null && d.getWindow().getDecorView().hasWindowFocus()) return;
        saveOnLeave();
    };

    void focusMoved(boolean here) {
        handler.removeCallbacks(leaveCheck);
        if (here) leaveSaved = false;
        else handler.postDelayed(leaveCheck, 200);
    }

    private void whenWritten(Runnable then) { whenNot(() -> Native.statesWorking() || jobs.changing(), WRITE_WAIT_MS, then); }

    private void whenNot(BooleanSupplier works, long atMost, Runnable then) {
        if (!works.getAsBoolean()) {
            then.run();
            return;
        }
        final GameDialog box = new GameDialog(this).message(R.string.quit_saving).cancelable(false);
        box.show();
        final long until = SystemClock.uptimeMillis() + atMost;
        handler.postDelayed(new Runnable() {
            @Override
            public void run() {
                if (works.getAsBoolean() && SystemClock.uptimeMillis() < until) handler.postDelayed(this, 100);
                else {
                    then.run();
                    box.dismiss();
                }
            }
        }, 100);
    }

    private static int notWritten;  // Native.savesNotWritten(), as the player was told

    private final Runnable memoryCheck = new Runnable() {
        @Override
        public void run() {
            if (isDestroyed()) return;
            final int now = Native.savesNotWritten();
            if (now != notWritten) tell(getString(R.string.game_not_saved));
            notWritten = now;
            if (resumed) {
                android.app.ActivityManager.MemoryInfo m = CrashLogs.memory(MainActivity.this);
                Native.setOption("memory_left", (int) Math.max(0, (m.availMem - m.threshold) >> 20));
                Native.setOption("memory_threshold", (int) (m.threshold >> 20));
            }
            handler.postDelayed(this, 2000);
        }
    };

    private void restart(File clear, boolean all) { restart(clear == null ? new File[0] : new File[] {clear}, all, false); }

    private void restart(File[] clear, boolean all, boolean safe) {
        holdGame(false);  // a save that is being written needs the game to go on
        afterGameSave(() -> whenWritten(() -> whenInFront(() -> startActivity(new Intent(this, RestartActivity.class).putExtra(RestartActivity.EXTRA_PID, Process.myPid())
                .putExtra(RestartActivity.EXTRA_CLEAR, java.util.Arrays.stream(clear).map(File::getAbsolutePath).toArray(String[]::new)).putExtra(RestartActivity.EXTRA_ALL, all).putExtra(RestartActivity.EXTRA_SAFE, safe)))));
    }

    private Runnable onceInFront;

    /** From the background Android does not let an app start itself again: after the Home button it waits for the return. */
    private void whenInFront(Runnable then) {
        if (resumed) then.run();
        else onceInFront = then;
    }

    void askRestart() {
        new GameDialog(this).title(R.string.opt_restart).message(getString(R.string.opt_restart_hint) + (leaveState() ? "" : "\n\n" + getString(R.string.restart_text)))
                .button(R.string.opt_cancel, null).button(R.string.res_restart_now, () -> {
                    if (!leaveState()) {
                        restart(null, false);
                        return;
                    }
                    read(() -> Native.stateInfo(LAST_SESSION)[2], (a, before) -> {
                        a.saveOnLeave();
                        a.whenWritten(() -> a.whenInFront(() -> a.read(() -> Native.stateInfo(LAST_SESSION)[2], (b, now) -> {
                            if (now == null || now.equals(before)) b.askRestartUnsaved();
                            else b.restart(null, false);
                        })));
                    });
                }).show();
    }

    private void askRestartUnsaved() {
        new GameDialog(this).title(R.string.opt_restart).message(getString(R.string.place_not_saved) + "\n\n" + getString(R.string.restart_text))
                .button(R.string.opt_cancel, null).button(R.string.res_restart_now, () -> restart(null, false)).destructive().show();
    }

    private void askRestart(int title, int text, int go, Callable<Boolean> first, File clear, boolean all) {
        new GameDialog(this).title(title).message(text).button(R.string.opt_cancel, null).button(go, () -> change(first, (a, done) -> {
            if (Boolean.TRUE.equals(done)) a.restart(clear, all);
            else a.tellNotSaved();
        })).destructive().show();
    }

    private void tellNotSaved() { new GameDialog(this).message(R.string.folder_not_saved).button(R.string.opt_ok, null).show(); }

    void askSwitchSafe() {
        final boolean safe = !SafeStart.on;
        new GameDialog(this).title(safe ? R.string.crash_safe_mode : R.string.opt_normal_restart)
                .message(getString(safe ? R.string.opt_safe_restart_hint : R.string.opt_normal_restart_hint) + "\n\n" + getString(R.string.restart_text))
                .button(R.string.opt_cancel, null).button(R.string.res_restart_now, () -> restart(new File[0], false, safe)).show();
    }

    /** All that was made from the game. Its own file is the player's, and the saves stay. */
    void askRemoveGame() {
        final File code = new File(getNoBackupFilesDir(), "code");
        new GameDialog(this).title(R.string.remove_game_title).message(R.string.remove_game_text).button(R.string.opt_cancel, null).button(R.string.remove_game_go, () -> change(() -> Folders.deleteLater(this, Folders.STATES), (a, ordered) -> {
            if (!Boolean.TRUE.equals(ordered)) {
                a.tellNotSaved();
                return;
            }
            a.prefs.edit().remove(GAME).remove(GAME_NAME).commit();
            a.restart(new File[] {code, new File(code.getPath() + "-pictures"), new File(a.getCacheDir(), "shaders")}, true, false);
        })).destructive().show();
    }

    void askClearShaders() { askRestart(R.string.opt_shaders, R.string.clear_shaders_text, R.string.clear_shaders_restart, () -> true, new File(getCacheDir(), "shaders"), false); }

    void askDeleteSave() {
        askRestart(R.string.delete_save_title, R.string.delete_save_text, R.string.delete_save_go, () -> Folders.deleteLater(this, Folders.SAVE), null, true);
    }

    void askOtherGame() {
        askRestart(R.string.opt_other_game, R.string.other_game_text, R.string.res_restart_now, () -> prefs.edit().remove(GAME).remove(GAME_NAME).commit(),
                new File(getCacheDir(), "shaders/disc"), true);
    }

    void askResetSettings() {
        askRestart(R.string.reset_settings_title, R.string.reset_settings_text, R.string.reset_settings_go, () -> {
            SharedPreferences.Editor e = prefs.edit();
            for (String k : prefs.getAll().keySet()) if (!KEPT_ON_RESET.contains(k)) e.remove(k);
            return e.commit();
        }, null, false);
    }

    void askRestartForLanguage() {
        holdGame(true);
        GameDialog d = new GameDialog(this).title(R.string.opt_language).message(R.string.language_restart)
                .button(R.string.opt_later, null).button(R.string.res_restart_now, () -> restart(null, false));
        d.setOnDismissListener(x -> holdGame(false));
        d.show();
    }

    // ---- the graphics driver, on Adreno chips

    private File gpuLossNote() { return new File(CrashLogs.work(this), "gpu_lost"); }

    /** The driver that lost the chip in the last run (vk_note_device_lost), or null: its name and, when it was not the system's, its folder. */
    private String[] gpuLoss() {
        final File note = gpuLossNote();
        if (!note.exists() || !GpuDrivers.supported()) return null;
        List<String> lines = new ArrayList<>();
        try {
            lines = java.nio.file.Files.readAllLines(note.toPath());
        } catch (IOException e) {
            Log.w(TAG, "gpu_lost", e);
        }
        while (lines.size() < 3) lines.add("");
        return new String[] {lines.get(1).trim(), lines.get(2).trim()};
    }

    /** After such a run: another driver can be chosen before the game starts. */
    private boolean offerDriverAfterLoss() {
        final String[] loss = gpuLoss();
        if (loss == null) return false;
        ask(a -> a.askDriverAfterLoss(loss));
        return true;
    }

    private void forgetGpuLoss() {
        gpuLossDecided = true;
        final File note = gpuLossNote();
        if (note.exists() && !note.delete()) Log.w(TAG, "not deleted: " + note);
    }

    private void askDriverAfterLoss(String[] loss) {
        String driver = loss[0].isEmpty() ? getString(R.string.gpu_lost_unknown_driver) : loss[0];
        GameDialog d = new GameDialog(this).title(R.string.gpu_lost_title).cancelable(false).button(R.string.gpu_lost_start, () -> driverChosen(true));
        if (loss[1].isEmpty()) d.message(getString(R.string.gpu_lost_system, driver)).button(R.string.gpu_lost_choose, () -> pickDriver(true));
        else d.message(getString(R.string.gpu_lost_custom, driver)).button(R.string.gpu_lost_choose_other, () -> pickDriver(true))
                .button(R.string.gpu_lost_system_driver, () -> {
                    prefs.edit().putString("gpu_driver", "").commit();
                    driverChosen(true);
                });
        d.show();
    }

    /** Has the renderer load the chosen driver. Returns the name of one that did not work at its last start: the system's runs from now on. */
    private String applyDriver() {
        if (!GpuDrivers.supported()) return null;
        GpuDrivers.Driver d = GpuDrivers.find(this, GpuDrivers.chosenId(this, prefs));
        if (d == null) return null;
        final boolean bundled = d.id.startsWith(GpuDrivers.BUNDLED_PREFIX);
        if (bundled) GpuDrivers.removeOldBundled(this, d.id);
        File probe = new File(d.dir, GpuDrivers.PROBE);
        if (probe.delete() && CrashLogs.lastRunDriverFailed(this)) {
            prefs.edit().putString("gpu_driver", "").commit();
            return d.name;
        }
        if (!GpuDrivers.prepareHooks(this)) return null;
        setenv("SUPERPAPERFLIP_GPU_DRIVER_DIR", d.dir.getAbsolutePath() + "/");
        setenv("SUPERPAPERFLIP_GPU_DRIVER_LIB", d.library);
        setenv("SUPERPAPERFLIP_GPU_HOOK_DIR", GpuDrivers.hookDir(this).getAbsolutePath() + "/");
        if (d.turnip()) {
            String gpu = GpuDrivers.gpuModel(), debug = gpu.startsWith("Adreno6") ? "noubwc" : bundled || !d.library.contains("freedreno") ? "" : "gmem";
            if (!debug.isEmpty()) setenv("TU_DEBUG", debug);
            if (bundled && !gpu.startsWith("Adreno6")) setenv("TU_AUTOTUNE_ALGO", "bandwidth");
            boolean hint = bundled && GpuDrivers.needsUbwcHint(prefs);
            if (hint) setenv("FD_DEV_FEATURES", "enable_tp_ubwc_flag_hint=1");
            Log.i(TAG, "Turnip on " + (gpu.isEmpty() ? "an unknown chip" : gpu) + ", TU_DEBUG=" + debug + (hint ? ", with the UBWC hint" : ""));
        }
        try {
            //noinspection ResultOfMethodCallIgnored
            probe.createNewFile();
            setenv("SUPERPAPERFLIP_GPU_DRIVER_PROBE", probe.getAbsolutePath());
        } catch (IOException e) {
            Log.w(TAG, "cannot create " + probe, e);
        }
        return null;
    }

    String driverLabel() {
        GpuDrivers.Driver d = GpuDrivers.find(this, driverId());
        return d != null ? d.name : getString(R.string.gpu_driver_system);
    }

    String driverId() { return GpuDrivers.chosenId(this, prefs); }

    /** Uses this driver ("": the system's) from a restart on, after asking. */
    void useDriver(String id, String name) {
        if (id.equals(driverId())) return;
        new GameDialog(this).title(R.string.opt_gpu_driver).message(getString(R.string.gpu_driver_switch, name)).button(R.string.opt_cancel, null)
                .button(R.string.res_restart_now, () -> restartWithDriver(id)).show();
    }

    private void restartWithDriver(String id) {
        prefs.edit().putString("gpu_driver", id).commit();
        forgetGpuLoss();
        restart(null, false);
    }

    void removeDriver(String id, Runnable refresh) {
        if (!id.equals(driverId())) {
            GpuDrivers.remove(this, id);
            refresh.run();
            return;
        }
        new GameDialog(this).title(R.string.opt_gpu_driver).message(R.string.gpu_driver_remove_active).button(R.string.opt_cancel, null)
                .button(R.string.res_restart_now, () -> {
                    prefs.edit().remove("gpu_driver").commit();
                    File cache = GpuDrivers.pipelineCache(this, id);  // written once more while the game closes
                    GpuDrivers.remove(this, id);                      // the game goes on with what it has loaded
                    restart(cache, false);
                }).destructive().show();
    }

    private Runnable afterDriver;  // runs once the choice is over without a restart

    /** `starts`: it was made before the game's start, which goes on now */
    private void driverChosen(boolean starts) {
        if (starts) {
            forgetGpuLoss();
            answered();
            return;
        }
        Runnable then = afterDriver;
        afterDriver = null;
        if (then != null) then.run();
    }

    void chooseDriver(Runnable then) {
        afterDriver = then;
        pickDriver(false);
    }

    private void pickDriver(boolean starts) {
        if (hasPicker())
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), CHOOSE_DRIVER | (starts ? 1 << WITH : 0));
                if (starts) ask(a -> {});  // its answer comes in any case
                return;
            } catch (ActivityNotFoundException e) {
                Log.w(TAG, "no file chooser: " + e);
            }
        filePage = new FilePage(this, R.string.gpu_driver_install, new String[] {".zip"}, true, f -> {
            if (f != null) installDriver(Uri.fromFile(f), starts);
            else driverChosen(starts);
        });
        filePage.ask();
    }

    private void installDriver(Uri file, boolean starts) {
        fetch(R.string.gpu_driver_installing, file, GpuDrivers.LARGEST, (now, copy, problem) -> {
            if (copy != null) now.installDriver(copy, starts);
            else now.driverInstalled(null, now.getString(problem.equals("too_large") ? R.string.gpu_driver_not_package : why(problem)), starts);
        }, now -> now.driverChosen(starts));
    }

    private void installDriver(File copy, boolean starts) {
        final String[] why = {getString(R.string.why_file)};
        withProgress(R.string.gpu_driver_installing, () -> {
            try {
                return GpuDrivers.install(this, copy);
            } catch (GpuDrivers.Refused e) {
                why[0] = e.getMessage();
                throw e;
            } finally {
                if (!copy.delete()) Log.w(TAG, "not deleted: " + copy);
            }
        }, (now, id) -> now.driverInstalled(id, why[0], starts));
    }

    private void driverInstalled(String id, String why, boolean starts) {
        tellWithin(a -> {
            GpuDrivers.Driver d = GpuDrivers.find(a, id);
            if (d == null) {
                new GameDialog(a).title(R.string.opt_gpu_driver).message(a.getString(R.string.gpu_driver_install_failed, why)).cancelable(false)
                        .button(R.string.opt_ok, () -> a.driverChosen(starts)).show();
                return;
            }
            new GameDialog(a).title(R.string.opt_gpu_driver).message(a.getString(R.string.gpu_driver_installed, d.version.isEmpty() ? d.name : d.name + " (" + d.version + ")"))
                    .cancelable(false).button(R.string.gpu_driver_later, () -> a.driverChosen(starts)).button(R.string.gpu_driver_use_now, () -> a.restartWithDriver(id)).show();
        });
    }

    Pads pads() { return pads; }

    void applyControlsLook() { touch.look(prefs, tv); }

    /** The game stands still behind the editor, which ends with its button or with Back. */
    void editControls() {
        holdForDialog(true);
        touch.edit((layout, opacity) -> {
            prefs.edit().putString(OnscreenControls.layoutKey(prefs), layout).putFloat("onscreen_opacity", opacity).apply();
            holdForDialog(false);
            applyControlsLook();
            tvChanged();
        });
        tvChanged();
    }

    void setLines(int lines) {
        prefs.edit().putInt("res_lines", lines).apply();
        SafeStart.option("lines", lines());
        sizeSurface();
        onTv.sizeSurface();
    }

    /** the lines the game draws; 0: as many as its surface has */
    int lines() {
        final int own = prefs.getInt("res_lines", 0), most = Profiles.lines();
        return own != 0 || most == 0 || pictureLines() <= most ? own : most;
    }

    private boolean redrawn() { return prefs.getBoolean("redrawn", Profiles.redrawn()); }

    String linesName(int lines) {
        if (lines != 0) return lines == 480 ? getString(R.string.res_original, "480p") : lines + "p";
        return getString(R.string.res_auto) + (automaticLines() == 0 ? "" : " (" + automaticLines() + "p)");
    }

    private SurfaceHolder surface;

    // A TV box draws its pages with fewer pixels than the TV has; the game's picture has a size of its own.
    private void sizeSurface() {
        if (!getPackageManager().hasSystemFeature(PackageManager.FEATURE_LEANBACK)) return;
        final Display.Mode mode = getDisplay().getMode();
        final int lines = surfaceLines(mode.getPhysicalHeight());
        surface.setFixedSize(mode.getPhysicalWidth() * lines / mode.getPhysicalHeight(), lines);
    }

    int surfaceLines(int displayLines) {
        final int own = prefs.getInt("res_lines", 0);
        return Math.min(displayLines, Math.max(TV_LINES, own != 0 ? own : Profiles.lines()));
    }

    /** what "Automatic" is where it is less than the screen has, else 0. A TV box that is not known gets no more than TV_LINES. */
    int automaticLines() {
        final int most = Profiles.lines();
        if (most != 0) return pictureLines() > most ? most : 0;
        return (getPackageManager().hasSystemFeature(PackageManager.FEATURE_LEANBACK) || pictureOnTv()) && pictureLines() > TV_LINES ? TV_LINES : 0;
    }

    /** the height of the 16:9 picture on the screen that it is on, in points */
    int pictureLines() {
        final Display.Mode m = pictureDisplay().getMode();
        int w = Math.max(m.getPhysicalWidth(), m.getPhysicalHeight()), h = Math.min(m.getPhysicalWidth(), m.getPhysicalHeight());
        return Math.min(h, w * 9 / 16);
    }

    /** whether the screen has another shape than the game's picture */
    boolean aspectMatters() {
        if (both) return false;
        int w, h;
        final Display on = pictureOnTv() ? onTv.display() : null;
        if (on != null) {
            final Display.Mode m = on.getMode();
            w = m.getPhysicalWidth();
            h = m.getPhysicalHeight();
        } else {
            final Rect r = getWindowManager().getCurrentWindowMetrics().getBounds();
            w = r.width();
            h = r.height();
        }
        return Math.abs(w * 9 - h * 16) > h * 16 / 100;
    }

    // without its row in the options the choice changes nothing: it may have been made on the other side of a foldable
    void applyAspect() { SafeStart.option("tv_aspect", aspectMatters() ? prefs.getInt("tv_aspect", 0) : 0); }

    // ---- a TV that is connected to a phone or a handheld

    int tvRole() { return MenuRules.pick(prefs.getInt("tv_role", Displays.IN_HAND), Displays.PUT_DOWN + 1, Displays.IN_HAND); }

    void setTvRole(int role) {
        prefs.edit().putInt("tv_role", role).apply();
        tvChanged();
    }

    boolean tvConnected() { return onTv != null && onTv.display() != null; }

    /** as it is chosen: while a menu of a device that was put down is open, Android shows that on the TV */
    private boolean pictureOnTv() { return tvConnected() && tvRole() != Displays.TV_COPY; }

    Display pictureDisplay() { return pictureOnTv() ? onTv.display() : getDisplay(); }

    void applyDisplayMode() {
        Lossless.ask(getWindow(), playing && !pictureOnTv() ? lossless.mode(getDisplay()) : 0);
        if (onTv != null) onTv.applyDisplayMode();
    }

    /** an unfolded phone or a tablet without another screen has room for the game and a page below it */
    boolean bothOffered() {
        final Rect r = getWindowManager().getCurrentWindowMetrics().getBounds();
        return !tv && !tvConnected() && !second.there() && AppDensity.large(this) && Displays.roomForBoth(r.width(), r.height());
    }

    /** On at first where the device has a second screen of its own. */
    boolean levelPageUsual() { return second.there(); }
    boolean levelPage() { return prefs.getBoolean("level_page", levelPageUsual()); }
    boolean levelPageShown() { return both || hasSecondScreen() && levelPage(); }
    void applyLevelPage() { SafeStart.option("level_page", both || levelPage() ? 1 : 0); }

    boolean allOnTv() { return onTv != null && onTv.surface() != null && tvRole() == Displays.PUT_DOWN; }

    void tvChanged() {
        if (isDestroyed() || onTv == null) return;
        final boolean here = playing && pictured && resumed && pictureOnTv() && !(tvRole() == Displays.PUT_DOWN && (!openDialogs.isEmpty() || touch.editing()));
        onTv.show(here ? onTv.display() : null);
        lookAtTv();
        watchFaceDown();
        if (openMenu != null) openMenu.displaysChanged();
    }

    /** the picture came to the TV or left it */
    void tvShown() {
        if (!playing || touch == null) return;
        endMap();
        Native.setSurface(onTv.surface() != null ? onTv.surface() : ownSurface);
        lookAtTv();
    }

    private void lookAtTv() {
        if (!playing || touch == null) return;
        final boolean there = onTv.surface() != null, before = both;
        both = !there && bothOffered() && SafeStart.used("both_below", prefs.getBoolean("both_below", false) ? 1 : 0) != 0;
        applyAspect();
        SafeStart.option("lines", lines());  // Automatic may be another on this display
        lossless.apply();
        applyLevelPage();
        pagePlace.setVisibility(there || both ? View.VISIBLE : View.GONE);
        if (both != before) pagePlace.getParent().requestLayout();
        second.place(both || there && tvRole() == Displays.IN_HAND ? pagePlace : null);
        dark.cover(allOnTv());
        for (Hint h : new Hint[] {fastHint, soundHint, optionsHint}) h.move(overPicture());
        placePerf();
    }

    // ---- the game

    private boolean pictured;  // the loading page leaves, or was not needed

    private void play() {
        if (isDestroyed()) return;
        pictured = false;
        final boolean first = !begun;
        final String failedDriver = first ? applyDriver() : null;  // before anything draws
        playing = true;
        screenRoot = null;
        final SurfaceView picture = new SurfaceView(this);
        final FrameLayout over = new FrameLayout(this);  // the buttons and notes, as large as the picture
        final FrameLayout all = new FrameLayout(this) {
            @Override
            protected void onMeasure(int wide, int tall) {
                final int w = MeasureSpec.getSize(wide), h = MeasureSpec.getSize(tall), game = both ? Displays.gameLines(w, h) : h;
                picture.getLayoutParams().height = over.getLayoutParams().height = both ? game : -1;
                pagePlace.getLayoutParams().height = both ? h - game : -1;
                super.onMeasure(wide, tall);
            }
        };
        picture.getHolder().addCallback(this);
        surface = picture.getHolder();
        sizeSurface();
        touch = new TouchView(this, pads::mousePoints, this::handsChanged);
        pads.touching(touching());
        pagePlace = new FrameLayout(this);
        pagePlace.setBackgroundColor(0xFF000000);
        pagePlace.setVisibility(View.GONE);
        dark = new DarkCover(this);
        all.addView(picture, new FrameLayout.LayoutParams(-1, -1, Gravity.TOP));
        all.addView(pagePlace, new FrameLayout.LayoutParams(-1, -1, Gravity.BOTTOM));
        over.addView(touch);
        all.addView(over, new FrameLayout.LayoutParams(-1, -1, Gravity.TOP));
        all.addView(dark);
        perf = null;
        applyPerf();
        if (Native.gameShown()) {
            atFirstPicture();
            PageScene.close(PageScene.PAGES);
        } else showLoading(all);
        setContentView(all);
        hideSystemBars();
        if (resumed) motion.start();
        watchFaceDown();
        keepScreenOn();
        markFront();
        pauseGame();
        tvChanged();
        endMap();
        begun = true;
        if (first) toGoOn = leaveState();
        if (toGoOn) goOnWhereLeft();
        Native.start();
        if (first) listen();
        handler.post(memoryCheck);
        if (!notPlaced.isEmpty())
            new GameDialog(this).title(R.string.backup_title).message(Backup.text(notPlaced)).button(R.string.opt_ok, null).show();
        notPlaced = "";
        if (notDeleted) new GameDialog(this).title(R.string.folder_old_title).message(R.string.folder_not_deleted).button(R.string.opt_ok, null).show();
        notDeleted = false;
        if (failedDriver != null)
            new GameDialog(this).title(R.string.opt_gpu_driver).message(getString(R.string.gpu_driver_failed, failedDriver)).button(R.string.opt_ok, null).show();
    }

    private PerfView perf;

    /** the performance line, as it is chosen */
    void applyPerf() {
        final boolean on = prefs.getBoolean("perf_hud", false);
        if (perf != null && !on) {
            if (perf.getParent() != null) ((ViewGroup) perf.getParent()).removeView(perf);
            perf = null;
            return;
        }
        if (perf == null && on) perf = new PerfView(this, prefs, this::perfSettings);
        placePerf();
        if (perf != null) perf.show();
    }

    /** over the game, or on the other screen while that shows its page */
    void placePerf() {
        if (perf == null) return;
        final FrameLayout page = hasSecondScreen() && prefs.getInt("perf_screen", 0) == 1 ? second.frame() : null, over = page != null ? page : overGame();
        if (over == null || perf.getParent() == over) return;
        if (perf.getParent() != null) ((ViewGroup) perf.getParent()).removeView(perf);
        perf.onPage = page != null;
        over.addView(perf);
    }

    private java.util.List<String> perfSettings() {
        final java.util.List<String> l = new java.util.ArrayList<>();
        final int rate = lossless.rate();
        if (rate != FrameRate.NATIVE) l.add(lossless.shownName(rate));
        if (prefs.getInt("smaa", 0) != 0) l.add("SMAA");
        if (prefs.getInt("fsr", 0) != 0) l.add("FSR 1");
        if (prefs.getInt("paper_shadows", 0) != 0) l.add(getString(R.string.opt_paper_shadows));
        if (prefs.getInt("old_tv", 0) != 0) l.add(getString(R.string.opt_old_tv));
        if (prefs.getInt("sharpening", 0) != 0) l.add(getString(R.string.opt_sharpening) + " " + prefs.getInt("sharpening", 0) + "%");
        if (!redrawn()) l.add(getString(R.string.perf_own_pictures));
        final String driver = Native.gpuDriver();
        if (!driver.isEmpty()) l.add(driver);
        l.add("v" + CrashLogs.appVersion(this));
        return l;
    }

    private void atFirstPicture() {
        pictured = true;
        getWindow().setBackgroundDrawableResource(android.R.color.black);
        MenuSounds.prepare(this);
    }

    private void showLoading(FrameLayout all) {
        LinearLayout box = card();
        TextView detail = cardText("");
        box.addView(statusLine(cardText(getString(R.string.game_starting)), detail));
        ArtProgressBar bar = new ArtProgressBar(this);
        LoadingPage page = new LoadingPage(bannerScreen(box, workFooter(bar, null)), detail, bar);
        setupMusic(musicButton != null ? page.view : null);  // that of the page before goes on
        screenRoot = null;
        all.addView(page.view);
        all.post(new Runnable() {
            private long alone, last = SystemClock.uptimeMillis();

            @Override
            public void run() {
                if (isDestroyed()) return;
                final int started = Native.started();
                final long now = SystemClock.uptimeMillis();
                if (started >= LoadingPage.DONE && resumed) alone += now - last;
                last = now;
                page.show(started);
                if (!Native.gameShown() && alone <= LoadingPage.ALONE_MS) {
                    all.postDelayed(this, resumed ? 30 : 150);
                    return;
                }
                atFirstPicture();
                tvChanged();
                handsChanged();
                setupMusic(null);
                page.view.animate().alpha(0).setDuration(LoadingPage.LEAVE_MS).withEndAction(() -> {
                    all.removeView(page.view);
                    if (menusOpen == 0) PageScene.close(PageScene.PAGES);  // else it is the menu's now
                });
            }
        });
    }

    private void hideSystemBars() {
        final WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        c.hide(WindowInsets.Type.systemBars());
    }

    private void keepScreenOn() {
        final boolean on = resumed && !lyingLong && (playing || WorkService.Work.running() != 0);
        getWindow().setFlags(on ? WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON : 0, WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private void markFront() { FrontMark.put(this, playing && resumed); }

    @Override
    public void surfaceCreated(SurfaceHolder h) {}

    @Override
    public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {
        ownSurface = h.getSurface();
        if (onTv.surface() == null) Native.setSurface(ownSurface);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder h) {
        ownSurface = null;
        if (onTv.surface() == null && (instance == null || instance == this)) Native.setSurface(null);
    }

    @Override
    protected void onStart() {
        super.onStart();
        second.show();
    }

    @Override
    protected void onStop() {
        second.hide();
        super.onStop();
        menuForReturn();
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        leaveSaved = false;
        hideSystemBars();
        keepScreenOn();
        markFront();
        handler.postDelayed(awayCheck, AWAY_RESUME_MS);
        if (playing) {
            onTv.tryAgain();
            tvChanged();
            motion.start();
            if (heldBefore && menusPausing == 0) onMenu();
            heldBefore = false;
            pauseGame();
            MenuMusic.play(this, menusOpen > 0);
        }
        setupMusicGoesOn();
        WorkService.Work.showAgain(getApplicationContext());
        updater.resumed();
        WorkService.Work.takeFinished(this);
        if (openMenu != null && !jobs.working()) openMenu.cameBack();
        final Runnable waiting = onceInFront;
        onceInFront = null;
        if (waiting != null) waiting.run();
    }

    @Override
    protected void onPause() {
        resumed = false;
        handler.removeCallbacks(awayCheck);
        setAway(false);
        markFront();
        if (!isChangingConfigurations()) SetupMusic.stop(this, false);
        if (playing) {
            tvChanged();
            if (!leaveSaved) saveOnLeave();
            motion.stop();
            pads.release();
            touch.release();
            pauseGame();
            Native.bestStop();
            Native.saveCaches();
            MenuMusic.play(this, false);
            if (userLeaves || !getSystemService(android.os.PowerManager.class).isInteractive()) menuForReturn();
        }
        userLeaves = false;
        if (isFinishing()) jobs.gone(this);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        jobs.gone(this);
        heldBefore = playing && !isFinishing() && menusPausing > 0;
        for (Dialog d : new ArrayList<>(openDialogs)) if (openedHere(d)) d.dismiss();
        handler.removeCallbacks(leaveCheck);
        getSystemService(InputManager.class).unregisterInputDeviceListener(this);
        onTv.release();
        if (instance == this) {
            if (mapOver != null) endMap();
            MenuSounds.release();
            instance = null;
        }
        super.onDestroy();
        if (!playing || !isFinishing()) return;
        handler.removeCallbacksAndMessages(null);
        WorkService.endGame();
        playing = false;
    }

    @Override
    public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        lookAtTv();
        if (AppDensity.dpi(this) != dpi) recreate();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        focusMoved(hasFocus);
        handsChanged();
        if (!hasFocus) return;
        hideSystemBars();
        if (notificationsPending) askNotifications();
    }

    private boolean workBackDown;

    @Override
    public boolean dispatchKeyEvent(KeyEvent pressed) {
        final KeyEvent e = InputMapper.own(pressed);
        if (playing) return gameKey(e) || super.dispatchKeyEvent(e);
        if (ignoresInput() || SetupMusic.key(e)) return true;
        // while the code is prepared, Back asks whether to stop
        final boolean work = workCancel != null && workCancel.isShown() && workCancel.isEnabled();
        final KeyEvent k = Pads.pageKey(e, work);
        if (work && k != null && k.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (k.getAction() == KeyEvent.ACTION_UP && workBackDown) workCancel.performClick();
            workBackDown = k.getAction() == KeyEvent.ACTION_DOWN && (workBackDown || k.getRepeatCount() == 0);
            return true;
        }
        return k == null || super.dispatchKeyEvent(k);
    }

    private boolean backDown;  // the remote's or the phone's, pressed here

    private boolean gameKey(KeyEvent e) {
        final int code = e.getKeyCode();
        final boolean down = e.getAction() == KeyEvent.ACTION_DOWN, first = down && e.getRepeatCount() == 0, up = e.getAction() == KeyEvent.ACTION_UP;
        if (code == KeyEvent.KEYCODE_BUTTON_MODE) {  // Home / Guide, where the system passes it on
            if (up && !touch.editing()) onMenu();
            return true;
        }
        if (code == KeyEvent.KEYCODE_BACK && !Pads.isPad(e.getDevice())) {
            if (pads.keys().ownBack(e)) return true;
            if (!Native.gameShown()) return false;
            if (up && backDown && !e.isCanceled()) {
                if (Native.mapOpen()) switchMap();
                else onMenu();
            }
            backDown = first || down && backDown;
            return true;
        }
        if (!pads.key(e)) return false;
        touch.use(false);
        return true;
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (playing && pads.motion(e)) return true;
        if (!playing || !pads.mouse(e)) return super.dispatchGenericMotionEvent(e);
        touch.use(false);
        return true;
    }

    private boolean ownClick;  // of the mouse, until the button is up again

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) ownClick = playing && !Native.mapOpen() && pads.keys().ownClick(e);
        return ownClick || !playing && ignoresInput() || super.dispatchTouchEvent(e);
    }

    @Override
    public void onInputDeviceAdded(int id) {
        if (padLost != null && Pads.connected()) padLost.dismiss();
        pads.show();
        if (playing && resumed) motion.start();
    }

    @Override
    public void onInputDeviceRemoved(int id) {
        final boolean used = pads.gone(id);
        if (playing && resumed) motion.start();
        if (used && (allOnTv() || !touching())) padGone();
    }

    @Override
    public void onInputDeviceChanged(int id) {}
}
