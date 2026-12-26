package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.util.Locale;

/** The start page, and the game. */
public final class MainActivity extends Activity implements SurfaceHolder.Callback, InputManager.InputDeviceListener {
    private static final String TAG = "superpaperflip", SETTINGS = "settings", CRASH_SEEN = "crash_seen", GAME = "game";
    private static final int CHOOSE = 1, TV_LINES = 1440;
    private static boolean loaded, playing;

    private final Pads pads = new Pads();
    private Motion motion;
    private TouchView touch;
    private boolean resumed;
    private volatile boolean preparing;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        load();
        getSystemService(InputManager.class).registerInputDeviceListener(this, null);
        if (playing) {
            play();
            return;
        }
        SharedPreferences prefs = getSharedPreferences(SETTINGS, MODE_PRIVATE);
        final String game = prefs.getString(GAME, "");
        File log = CrashLogs.newest(this);
        if (log == null || log.getName().equals(prefs.getString(CRASH_SEEN, ""))) {
            if (game.isEmpty()) startPage(getString(R.string.setup_welcome));
            else open(Uri.parse(game));
            return;
        }
        // the player may want something else than the same crash again
        startPage(getString(R.string.setup_welcome));
        prefs.edit().putString(CRASH_SEEN, log.getName()).apply();
        new AlertDialog.Builder(this).setTitle(R.string.crash_title).setMessage(R.string.crash_text_report)
                .setPositiveButton(R.string.compile_continue, null)
                .setNeutralButton(R.string.crash_share, (d, i) -> CrashLogs.share(this, log)).show();
    }

    private void load() {
        if (loaded) return;
        loaded = true;
        setenv("SUPERPAPERFLIP_APP_VERSION", BuildConfig.VERSION_NAME);
        if (BuildConfig.DEBUG) setenv("SUPERPAPERFLIP_PERF_LOG", "1");
        System.loadLibrary("superpaperflip");
        File work = CrashLogs.work(this);
        // not in the cache folder: Android empties that when storage runs low, and preparing the code again takes minutes
        File code = new File(getNoBackupFilesDir(), "code"), before = new File(getCacheDir(), "code");
        if (!code.exists() && before.exists() && !before.renameTo(code)) Log.w(TAG, "the prepared code stays behind");
        Native.init(work.getAbsolutePath(), new File(work, "save").getAbsolutePath(), new File(getCacheDir(), "shaders").getAbsolutePath(),
                code.getAbsolutePath());
        Native.setCrashInfo("app", "App " + BuildConfig.VERSION_NAME + ", Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + "), "
                + Build.MANUFACTURER + " " + Build.MODEL + "\napp commit " + Native.buildCommit());
    }

    private static void setenv(String k, String v) {
        try {
            Os.setenv(k, v, true);
        } catch (ErrnoException e) {
            Log.w(TAG, "setenv " + k, e);
        }
    }

    // ---- before the game

    /** The start page: what is said, and the button that chooses a file. */
    private void startPage(String words) {
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final LinearLayout page = page();
        page.addView(text(getString(R.string.app_name), 32));
        page.addView(text(words, 18));
        button(page, R.string.setup_choose, v -> choose()).requestFocus();
        button(page, R.string.menu_about, v -> about());
        setContentView(page);
    }

    private void choose() {
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), CHOOSE);
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "no app to choose a file", e);
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != CHOOSE || result != RESULT_OK || data == null || data.getData() == null) return;
        try {
            getContentResolver().takePersistableUriPermission(data.getData(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "the file has to be chosen again next time", e);
        }
        open(data.getData());
    }

    /** Opens the player's copy, prepares its code if need be, and starts it. */
    private void open(Uri file) {
        final LinearLayout page = page();
        final TextView words = text(getString(R.string.compile_running), 18);
        final ProgressBar bar = bar();
        page.addView(new ProgressBar(this));
        setContentView(page);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final Runnable show = new Runnable() {
            @Override
            public void run() {
                bar.setProgress(Native.prepared());
                if (preparing) page.postDelayed(this, 250);
            }
        };
        new Thread(() -> {
            final String why = openGame(file);
            if (why != null) {
                runOnUiThread(() -> startPage(why));
                return;
            }
            if (!Native.isPrepared()) {
                runOnUiThread(() -> {
                    preparing = true;
                    page.removeAllViews();
                    page.addView(words);
                    page.addView(bar, wide());
                    page.addView(text(getString(R.string.compile_info), 14));
                    button(page, R.string.work_stop, v -> Native.cancelPreparing()).requestFocus();
                    show.run();
                });
                final String error = Native.prepare();
                if (error != null) {
                    runOnUiThread(() -> {
                        preparing = false;
                        startPage(error.isEmpty() ? getString(R.string.compile_cancelled) : getString(R.string.compile_failed, error));
                    });
                    return;
                }
            }
            runOnUiThread(() -> {
                preparing = false;
                getSharedPreferences(SETTINGS, MODE_PRIVATE).edit().putString(GAME, file.toString()).apply();
                play();
            });
        }, "setup").start();
    }

    /** null: it is open; else what to tell the player */
    private String openGame(Uri file) {
        try (ParcelFileDescriptor f = getContentResolver().openFileDescriptor(file, "r")) {
            if (f == null) return getString(R.string.game_unreadable);
            final String why = Native.openGame("fd:" + f.getFd(), Locale.getDefault().getLanguage());
            if (why == null) return null;
            switch (why) {
                case "game_wrong": return getString(R.string.game_wrong);
                case "game_unknown": return getString(R.string.game_unknown);
                default: return getString(R.string.game_unreadable);
            }
        } catch (IOException | SecurityException e) {
            Log.w(TAG, "the game's file", e);
            return getString(R.string.game_unreadable);
        }
    }

    // ---- the game

    private void play() {
        if (isDestroyed()) return;
        playing = true;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final FrameLayout all = new FrameLayout(this);
        final SurfaceView picture = new SurfaceView(this);
        picture.getHolder().addCallback(this);
        // A TV box draws its pages with fewer pixels than the TV has. The Shield holds 60 pictures a second everywhere only up to TV_LINES.
        final Display.Mode mode = getDisplay().getMode();
        final int lines = Math.min(mode.getPhysicalHeight(), TV_LINES);
        if (getPackageManager().hasSystemFeature(PackageManager.FEATURE_LEANBACK))
            picture.getHolder().setFixedSize(mode.getPhysicalWidth() * lines / mode.getPhysicalHeight(), lines);
        touch = new TouchView(this);
        all.addView(picture);
        all.addView(touch);
        if (!Native.gameShown()) {
            final LinearLayout wait = page();
            wait.setBackgroundColor(Color.BLACK);
            wait.addView(text(getString(R.string.game_starting), 18));
            final ProgressBar bar = bar();
            wait.addView(bar, wide());
            all.addView(wait);
            final Runnable look = new Runnable() {
                @Override
                public void run() {
                    bar.setProgress(Native.started());
                    if (Native.gameShown()) all.removeView(wait);
                    else if (!isDestroyed()) all.postDelayed(this, 50);
                }
            };
            all.post(look);
        }
        setContentView(all);
        fullscreen();
        motion = new Motion(this);
        if (resumed) motion.start();
        Native.setPaused(!resumed);
        Native.start();
    }

    private void fullscreen() {
        final WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        c.hide(WindowInsets.Type.systemBars());
    }

    @Override
    public void surfaceCreated(SurfaceHolder h) {}

    @Override
    public void surfaceChanged(SurfaceHolder h, int format, int width, int height) { Native.setSurface(h.getSurface()); }

    @Override
    public void surfaceDestroyed(SurfaceHolder h) { Native.setSurface(null); }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (!playing) return;
        fullscreen();
        motion.start();
        Native.setPaused(false);
    }

    @Override
    protected void onPause() {
        resumed = false;
        if (playing) {
            motion.stop();
            pads.release();
            touch.release();
            Native.setPaused(true);
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        getSystemService(InputManager.class).unregisterInputDeviceListener(this);
        super.onDestroy();
        if (!playing || !isFinishing()) return;
        // the game cannot start twice in a process
        Native.stop();
        System.exit(0);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        if (playing && pads.key(e)) {
            touch.show(false);
            return true;
        }
        return super.dispatchKeyEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) { return playing && pads.motion(e) || super.dispatchGenericMotionEvent(e); }

    @Override
    public void onInputDeviceAdded(int id) {
        if (playing && resumed) motion.start();
    }

    @Override
    public void onInputDeviceRemoved(int id) {
        pads.gone(id);
        if (playing && resumed) motion.start();
    }

    @Override
    public void onInputDeviceChanged(int id) {}

    // ---- parts of a page

    private LinearLayout page() {
        final int gap = gap();
        final LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER);
        page.setPadding(gap, gap, gap, gap);
        return page;
    }

    private ProgressBar bar() {
        final ProgressBar b = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        b.setMax(10000);
        return b;
    }

    private static LinearLayout.LayoutParams wide() {
        return new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
    }

    private int gap() { return Math.round(24 * getResources().getDisplayMetrics().density); }

    private Button button(LinearLayout page, int name, View.OnClickListener pressed) {
        final Button b = new Button(this);
        b.setText(name);
        b.setAllCaps(false);
        b.setOnClickListener(pressed);
        final LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        at.topMargin = gap() / 2;
        page.addView(b, at);
        return b;
    }

    private TextView text(String s, int size) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(0xFFFFFFFF);
        t.setGravity(Gravity.CENTER);
        return t;
    }

    private void about() {
        new AlertDialog.Builder(this).setTitle(R.string.menu_about)
                .setMessage(getString(R.string.app_name) + " " + BuildConfig.VERSION_NAME + " (" + Native.buildCommit() + ")\n\n" + Native.licenses())
                .setPositiveButton(R.string.opt_ok, null).show();
    }
}
