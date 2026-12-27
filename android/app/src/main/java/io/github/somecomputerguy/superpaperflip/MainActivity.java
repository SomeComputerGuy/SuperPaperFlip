package io.github.somecomputerguy.superpaperflip;

import android.Manifest;
import android.app.Activity;
import android.app.Dialog;
import android.app.UiModeManager;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.StateListDrawable;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.FileUtils;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.StatFs;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.text.TextUtils;
import android.text.util.Linkify;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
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

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.function.Consumer;

/** The start pages, and the game. */
public final class MainActivity extends Activity implements SurfaceHolder.Callback, InputManager.InputDeviceListener {
    static final int ALLOW_FILES = 2;
    private static final String TAG = "superpaperflip", GAME = "game";
    private static final int CHOOSE = 1, NOTIFICATIONS = 3, TV_LINES = 1440, LOW_MEMORY_MB = 4608;
    private static final long COMPILE_SPACE = 150L << 20;
    private static final String[] GAME_FILES = {".rvz", ".wbfs", ".iso", ".wia", ".gcz", ".ciso", ".nfs", ".zip", ".7z", ".rar", ".gz", ".xz", ".bz2",
            ".zst", ".tar", ".tgz"};

    static MainActivity instance;
    private static boolean loaded, playing;
    private static boolean opened, ready;  // the player's copy; whether its code is prepared
    private static boolean prepared;       // just now, and a fresh process has to play it
    private static boolean crashOffered;   // once per process

    private final Pads pads = new Pads();
    private final Handler handler = new Handler(Looper.getMainLooper());
    SharedPreferences prefs;
    private Motion motion;
    private TouchView touch;
    private SecondScreen second;
    private boolean resumed, tv;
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
        getWindow().setDecorFitsSystemWindows(false);
        load();
        getSystemService(InputManager.class).registerInputDeviceListener(this, null);
        second = new SecondScreen(this);
        if (playing) play();
        else checkAndStart();
    }

    private void load() {
        if (loaded) return;
        loaded = true;
        setenv("SUPERPAPERFLIP_APP_VERSION", BuildConfig.VERSION_NAME);
        if (BuildConfig.DEBUG) setenv("SUPERPAPERFLIP_PERF_LOG", "1");
        CrashLogs.deleteShared(this, prefs);  // shared in an earlier run
        System.loadLibrary("superpaperflip");
        File work = CrashLogs.work(this);
        // not in the cache folder: Android empties that when storage runs low, and preparing the code again takes minutes
        File code = new File(getNoBackupFilesDir(), "code"), before = new File(getCacheDir(), "code");
        if (!code.exists() && before.exists() && !before.renameTo(code)) Log.w(TAG, "the prepared code stays behind");
        // for tests of the page that shows the preparation: it works in a folder of its own, the prepared code stays
        if (BuildConfig.DEBUG && getIntent().getBooleanExtra("prepare_apart", false)) code = new File(getCacheDir(), "code-apart");
        Native.init(work.getAbsolutePath(), new File(work, "save").getAbsolutePath(), new File(getCacheDir(), "shaders").getAbsolutePath(),
                code.getAbsolutePath());
        CrashLogs.updateInfo(this, prefs);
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

    private final Runnable startNow = this::checkAndStart;

    void checkAndStart() {
        if (WorkService.Work.running() != 0) {  // opened again while it works
            showWorkScreen(WorkService.Work.running());
            return;
        }
        if (WorkService.Work.takeFinished(this) || WorkService.Work.waits()) return;
        if (!opened) {
            String game = prefs.getString(GAME, "");
            if (game.isEmpty()) showSetup(null);
            else open(Uri.parse(game));
            return;
        }
        if (!ready) {
            runCompile();
            return;
        }
        // the game's own sound begins when the pages' music has ended
        setupMusic(null);
        handler.removeCallbacks(startNow);
        if (SetupMusic.fading() > 0) {
            handler.postDelayed(startNow, SetupMusic.fading());
            return;
        }
        // Preparing the code leaves little memory behind for the game on a small device: a fresh process plays it.
        if (prepared) {
            if (resumed) {
                prepared = false;
                startActivity(new Intent(this, RestartActivity.class).putExtra(RestartActivity.EXTRA_PID, Process.myPid()));
            }
            return;
        }
        // the last run ended unexpectedly: offer its log before the game starts (a game that closes
        // again right after loading leaves no time to share it later)
        if (!crashOffered) {
            crashOffered = true;
            boolean inFront = CrashLogs.recordExit(this, prefs, FrontMark.take(this));
            if (CrashLogs.offerNew(this, prefs, inFront, this::checkAndStart)) return;
        }
        play();
    }

    private void open(Uri file) {
        Context app = getApplicationContext();
        String language = getResources().getConfiguration().getLocales().get(0).getLanguage();
        if (WorkService.Work.start(this, WorkService.Work.OPEN, () -> {
            int why = openGame(app, file, language);
            if (why == 0) {
                ready = Native.isPrepared();
                app.getSharedPreferences("settings", MODE_PRIVATE).edit().putString(GAME, file.toString()).commit();
            }
            return why == 0 ? null : String.valueOf(why);
        })) showWorkScreen(WorkService.Work.OPEN);
    }

    /** 0: it is open; else the text that tells the player why not */
    private static int openGame(Context c, Uri file, String language) {
        try (ParcelFileDescriptor f = c.getContentResolver().openFileDescriptor(file, "r")) {
            if (f == null) return R.string.game_unreadable;
            final String why = Native.openGame("fd:" + f.getFd(), language);
            if (why == null) return 0;
            switch (why) {
                case "game_wrong": return R.string.game_wrong;
                case "game_unknown": return R.string.game_unknown;
                default: return R.string.game_unreadable;
            }
        } catch (IOException | SecurityException e) {
            Log.w(TAG, "the game's file", e);
            return R.string.game_unreadable;
        }
    }

    private void runCompile() {
        String full = spaceText();
        if (full != null) {
            showCompileStopped(full);
            return;
        }
        askNotifications();
        if (WorkService.Work.start(this, WorkService.Work.COMPILE, Native::prepare)) showWorkScreen(WorkService.Work.COMPILE);
    }

    private String spaceText() {
        long free = new StatFs(getNoBackupFilesDir().getAbsolutePath()).getAvailableBytes();
        if (free >= COMPILE_SPACE) return null;
        return getString(R.string.space_title) + "\n\n" + getString(R.string.space_text, COMPILE_SPACE >> 20, free >> 20, ((COMPILE_SPACE - free) >> 20) + 1);
    }

    /** A job of WorkService.Work finished (called on the main thread, possibly in a later activity). */
    void workFinished(int kind, String err, boolean cancelled) {
        if (stopDialog != null) {
            stopDialog.dismiss();
            stopDialog = null;
        }
        if (kind == WorkService.Work.OPEN) {
            opened = err == null;
            if (opened) checkAndStart();
            else showSetup(getString(Integer.parseInt(err)));
        } else if (err == null) {
            ready = true;
            prepared = CrashLogs.memory(this).totalMem >> 20 < LOW_MEMORY_MB;
            checkAndStart();
        } else {
            String full = cancelled ? null : spaceText();
            showCompileStopped(full != null ? full : cancelled || err.isEmpty() ? getString(R.string.compile_cancelled) : getString(R.string.compile_failed, err));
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
        return filePage = new FilePage(this, R.string.setup_choose, GAME_FILES, true, f -> { if (f != null) open(Uri.fromFile(f)); });
    }

    private void chooseFromImportDir() {
        File dir = importDir();
        File[] files = dir.listFiles((d, n) -> FilePage.fits(n, GAME_FILES));
        if (files == null || files.length == 0)
            new GameDialog(this).title(R.string.tv_import_title).message(getString(R.string.tv_import_empty, dir.getAbsolutePath())).button(R.string.opt_ok, null).show();
        else if (files.length == 1) open(Uri.fromFile(files[0]));
        else gamePage().show(dir);
    }

    static boolean stub(Context c, Intent i) {
        ComponentName n = i.resolveActivity(c.getPackageManager());
        return n != null && n.getPackageName().contains("frameworkpackagestubs");
    }

    /** whether this device has a file chooser for other apps (many TVs do not) */
    private boolean hasPicker() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        return i.resolveActivity(getPackageManager()) != null && !stub(this, i);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == ALLOW_FILES && filePage != null) filePage.show();
        if (request != CHOOSE || result != RESULT_OK || data == null || data.getData() == null) return;
        try {
            getContentResolver().takePersistableUriPermission(data.getData(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "the file has to be chosen again next time", e);
        }
        open(data.getData());
    }

    /** A TV has no share menu: the files go into a folder the player chooses. */
    void saveFiles(List<File> files, Runnable saved, Runnable cancelled) {
        filePage = new FilePage(this, R.string.folder_choose, null, true, folder -> {
            if (folder == null) {
                cancelled.run();
                return;
            }
            withProgress(R.string.folder_copying, () -> {
                for (File f : files)
                    try (InputStream in = new FileInputStream(f); OutputStream out = new FileOutputStream(new File(folder, f.getName()))) {
                        FileUtils.copy(in, out);
                    }
                return true;
            }, ok -> new GameDialog(this).title(R.string.backup_save_file)
                    .message(ok ? getString(R.string.folder_now, filePage.shown(folder)) : getString(R.string.folder_not_written)).cancelable(false)
                    .button(R.string.opt_ok, ok ? saved : cancelled).show());
        });
        filePage.ask();
    }

    private void withProgress(int message, Callable<Boolean> work, Consumer<Boolean> done) {
        GameDialog progress = new GameDialog(this).message(message).cancelable(false);
        progress.show();
        new Thread(() -> {
            boolean ok = false;
            try {
                ok = work.call();
            } catch (Exception e) {
                Log.w(TAG, "copy", e);
            }
            final boolean result = ok;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                progress.dismiss();
                done.accept(result);
            });
        }, "copy").start();
    }

    // ---- the pages: our banner, below its title a card with text, a progress bar and buttons

    private View screenRoot;
    private PageMotion.Sheets screenSheets;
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
        PageMotion.Sheets sheets = new PageMotion.Sheets(this, banner);
        screenSheets = sheets;
        root.addView(sheets, new FrameLayout.LayoutParams(-1, -1));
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
            @Override protected int getSuggestedMinimumHeight() { return 0; }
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
        sheets.slot = slot;
        sheets.card = card;
        root.addView(slot, new FrameLayout.LayoutParams(0, 0));
        PageMotion.Mark mark = new PageMotion.Mark(this);
        mark.setElevation(1);  // above the corner buttons, which come later
        root.addView(mark, new FrameLayout.LayoutParams(-1, -1));
        if (oneRow) card.setMinimumWidth((int) (360 * d));
        slot.addView(card, new FrameLayout.LayoutParams(oneRow ? -2 : -1, -2, oneRow ? Gravity.TOP | Gravity.CENTER_HORIZONTAL : Gravity.TOP));
        root.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int w = r - l, h = b - t;
            if (w == or - ol && h == ob - ot) return;
            float[] p = BannerFit.place(w, h, 0, 0, w, h);
            sheets.place(p);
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

    private TextView cardButton(int text, View.OnClickListener click, boolean main) {
        TextView b = GameUi.artButton(this, getString(text), click, main);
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
        screenSheets.corners[left ? 0 : 1] = b;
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
        boolean on = SetupMusic.playing();
        musicButton.show(on);
        musicButton.setContentDescription(getString(R.string.setup_music, getString(on ? R.string.opt_on : R.string.opt_off)));
    }

    private void placeCorner(View v, FrameLayout.LayoutParams lp, WindowInsets in, boolean left) {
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
    }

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
        if (tv && picker) box.addView(cardButton(R.string.tv_import_button, v -> chooseFromImportDir(), false));
        View screen = bannerScreen(box, null);
        corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showSetupDetails(problem), true);
        setContentView(corner(screen, R.drawable.setup_help, R.string.menu_about, this::showLicenses, false));
        keepScreenOn();
    }

    private void showSetupDetails(String problem) {
        String text = getString(R.string.setup_welcome);
        if (problem != null) text += "\n\n" + problem;
        if (tv) text += "\n\n" + getString(R.string.tv_setup_text, importDir().getAbsolutePath());
        showInfo(text);
    }

    private void showInfo(String text) {
        new GameDialog(this).title(R.string.setup_details).message(text).within(bannerDialogBox).button(R.string.opt_ok, null).show();
    }

    private void showLicenses() {
        TextView t = new TextView(this);
        t.setTextSize(13);
        t.setTextColor(GameUi.INK);
        t.setLinkTextColor(0xFF1F5FA8);
        t.setTextIsSelectable(!tv);
        t.setText(getString(R.string.app_name) + " " + CrashLogs.versionAndBuild(this) + "\n\n" + Native.licenses());
        if (!tv) Linkify.addLinks(t, Linkify.WEB_URLS);
        List<File> logs = CrashLogs.list(this, prefs);
        new GameDialog(this).title(R.string.menu_about).content(t).within(bannerDialogBox)
                .button(tv ? R.string.crash_save : R.string.crash_share_all, () -> CrashLogs.share(this, prefs, logs, () -> {}, () -> {}), !logs.isEmpty())
                .button(R.string.game_log_share, () -> CrashLogs.askGameLog(this, prefs))
                .button(R.string.opt_ok, null).show();
    }

    private TextView workCancel;
    private GameDialog stopDialog;

    /** How far the work of WorkService.Work is, also when the app is opened again while it runs. */
    private void showWorkScreen(int kind) {
        boolean compile = kind == WorkService.Work.COMPILE;
        LinearLayout box = card();
        TextView detail = cardText("");
        box.addView(statusLine(cardText(getString(compile ? R.string.compile_running : opened || !prefs.contains(GAME) ? R.string.check_running : R.string.game_starting)), detail));
        ArtProgressBar bar = new ArtProgressBar(this);
        bar.setMax(10000);
        workCancel = compile ? GameUi.redButton(cardButton(R.string.opt_cancel, v -> askStopWork(), false)) : null;
        View screen = bannerScreen(box, workFooter(bar, workCancel));
        if (compile) corner(screen, R.drawable.setup_info, R.string.setup_details, () -> showInfo(getString(R.string.compile_info)), false);
        if (compile && WorkService.Work.stopping()) showStopping();
        setupMusic(screen);
        setContentView(screen);
        keepScreenOn();
        final View mine = screenRoot;
        handler.post(new Runnable() {
            @Override
            public void run() {
                if (!compile || WorkService.Work.running() != kind || screenRoot != mine || isDestroyed()) return;
                int done = Native.prepared();
                long s = WorkService.Work.elapsedSeconds();
                bar.setProgress(done, true);
                detail.setText(done > 0 ? getString(R.string.work_detail, WorkService.percent(done), s / 60, s % 60) : getString(R.string.compile_detail_split, s / 60, s % 60));
                musicShown();
                handler.postDelayed(this, 500);
            }
        });
    }

    private void askStopWork() {
        if (stopDialog != null && stopDialog.isShowing() || WorkService.Work.running() == 0) return;
        stopDialog = new GameDialog(this).title(R.string.compile_stop_title).message(R.string.compile_stop_text)
                .button(R.string.work_keep_going, null)
                .button(R.string.work_stop, () -> {
                    WorkService.Work.markCancelled();
                    Native.cancelPreparing();
                    showStopping();
                }).destructive();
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
    }

    static void dialogGone(Dialog d) { openDialogs.remove(d); }

    private boolean openedHere(Dialog d) {
        Context c = d.getContext();
        while (c != this && c instanceof ContextWrapper) c = ((ContextWrapper) c).getBaseContext();
        return c == this;
    }

    // ---- the game

    private void play() {
        if (isDestroyed()) return;
        playing = true;
        screenRoot = null;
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
        if (Native.gameShown()) {
            getWindow().setBackgroundDrawableResource(android.R.color.black);
            PageScene.close(PageScene.PAGES);
        } else showLoading(all);
        setContentView(all);
        hideSystemBars();
        motion = new Motion(this);
        if (resumed) motion.start();
        keepScreenOn();
        markFront();
        Native.setPaused(!resumed);
        Native.start();
    }

    private void showLoading(FrameLayout all) {
        LinearLayout box = card();
        TextView detail = cardText("");
        box.addView(statusLine(cardText(getString(R.string.game_starting)), detail));
        ArtProgressBar bar = new ArtProgressBar(this);
        LoadingPage page = new LoadingPage(bannerScreen(box, workFooter(bar, null)), detail, bar);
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
                getWindow().setBackgroundDrawableResource(android.R.color.black);
                page.view.animate().alpha(0).setDuration(LoadingPage.LEAVE_MS).withEndAction(() -> {
                    all.removeView(page.view);
                    PageScene.close(PageScene.PAGES);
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
        final boolean on = resumed && (playing || WorkService.Work.running() != 0);
        getWindow().setFlags(on ? WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON : 0, WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private void markFront() { FrontMark.put(this, playing && resumed); }

    @Override
    public void surfaceCreated(SurfaceHolder h) {}

    @Override
    public void surfaceChanged(SurfaceHolder h, int format, int width, int height) { Native.setSurface(h.getSurface()); }

    @Override
    public void surfaceDestroyed(SurfaceHolder h) { Native.setSurface(null); }

    @Override
    protected void onStart() {
        super.onStart();
        second.show();
    }

    @Override
    protected void onStop() {
        second.hide();
        super.onStop();
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        hideSystemBars();
        keepScreenOn();
        markFront();
        if (playing) {
            motion.start();
            Native.setPaused(false);
        } else {
            setupMusicGoesOn();
            if (prepared) checkAndStart();
        }
    }

    @Override
    protected void onPause() {
        resumed = false;
        markFront();
        if (!isChangingConfigurations()) SetupMusic.stop(this, false);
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
        handler.removeCallbacks(startNow);
        for (Dialog d : new ArrayList<>(openDialogs)) if (openedHere(d)) d.dismiss();
        getSystemService(InputManager.class).unregisterInputDeviceListener(this);
        if (instance == this) instance = null;
        super.onDestroy();
        if (!playing || !isFinishing()) return;
        // the game cannot start twice in a process
        Native.stop();
        System.exit(0);
    }

    @Override
    public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        if (AppDensity.dpi(this) != dpi) recreate();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus) return;
        hideSystemBars();
        if (notificationsPending) askNotifications();
    }

    private boolean workBackDown;

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        if (playing) {
            if (!pads.key(e)) return super.dispatchKeyEvent(e);
            touch.show(false);
            return true;
        }
        // while the code is prepared, Back asks whether to stop
        final boolean work = workCancel != null && workCancel.isAttachedToWindow() && workCancel.isEnabled();
        final KeyEvent k = Pads.pageKey(e, work);
        if (work && k != null && k.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (k.getAction() == KeyEvent.ACTION_UP && workBackDown) workCancel.performClick();
            workBackDown = k.getAction() == KeyEvent.ACTION_DOWN && (workBackDown || k.getRepeatCount() == 0);
            return true;
        }
        return k == null || super.dispatchKeyEvent(k);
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
}
