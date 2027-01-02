package io.github.somecomputerguy.superpaperflip;

import android.app.Dialog;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.Insets;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.format.DateFormat;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.ViewPropertyAnimator;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.Space;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Random;
import java.util.Set;
import java.util.WeakHashMap;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.BiConsumer;
import java.util.function.Consumer;
import java.util.function.IntConsumer;
import java.util.function.IntFunction;

/** The options in the game: tabs above, a card with rows, below it "Quit" and "Back"; behind them the game's own cast (PageScene). */
final class OptionsMenu extends Dialog {

    /** What the menu consists of: another tab needs only its line here. */
    private final class Tab {
        final int name;
        final Runnable fill;
        TextView view;

        Tab(int name, Runnable fill) {
            this.name = name;
            this.fill = fill;
        }
    }

    private final Tab[] tabs = {new Tab(R.string.opt_saves, this::saves), new Tab(R.string.opt_graphics, this::graphics), new Tab(R.string.opt_group_sound, this::sound), new Tab(R.string.opt_controls, this::controls), new Tab(R.string.opt_game, this::game), new Tab(R.string.opt_mods, this::mods)};

    private static final Random SIDES = new Random();
    private static final Object HEADING = new Object(), TITLE = new Object(), DISABLED = new Object(), DELETE = new Object();
    private static final float CHOSEN_TEXT = 1.12f, CHOSEN_PLATE = 1.08f, CHOSEN_HEIGHT = 1.2f;
    static final float ROW_GAP = 8;
    private static final float ROW_TITLE = 22, ROW_HINT = 17, HEAD_SIZE = 22, HEAD_SIZE_BIG = 24, SECTION_GAP = 16, INDENT = 28;
    private boolean indentNext;
    private static final int CARD_ALPHA = 0xF2, LOADING_MS = 500;

    private static final float CLOSER = 1.02f;  // so much larger than the window is the background, which drifts

    private static int lastTab, slideSide = 1;
    private static volatile Bitmap background;
    private static volatile boolean backgroundRead;

    private final MainActivity a;
    private final float dp, s, tsBase, unit;
    private final RectF pageArea;
    private final int tabH, tabTop, languageAtOpen;
    private float ts;
    private int tab;

    private FrameLayout root;
    private View musicRoom, infoRoom, loading;
    private LinearLayout rows;
    private ScrollView scroll;
    private HorizontalScrollView tabScroll;
    private final TextView[] feet = new TextView[2];

    OptionsMenu(MainActivity a) {
        super(a, android.R.style.Theme_Translucent_NoTitleBar_Fullscreen);
        this.a = a;
        languageAtOpen = AppLanguage.now(a, a.prefs);
        MenuSounds.prepare(a);
        dp = a.getResources().getDisplayMetrics().density;
        tab = MenuRules.pick(lastTab, tabs.length, 0);
        Rect win = a.getWindowManager().getCurrentWindowMetrics().getBounds();
        Insets cut = Insets.NONE;
        WindowInsets wi = a.getWindow().getDecorView().getRootWindowInsets();
        if (wi != null) cut = wi.getInsets(WindowInsets.Type.displayCutout());
        float w = win.width(), h = win.height();
        unit = Math.min(w / 1280f, h / 720f);
        float[] page = MenuRules.pageArea(w, h, unit, cut.top, cut.bottom);
        pageArea = new RectF(cut.left + 64 * unit, page[0], w - cut.right - 64 * unit, page[1]);
        tabTop = Math.round(8 * unit);
        tabH = Math.round(92 * unit);
        s = Math.max(0.75f, Math.min(1f, Math.min(pageArea.width() / dp * 1.25f / 1100f, pageArea.height() / dp * 1.25f / 600f)));
        tsBase = 1 - (1 - s) * 0.6f;
        scaleText();
    }

    private int px(float v) { return Math.round(v * dp * s); }

    private void scaleText() { ts = tsBase * AppDensity.textScale(a.prefs) / a.getResources().getConfiguration().fontScale; }

    private void sp(TextView v, float size) { v.setTextSize(TypedValue.COMPLEX_UNIT_SP, size * ts); }

    // ---- the page

    /** The picture behind everything, just large enough for this window; it is kept for the next time. */
    private static void readBackground(MainActivity a, int w, int h) {
        if (background != null) return;
        new Thread(() -> {
            Bitmap b = null;
            try {
                b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(a.getResources(), R.drawable.menu_background), (d, info, source) -> {
                    float k = Math.min(1, CLOSER * Math.max((float) w / info.getSize().getWidth(), (float) h / info.getSize().getHeight()));
                    d.setTargetSize(Math.round(k * info.getSize().getWidth()), Math.round(k * info.getSize().getHeight()));
                });
            } catch (IOException | OutOfMemoryError e) {
                Log.w("superpaperflip", "the menu's background cannot be read", e);
            }
            background = b;
            backgroundRead = true;
        }, "menu-background").start();
    }

    private static boolean ready() { return backgroundRead && PageScene.there() || Native.sceneFailed(); }

    /** The background, which drifts, and the game's cast before it, which does not move (Scene::place_menu). */
    private final class Cast extends View {
        private final float[] places = new float[9];
        private final Rect box = new Rect();
        private final RectF at = new RectF();
        private final Paint smooth = new Paint(Paint.FILTER_BITMAP_FLAG);

        Cast() { super(OptionsMenu.this.getContext()); }

        private Rect box(View v) {
            box.set(0, 0, v.getWidth(), v.getHeight());
            root.offsetDescendantRectToMyCoords(v, box);
            return box;
        }

        private void place() {
            places[0] = pageArea.left;
            places[1] = pageArea.top + scroll.getTop();
            places[2] = pageArea.width();
            places[3] = scroll.getHeight();
            Rect quit = box(feet[0]);
            places[4] = quit.right;
            places[5] = quit.top;
            places[7] = Math.min(quit.bottom, getHeight()) - quit.top;
            places[6] = box(feet[1]).left - places[4];
            places[8] = tabH * 0.12f;
            Native.placeMenuScene(getWidth(), getHeight(), places);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            Bitmap b = background;
            if (b != null) {
                float k = CLOSER * Math.max((float) getWidth() / b.getWidth(), (float) getHeight() / b.getHeight()), t = PageMotion.seconds();
                float w = k * b.getWidth(), h = k * b.getHeight(), sway = (CLOSER - 1) / 2 / CLOSER;
                float x = (getWidth() - w) / 2 + sway * w * (float) Math.sin(t * 2 * Math.PI / 23), y = (getHeight() - h) / 2 + sway * h * (float) Math.sin(t * 2 * Math.PI / 17);
                at.set(x, y, x + w, y + h);
                canvas.drawBitmap(b, null, at, smooth);
            }
            if (!PageScene.there()) return;
            place();
            PageScene.draw(PageScene.PAGES, canvas, PageMotion.seconds());
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Window w = getWindow();
        w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        w.setWindowAnimations(0);
        w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        w.getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        w.setDecorFitsSystemWindows(false);  // the page keeps clear of the camera hole itself

        root = new FrameLayout(getContext());
        root.setBackgroundColor(a.getColor(R.color.page));
        root.setClipChildren(false);
        root.addView(Fingers.rest(getContext()), new FrameLayout.LayoutParams(-1, -1));
        View cast = new Cast();
        root.addView(cast, new FrameLayout.LayoutParams(-1, -1));
        LinearLayout panel = new LinearLayout(getContext());
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setClipChildren(false);
        panel.setClipToPadding(false);
        FrameLayout.LayoutParams plp = new FrameLayout.LayoutParams(Math.round(pageArea.width()), Math.round(pageArea.height()));
        plp.leftMargin = Math.round(pageArea.left);
        plp.topMargin = Math.round(pageArea.top);
        root.addView(panel, plp);
        addTabs(panel);
        addRows(panel);
        addFeet(panel);
        addCorners();
        PageMotion.Mark mark = new PageMotion.Mark(getContext());
        root.addView(mark, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        addContentView(new PageMotion.Pacer(getContext()) {  // beside the page, which is not visible until it is loaded
            @Override
            void move() {
                if (loading != null && ready()) loaded();
                cast.invalidate();
                mark.move();
            }
        }, new FrameLayout.LayoutParams(0, 0));
        readBackground(a, windowWidth(), a.getWindowManager().getCurrentWindowMetrics().getBounds().height());
        if (!ready()) {
            root.setVisibility(View.INVISIBLE);
            loading = new ProgressBar(getContext());
            loading.setAlpha(0);
            if (before == null) loading.animate().alpha(1).setStartDelay(LOADING_MS);
            addContentView(loading, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        }
        fitToWindow(root);
        WindowInsetsController ic = w.getInsetsController();
        if (ic != null) {
            ic.hide(WindowInsets.Type.systemBars());
            ic.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
        selectTab(tab);
    }

    private void addTabs(LinearLayout panel) {
        LinearLayout top = new LinearLayout(getContext());
        LinearLayout strip = new LinearLayout(getContext());
        strip.setGravity(Gravity.CENTER_VERTICAL);
        tabScroll = new HorizontalScrollView(getContext());
        tabScroll.setHorizontalScrollBarEnabled(false);
        tabScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        tabScroll.setFocusable(false);
        tabScroll.addView(strip, new FrameLayout.LayoutParams(-2, -1));
        for (int i = 0; i < tabs.length; i++) {
            final int t = i;
            TextView v = plate(a.getString(tabs[i].name), () -> changeTab(t, Integer.signum(t - tab)));
            tabs[i].view = v;
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, tabH);
            lp.rightMargin = i < tabs.length - 1 ? Math.round(tabH * 0.12f) : 0;
            strip.addView(v, lp);
        }
        top.addView(musicRoom = new Space(getContext()), new LinearLayout.LayoutParams(0, 0));
        top.addView(tabScroll, new LinearLayout.LayoutParams(0, -1, 1));
        top.addView(infoRoom = new Space(getContext()), new LinearLayout.LayoutParams(0, 0));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, Math.round(tabH * CHOSEN_HEIGHT));
        lp.topMargin = tabTop;
        lp.bottomMargin = Math.round(8 * unit);
        panel.addView(top, lp);
    }

    private void addRows(LinearLayout panel) {
        scroll = new ScrollView(getContext()) {
            @Override public boolean requestChildRectangleOnScreen(View child, Rect r, boolean immediate) {
                return !isLayoutRequested() && super.requestChildRectangleOnScreen(child, r, immediate);
            }

            @Override protected int computeScrollDeltaToGetChildRectOnScreen(Rect r) {
                return super.computeScrollDeltaToGetChildRectOnScreen(new Rect(r.left, r.top - getPaddingTop(), r.right, r.bottom + getPaddingBottom()));
            }
        };
        rows = new LinearLayout(getContext());
        rows.setOrientation(LinearLayout.VERTICAL);
        rows.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            if (anchor != null) scroll.scrollBy(0, anchor.getTop() - anchorTop);
            anchor = null;
        });
        scroll.setFocusable(false);
        scroll.addView(Fingers.over(rows), new FrameLayout.LayoutParams(-1, -2));
        GameUi.themeScroll(scroll);
        Drawable box = GameUi.Plate.box(getContext());
        Rect edge = new Rect();
        box.getPadding(edge);
        box.setAlpha(CARD_ALPHA);
        scroll.setBackground(box);
        scroll.setPadding(edge.left, edge.top, edge.right, edge.bottom);
        scroll.setScrollBarStyle(View.SCROLLBARS_INSIDE_OVERLAY);
        int gutter = GameUi.scrollGutter(getContext());
        rows.setPadding(gutter / 2, px(4), gutter, px(4));
        panel.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
    }

    private void addFeet(LinearLayout panel) {
        LinearLayout bottom = new LinearLayout(getContext());
        feet[0] = GameUi.redButton(plate(a.getString(R.string.opt_quit), this::askQuit));
        feet[1] = plate(a.getString(R.string.opt_back), this::onBackPressed);
        for (TextView f : feet) {
            f.setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);
            Lettering.onAll(f);  // a red button gets its letters anew
        }
        bottom.addView(feet[0], new LinearLayout.LayoutParams(-2, tabH));
        bottom.addView(new Space(getContext()), new LinearLayout.LayoutParams(0, 0, 1));
        bottom.addView(feet[1], new LinearLayout.LayoutParams(-2, tabH));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = lp.bottomMargin = Math.round(10 * unit);
        panel.addView(bottom, lp);
    }

    private void addCorners() {
        ImageView info = new ImageView(getContext());
        GameUi.pictureButton(info, R.drawable.setup_help);
        info.setContentDescription(a.getString(R.string.menu_about));
        addCorner(info, a::showLicenses, false);
        if (!SetupMusic.there()) return;
        GameUi.Speaker music = new GameUi.Speaker(getContext());
        music.show(MenuMusic.wanted(a));
        addCorner(music, () -> {
            MenuMusic.tap(a);
            music.show(MenuMusic.wanted(a));
        }, true);
    }

    private void addCorner(View b, Runnable tap, boolean left) {
        b.setOnClickListener(v -> {
            sound(MenuSounds.DECIDE);
            tap.run();
        });
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(tabH, tabH, Gravity.TOP | (left ? Gravity.LEFT : Gravity.RIGHT));
        root.addView(b, lp);
        b.setOnApplyWindowInsetsListener((v, in) -> {
            int x = a.placeCorner(v, lp, in, left);
            cornerRoom(left ? musicRoom : infoRoom, left ? x + tabH - pageArea.left : pageArea.right - x);
            return in;
        });
    }

    /** the tabs keep away from the buttons in the corners */
    private void cornerRoom(View at, float taken) {
        ViewGroup.LayoutParams lp = at.getLayoutParams();
        int room = Math.max(0, Math.round(taken + tabH * 0.12f));
        if (lp.width == room) return;
        lp.width = room;
        at.setLayoutParams(lp);
        sizeTabs();
    }

    private TextView plate(String text, Runnable run) {
        TextView t = GameUi.artButton(getContext(), text, v -> run.run(), false);
        t.setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);
        t.setPadding(0, 0, 0, 0);
        Lettering.onAll(t);
        return t;
    }

    private void sizeTabs() {
        float avail = pageArea.width() - (tabs.length - 1) * tabH * 0.12f - musicRoom.getLayoutParams().width - infoRoom.getLayoutParams().width, margin = tabH * 0.2f, footMargin = tabH * 0.3f;
        float[] w = new float[tabs.length];
        for (int i = 0; i < tabs.length; i++) w[i] = wide(tabs[i].view);
        float cell = MenuRules.tabCell(w, avail, margin, tabH * 0.46f, CHOSEN_TEXT, CHOSEN_PLATE);
        for (int i = 0; i < tabs.length; i++) {
            boolean on = i == tab;
            TextView v = tabs[i].view;
            float c = cell * (on ? CHOSEN_TEXT : 1);
            v.setTextSize(TypedValue.COMPLEX_UNIT_PX, c);
            ViewGroup.LayoutParams lp = v.getLayoutParams();
            lp.height = Math.round(tabH * (on ? CHOSEN_HEIGHT : 1));
            lp.width = Math.round((w[i] * c + 2 * margin) * (on ? CHOSEN_PLATE : 1));
            v.setLayoutParams(lp);
        }
        for (TextView f : feet) {
            f.setTextSize(TypedValue.COMPLEX_UNIT_PX, cell);
            ViewGroup.LayoutParams lp = f.getLayoutParams();
            lp.width = Math.round(wide(f) * cell + 2 * footMargin);
            f.setLayoutParams(lp);
        }
    }

    /** the width of a text for the size of its letters */
    private static float wide(TextView v) {
        Paint p = new Paint(v.getPaint());
        p.setTextSize(100);
        return p.measureText(v.getText().toString()) / 100;
    }

    // ---- keys and fingers

    private boolean closing;

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && lostFocus) fill();
        if (!hasFocus) lostFocus = true;
        if (hasFocus) fitShape();
    }

    private boolean lostFocus;

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        boolean again = e.getRepeatCount() > 0;
        final Pads.InMenu does = Pads.inMenu(e.getDevice(), code);
        if (does != Pads.InMenu.NONE) {
            if (again) return true;
            if (does == Pads.InMenu.GOES_BACK) onBackPressed();
            else if (does == Pads.InMenu.SELECTS && getCurrentFocus() != null) getCurrentFocus().performClick();
            return true;
        }
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_L1: changeTab((tab + tabs.length - 1) % tabs.length, -1); return true;
            case KeyEvent.KEYCODE_BUTTON_R1: changeTab((tab + 1) % tabs.length, 1); return true;
            case KeyEvent.KEYCODE_BUTTON_START: case KeyEvent.KEYCODE_BUTTON_SELECT:
                if (!again) closeToGame();
                return true;
            case KeyEvent.KEYCODE_BUTTON_MODE: return true;
            default: return super.onKeyDown(code, e);
        }
    }

    @Override
    public boolean onKeyUp(int code, KeyEvent e) {
        return code == KeyEvent.KEYCODE_BUTTON_MODE || super.onKeyUp(code, e);  // Home / Guide only opens the settings, to pause the game
    }

    private static boolean worksHere(KeyEvent e) {
        final Pads.InMenu does = Pads.inMenu(e.getDevice(), e.getKeyCode());
        return does == Pads.InMenu.SELECTS || does == Pads.InMenu.GOES_BACK || e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_L1 || e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_R1;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent pressed) {
        final KeyEvent e = InputMapper.own(pressed);
        final boolean options = a.pads().optionsPressed(e);
        if (e.getAction() == KeyEvent.ACTION_DOWN && a.pads().usedInMenu(e.getDevice()) && ofPad) fill();
        if (e.getAction() == KeyEvent.ACTION_DOWN && late(e.getEventTime(), e.getDownTime()) || closing || MainActivity.ignoresInput()) return true;
        int code = e.getKeyCode();
        if (options && !worksHere(e)) {
            closeToGame();
            return true;
        }
        boolean dpad = e.getAction() == KeyEvent.ACTION_DOWN && (code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN || padDx(code) != 0);
        View before = dpad ? getCurrentFocus() : null;
        if (before != null && e.getRepeatCount() == 0) {
            int row = subRows.contains(before) ? MenuRules.ROW_SUBMENU : before.getTag() == TITLE ? MenuRules.ROW_TITLE : -1;
            int act = row < 0 ? MenuRules.PAD_NONE : MenuRules.padKey(row, padDx(code));
            if (act == MenuRules.PAD_OPEN) {
                before.performClick();
                return true;
            }
            if (act == MenuRules.PAD_BACK) {
                onBackPressed();
                return true;
            }
        }
        boolean r = super.dispatchKeyEvent(e);
        if (before != null && getCurrentFocus() != before) sound(MenuSounds.CURSOR);
        else if (before != null && !r) before.post(() -> { if (!closing && getCurrentFocus() != before) sound(MenuSounds.CURSOR); });
        return r;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) late(e.getEventTime(), e.getDownTime());
        return closing || MainActivity.ignoresInput() || e.getDownTime() <= unanswered || super.dispatchTouchEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (a.pads().movedInMenu(e)) {
            closeToGame();
            return true;
        }
        return MainActivity.ignoresInput() || stickMoved(e) || super.dispatchGenericMotionEvent(e);
    }

    private long unanswered = -1;

    private boolean late(long pressed, long since) {
        unanswered = MenuRules.unanswered(pressed, SystemClock.uptimeMillis(), unanswered);
        return since <= unanswered;
    }

    private static int padDx(int code) { return code == KeyEvent.KEYCODE_DPAD_RIGHT ? 1 : code == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 0; }

    private void sound(int which) { MenuSounds.play(a, which); }

    private void askQuit() {
        sound(MenuSounds.DECIDE);
        new GameDialog(getContext()).title(R.string.opt_quit).message(R.string.quit_confirm)
                .button(R.string.opt_cancel, null)
                .button(R.string.opt_quit, a::quitApp).destructive().show();
    }

    // ---- it slides in and out, and so do the tabs

    private static void slide(View v, float from, float to, int frames, Runnable end) {
        v.animate().cancel();
        v.setTranslationX(from);
        ViewPropertyAnimator an = v.animate().translationX(to).setDuration(MenuRules.frames(frames)).setInterpolator(MenuRules::ease);
        an.withEndAction(end);
        an.start();
    }

    private int windowWidth() { return a.getWindowManager().getCurrentWindowMetrics().getBounds().width(); }

    private void changeTab(int t, int dir) {
        if (t == tab && page == null) return;
        boolean move = t != tab;
        if (move) sound(MenuSounds.TAB);
        selectTab(t);
        if (!move) return;
        slide(rows, dir * rows.getWidth(), 0, MenuRules.TAB_FRAMES, null);
        Native.changeMenuScene();
    }

    private void selectTab(int t) {
        page = null;
        pageStack.clear();
        openers.clear();
        tab = lastTab = t;
        for (int i = 0; i < tabs.length; i++) {
            GameUi.artButton(tabs[i].view, i == t);
            tabs[i].view.setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);
            tabs[i].view.setPadding(0, 0, 0, 0);
            Lettering.onAll(tabs[i].view);
            tabs[i].view.setFocusedByDefault(i == t);
        }
        sizeTabs();
        View v = tabs[t].view;
        if (getCurrentFocus() != null) v.requestFocus();
        tabScroll.post(() -> tabScroll.smoothScrollTo(v.getLeft() - (tabScroll.getWidth() - v.getWidth()) / 2, 0));
        fill();
        scroll.scrollTo(0, 0);
    }

    @Override
    public void onBackPressed() {
        if (page == null) {
            closeToGame();
            return;
        }
        sound(MenuSounds.CANCEL);
        popPage();
    }

    void closeToGame() {
        if (closing) return;
        closing = true;
        if (loading != null || !a.inFront()) {
            dismiss();
            return;
        }
        sound(MenuSounds.CLOSE);
        MenuMusic.fadeOut(MenuRules.frames(MenuRules.CLOSE_FRAMES));
        slideSide = MenuRules.side(SIDES);
        slide(root, root.getTranslationX(), slideSide * windowWidth(), MenuRules.CLOSE_FRAMES, () -> { if (isShowing() && !a.isDestroyed()) dismiss(); });
    }

    @Override
    public void dismiss() {
        if (isShowing() && !a.isDestroyed() && AppLanguage.now(a, a.prefs) != languageAtOpen) a.askRestartForLanguage();
        super.dismiss();
    }

    // ---- the window

    private boolean otherShape;
    private OptionsMenu before;

    OptionsMenu inPlaceOf(OptionsMenu m) {
        before = m;
        return this;
    }

    private void dropBefore() {
        if (before != null) before.dismiss();
        before = null;
    }

    private void fitShape() { if (otherShape && !closing && getWindow().getDecorView().hasWindowFocus()) a.menuAgain(this); }

    @Override
    protected void onStart() {
        super.onStart();
        MainActivity.dialogShown(this);
        a.menuShown(true);
        if (a.inFront() && before == null) {
            slideSide = MenuRules.side(SIDES);
            sound(MenuSounds.OPEN);
            root.setTranslationX(slideSide * windowWidth());
            if (loading == null) slideIn();
        }
        if (loading == null) shownInstead();
        a.getSystemService(InputManager.class).registerInputDeviceListener(devices, null);
    }

    private void loaded() {
        ((ViewGroup) loading.getParent()).removeView(loading);
        loading = null;
        if (closing || !isShowing()) return;
        root.setVisibility(View.VISIBLE);
        tabs[tab].view.requestFocus();
        if (root.getTranslationX() != 0) slideIn();
        shownInstead();
    }

    private void slideIn() { slide(root, root.getTranslationX(), 0, MenuRules.OPEN_FRAMES, null); }

    private void shownInstead() {
        if (before == null) return;
        root.getViewTreeObserver().registerFrameCommitCallback(() -> root.post(this::dropBefore));
        root.invalidate();
    }

    @Override
    protected void onStop() {
        dropBefore();
        rows.removeCallbacks(reloadSounds);
        MainActivity.dialogGone(this);
        a.menuShown(false);
        a.getSystemService(InputManager.class).unregisterInputDeviceListener(devices);
        super.onStop();
    }

    /** The window may be smaller than what it was laid out for (split screen, pop-up): then all of it is shown smaller. */
    private void fitToWindow(View content) {
        Rect win = a.getWindowManager().getCurrentWindowMetrics().getBounds();
        View parent = (View) content.getParent();
        if (parent == null || win.width() <= 0 || win.height() <= 0) return;
        parent.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            if (r - l <= 0 || b - t <= 0) return;
            float fx = (r - l) / (float) win.width(), fy = (b - t) / (float) win.height();
            otherShape = Math.abs(fx - fy) > 0.01f && !win.equals(a.getWindowManager().getCurrentWindowMetrics().getBounds());
            if (otherShape) v.post(this::fitShape);
            boolean same = Math.abs(fx - 1) < 0.01f && Math.abs(fy - 1) < 0.01f || Math.abs(fx - fy) > 0.01f;
            float sx = same ? 1 : fx, sy = same ? 1 : fy;
            if (Math.abs(sx - content.getScaleX()) < 0.005f && Math.abs(sy - content.getScaleY()) < 0.005f) return;
            v.post(() -> {
                content.setLayoutParams(same ? new FrameLayout.LayoutParams(-1, -1) : new FrameLayout.LayoutParams(win.width(), win.height()));
                content.setPivotX(0);
                content.setPivotY(0);
                content.setScaleX(sx);
                content.setScaleY(sy);
            });
        });
    }

    private final InputManager.InputDeviceListener devices = new InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int id) { changed(); }
        @Override public void onInputDeviceRemoved(int id) { changed(); }
        @Override public void onInputDeviceChanged(int id) {}

        private void changed() { if (tabs[tab].name == R.string.opt_controls) fill(); }
    };

    // ---- pages of a tab, and where the selection stays

    private Runnable page;
    private final ArrayDeque<Runnable> pageStack = new ArrayDeque<>();
    private final ArrayDeque<Integer> openers = new ArrayDeque<>();
    private Runnable filledPage;
    private boolean readsStates;  // it shows the save states
    private int filledTab = -1;
    private View anchor;  // the row that keeps its place on the screen when the rows are made again
    private int anchorTop;

    private void openPage(Runnable p) {
        int[] at = focusPath(getCurrentFocus());
        openers.push(at == null ? -1 : at[0]);
        if (page != null) pageStack.push(page);
        page = p;
        fill();
        scroll.scrollTo(0, 0);
        boolean[][] f = focusables();
        int first = MenuRules.firstFocus(f[0], f[1]);
        if (first >= 0) rows.getChildAt(first).requestFocus();
        else rows.getChildAt(0).requestFocus();
    }

    private void popPage() {
        page = pageStack.poll();
        Integer at = openers.poll();
        fill();
        if (at != null && at >= 0 && at < rows.getChildCount()) rows.getChildAt(at).requestFocus();
    }

    private boolean[][] focusables() {
        int n = rows.getChildCount();
        boolean[] can = new boolean[n], delete = new boolean[n];
        for (int i = 0; i < n; i++) {
            View v = rows.getChildAt(i);
            can[i] = v.getTag() != TITLE && v.isEnabled() && v.hasFocusable();
            delete[i] = v.getTag() == DELETE;
        }
        return new boolean[][] {can, delete};
    }

    private static String firstText(View v) {
        if (v instanceof TextView) return String.valueOf(((TextView) v).getText());
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) {
                String t = firstText(((ViewGroup) v).getChildAt(i));
                if (t != null) return t;
            }
        return null;
    }

    /** the row with this text that is nearest to where it was */
    private int rowLike(String label, int at) {
        for (int d = 0; d < rows.getChildCount() + at; d++)
            for (int i = at - d; i <= at + d; i += Math.max(1, 2 * d)) {
                View v = rows.getChildAt(i);
                if (v != null && v.getTag() != HEADING && label.equals(firstText(v))) return i;
            }
        return at;
    }

    private int[] focusPath(View f) {
        if (f == null) return null;
        if (f.getParent() == rows) return new int[] {rows.indexOfChild(f), -1};
        if (!(f.getParent() instanceof ViewGroup) || ((View) f.getParent()).getParent() != rows) return null;
        ViewGroup row = (ViewGroup) f.getParent();
        return new int[] {rows.indexOfChild(row), row.indexOfChild(f)};
    }

    private String displays = "";  // what the page was filled for

    private String displaysNow() { return a.tvConnected() + " " + a.hasSecondScreen() + " " + a.bothOffered(); }

    /** a TV came or went: its rows, too */
    void displaysChanged() { if (isShowing() && !displays.isEmpty() && !displaysNow().equals(displays)) fill(); }

    private void fill() {
        displays = displaysNow();
        boolean same = page == filledPage && tab == filledTab;
        ofPad = false;
        int[] focusAt = same ? focusPath(getCurrentFocus()) : null;
        View row = focusAt != null ? rows.getChildAt(focusAt[0]) : same ? anchor : null;
        int rowAt = rows.indexOfChild(row);
        if (row != null && row.getHeight() > 0) anchorTop = row.getTop();
        rows.removeAllViews();
        values.clear();
        resets = readsStates = false;
        if (page != null) page.run();
        else tabs[tab].fill.run();
        if (resets) resetRow();
        Lettering.onAll(rows);
        sizeValues();
        filledPage = page;
        filledTab = tab;
        if (row != null) rowAt = rowLike(firstText(row), rowAt);
        anchor = rows.getChildAt(rowAt);
        if (focusAt == null || rows.getChildCount() == 0) return;
        View r = rows.getChildAt(Math.min(rowAt, rows.getChildCount() - 1));
        if (focusAt[1] >= 0 && r instanceof ViewGroup && focusAt[1] < ((ViewGroup) r).getChildCount() && ((ViewGroup) r).getChildAt(focusAt[1]).requestFocus()
                || r.requestFocus()) return;
        boolean[][] f = focusables();
        int next = MenuRules.focusFrom(f[0], f[1], rowAt);
        if (next >= 0) rows.getChildAt(next).requestFocus();
    }

    // ---- what there is to set

    private void graphics() {
        group(R.string.opt_group_picture);
        // not in safe mode: it would switch the player's own picture settings on
        if (!SafeStart.on) {
            submenu(row(R.string.opt_best, R.string.opt_best_hint), () -> BestSettings.ask(a, this::fill));
            indentNext = true;
            toggle(R.string.opt_slow_hint, R.string.opt_slow_hint_hint, "slow_hint", true);
        }
        pageRow(R.string.opt_page_res, R.string.opt_page_res_hint, a.linesName(a.prefs.getInt("res_lines", 0)), this::resolutionPage);
        if (a.aspectMatters())
            choice(R.string.opt_aspect, R.string.opt_aspect_hint, a.getResources().getStringArray(R.array.aspect_modes), MenuRules.at(MenuRules.ASPECTS, a.prefs.getInt("tv_aspect", 0)), 0, i -> {
                a.prefs.edit().putInt("tv_aspect", MenuRules.ASPECTS[i]).apply();
                a.applyAspect();
            });
        frameRate();
        pageRow(R.string.opt_page_quality, R.string.opt_page_quality_hint, this::qualityPage);
        pageRow(R.string.opt_page_looks, R.string.opt_page_looks_hint, this::looksPage);
        pageRow(R.string.opt_perf, a.tv ? R.string.opt_perf_hint_tv : R.string.opt_perf_hint, onOff(a.prefs.getBoolean("perf_hud", false)), this::perfPage);
        screens();
        group(R.string.opt_group_more);
        pageRow(R.string.opt_page_advanced, GpuDrivers.supported() ? R.string.opt_page_advanced_hint_driver : Native.vsyncMatters() ? R.string.opt_page_advanced_hint : R.string.opt_page_advanced_hint_no_vsync, this::advancedPage);
    }

    private void frameRate() {
        final int[] rates = a.lossless.rates();
        final int now = MenuRules.at(rates, a.lossless.rate(rates));
        if (rates.length > 1) {
            String[] names = new String[rates.length];
            for (int i = 0; i < names.length; i++) names[i] = Lossless.name(a, rates[i]);
            final String error = FrameRate.builtin(rates[now]) ? Native.betweenError() : "";
            final String wrong = error.isEmpty() ? "" : a.getString(R.string.fg_error, a.getString(MainActivity.why(error))) + "\n";
            choice(rowText(a.getString(R.string.opt_frame_rate), wrong + a.getString(R.string.opt_frame_rate_hint)), names, now, 0, true, i -> a.lossless.choose(rates[i], this::showAgain));
        }
        indentNext = rates.length > 1;
        final int most = Math.round(FrameRate.fastest(a.lossless.display()));
        final boolean fits = FrameRate.values(true, false, a.lossless.display()).length > 1;
        OptionRow r = rowText(a.getString(R.string.fg_title), !fits ? a.getString(R.string.fg_needs_display, most) : a.getString(dllHint()));
        submenu(r, fits ? a.lossless.state() : "", () -> openPage(this::losslessPage));
        if (!fits) dimLast();
    }

    private int dllHint() {
        if (!a.lossless.there()) return R.string.fg_not_installed;
        if (Lossless.known(a)) return Lossless.tested() ? R.string.fg_dll_tested_hint : R.string.fg_dll_untested_hint;
        a.readLater(() -> Lossless.test(a), ifShown(tested -> fill()));
        return R.string.files_reading;
    }

    private void losslessPage() {
        pageTitle(R.string.fg_title);
        if (!a.lossless.there()) {
            note(a.getString(R.string.fg_about));
            submenu(row(R.string.opt_fg_choose_dll, R.string.fg_not_installed), () -> a.lossless.pick(this::showAgain));
            return;
        }
        final boolean live = FrameRate.lossless(a.lossless.rate());
        final String error = Native.frameGenError();
        if (live && !error.isEmpty()) note(a.getString(R.string.fg_error, a.getString(MainActivity.why(error))));
        if (!live) note(a.getString(R.string.fg_needs_rate));
        choice(R.string.opt_fg_network, R.string.opt_fg_network_hint, new String[] {a.getString(R.string.fg_performance), a.getString(R.string.fg_quality)}, a.prefs.getBoolean("fg_quality", false) ? 1 : 0, 0, i -> {
            a.prefs.edit().putBoolean("fg_quality", i == 1).apply();
            a.lossless.apply();
        });
        if (!live) dimLast();
        String[] flows = new String[Lossless.FLOWS.length];
        for (int i = 0; i < flows.length; i++) flows[i] = Lossless.FLOWS[i] + "%";
        choice(R.string.opt_fg_flow, R.string.opt_fg_flow_hint, flows, MenuRules.at(Lossless.FLOWS, a.lossless.flow()), MenuRules.at(Lossless.FLOWS, 50), i -> {
            a.prefs.edit().putInt("fg_flow", Lossless.FLOWS[i]).apply();
            a.lossless.apply();
        });
        if (!live) dimLast();
        toggle(R.string.opt_fg_ui, R.string.opt_fg_ui_hint, "fg_ui_detection", true);
        if (!live) dimLast();
        submenu(row(R.string.opt_fg_choose_dll, dllHint()), () -> a.lossless.pick(this::showAgain));
        deleteRow(R.string.opt_fg_remove_dll, 0, R.string.delete_save_go, () -> new GameDialog(getContext()).title(R.string.opt_fg_remove_dll).message(R.string.opt_fg_remove_confirm)
                .button(R.string.opt_cancel, null).button(R.string.opt_fg_remove_dll, () -> {
                    a.lossless.remove();
                    fill();
                }).destructive().show());
    }

    private String onOff(boolean on) { return a.getString(on ? R.string.opt_on : R.string.opt_off); }

    private void resolutionPage() {
        pageTitle(R.string.opt_page_res);
        int saved = a.prefs.getInt("res_lines", 0);
        String[] names = new String[MenuRules.LINES.length];
        int cur = 0;
        for (int i = 0; i < names.length; i++) {
            names[i] = a.linesName(MenuRules.LINES[i]);
            if (MenuRules.LINES[i] == saved) cur = i;
        }
        choice(R.string.opt_resolution, R.string.opt_resolution_hint, names, cur, 0, i -> a.setLines(MenuRules.LINES[i]));
        if (Native.dynamicResolutionPossible()) toggle(R.string.opt_dyn_res, R.string.opt_dyn_res_hint, "dyn_res", false);
        else {
            row(R.string.opt_dyn_res, R.string.opt_dyn_res_none);
            dimLast();
        }
        choice(R.string.opt_enlarging, R.string.opt_enlarging_hint, new String[] {a.getString(R.string.opt_enlarging_usual), "FSR 1"}, a.prefs.getInt("fsr", 0), 0, i -> setNumber("fsr", i));
    }

    private void pageRows() {
        toggle(R.string.opt_page_boss_hp, R.string.opt_page_boss_hp_hint, "page_boss_hp", false);
        choice(R.string.opt_page_spoilers, R.string.opt_page_spoilers_hint, a.getResources().getStringArray(R.array.page_spoilers), a.prefs.getInt("page_spoilers", 0), 0, i -> setNumber("page_spoilers", i));
    }

    /** What is on which screen; without a row the group is not there either. */
    private void screens() {
        boolean turns = !MainActivity.isTv(a);
        if (!a.bothOffered() && !a.tvConnected() && !a.hasSecondScreen() && !turns) return;
        group(R.string.opt_page_screen);
        if (a.bothOffered()) toggle(R.string.opt_both, R.string.opt_both_hint, "both_below", false);
        if (a.tvConnected())
            choice(R.string.opt_tv_role, R.string.opt_tv_role_hint, a.getResources().getStringArray(R.array.tv_roles), a.tvRole(), Displays.IN_HAND, i -> a.setTvRole(i));
        if (a.hasSecondScreen()) toggle(a.tvConnected() && !a.otherScreen() ? R.string.opt_level_page_here : R.string.opt_level_page, R.string.opt_level_page_hint, "level_page", a.levelPageUsual());
        if (a.levelPageShown()) pageRows();
        if (turns)
            choice(R.string.opt_orientation, R.string.opt_orientation_hint, a.getResources().getStringArray(R.array.orientation_modes), a.orientation(a.prefs.getInt("screen_orientation", -1)), a.orientation(-1), i -> {
                a.prefs.edit().putInt("screen_orientation", i).apply();
                a.applyOrientation();
            });
    }

    private void perfPage() {
        pageTitle(R.string.opt_perf);
        final boolean shown = a.prefs.getBoolean("perf_hud", false);
        toggle(R.string.perf_show, a.tv ? 0 : R.string.perf_drag, "perf_hud", false);
        if (!shown) return;
        if (a.hasSecondScreen()) choice(R.string.opt_perf_screen, 0, a.getResources().getStringArray(R.array.perf_screens), a.prefs.getInt("perf_screen", 0) == 1 ? 1 : 0, 0, i -> {
            a.prefs.edit().putInt("perf_screen", i).apply();
            a.applyPerf();
        });
        final int[] bits = {PerfLine.FPS, PerfLine.FRAME, PerfLine.CPU, PerfLine.GPU, PerfLine.TEMP_CPU, PerfLine.TEMP_GPU, PerfLine.TEMP_BAT, PerfLine.BATTERY, PerfLine.POWER, PerfLine.SETTINGS};
        final int[] names = {R.string.perf_fps, R.string.perf_frame, R.string.perf_cpu, R.string.perf_gpu, R.string.perf_temp_cpu, R.string.perf_temp_gpu, R.string.perf_temp_bat, R.string.perf_battery, R.string.perf_watts, R.string.perf_settings};
        final boolean battery = PerfStats.hasBattery(a);
        final int now = a.prefs.getInt("perf_items", PerfLine.USUAL);
        final String[] onOff = {a.getString(R.string.opt_off), a.getString(R.string.opt_on)};
        for (int i = 0; i < bits.length; i++) {
            final int bit = bits[i];
            if (!battery && (bit & (PerfLine.TEMP_BAT | PerfLine.BATTERY | PerfLine.POWER)) != 0) continue;
            choice(names[i], 0, onOff, (now & bit) != 0 ? 1 : 0, (PerfLine.USUAL & bit) != 0 ? 1 : 0, on -> {
                final int items = a.prefs.getInt("perf_items", PerfLine.USUAL);
                a.prefs.edit().putInt("perf_items", on != 0 ? items | bit : items & ~bit).apply();
                a.applyPerf();
            });
        }
        if (!a.tv) submenu(row(R.string.opt_perf_reset, 0), () -> {
            PerfView.forgetPlace(a.prefs);
            a.applyPerf();
        });
    }

    private void qualityPage() {
        pageTitle(R.string.opt_page_quality);
        String[] strengths = {a.getString(R.string.opt_off), a.getString(R.string.look_light), a.getString(R.string.look_strong)};
        choice(R.string.opt_edge_smoothing, R.string.opt_edge_smoothing_hint, new String[] {a.getString(R.string.opt_off), "SMAA"}, a.prefs.getInt("smaa", 0), 0, i -> setNumber("smaa", i));
        choice(R.string.opt_paper_shadows, R.string.opt_paper_shadows_hint, strengths, a.prefs.getInt("paper_shadows", 0), 0, i -> setNumber("paper_shadows", i));
        choice(R.string.opt_old_tv, R.string.opt_old_tv_hint, strengths, a.prefs.getInt("old_tv", 0), 0, i -> setNumber("old_tv", i));
    }

    private void looksPage() {
        pageTitle(R.string.opt_page_looks);
        int[] around = {70, 75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 125, 130};
        look(R.string.opt_sharpening, R.string.opt_sharpening_hint, "sharpening", new int[] {0, 25, 50, 75, 100}, 0);
        look(R.string.opt_saturation, R.string.opt_saturation_hint, "saturation", new int[] {0, 25, 50, 75, 90, 100, 110, 125, 150, 175, 200}, 100);
        look(R.string.opt_brightness, R.string.opt_brightness_hint, "brightness", around, 100);
        look(R.string.opt_contrast, R.string.opt_contrast_hint, "contrast", around, 100);
        look(R.string.opt_gamma, R.string.opt_gamma_hint, "gamma", around, 100);
        String[] weak = {a.getString(R.string.opt_off), a.getString(R.string.weak_red), a.getString(R.string.weak_green), a.getString(R.string.weak_blue)};
        choice(R.string.opt_colours_apart, R.string.opt_colours_apart_hint, weak, a.prefs.getInt("colours_apart", 0), 0, i -> setNumber("colours_apart", i));
    }

    private void look(int label, int hint, String key, int[] percents, int usual) {
        String[] names = new String[percents.length];
        int now = a.prefs.getInt(key, usual), at = 0, usualAt = 0;
        for (int i = 0; i < percents.length; i++) {
            names[i] = key.equals("sharpening") && percents[i] == 0 ? a.getString(R.string.opt_off) : percents[i] + "%";
            if (percents[i] == now) at = i;
            if (percents[i] == usual) usualAt = i;
        }
        choice(label, hint, names, at, usualAt, i -> setNumber(key, percents[i]));
    }

    private void advancedPage() {
        pageTitle(R.string.opt_page_advanced);
        if (GpuDrivers.supported()) pageRow(R.string.opt_gpu_driver, R.string.opt_gpu_driver_hint, a.driverLabel(), this::driverPage);
        if (Native.vsyncMatters()) toggle(R.string.opt_vsync, R.string.opt_vsync_hint, "vsync", false);
        if (Native.vsyncMatters() && FrameRate.times(a.lossless.rate()) > 1) dimLast();
        toggle(R.string.opt_record_thread, R.string.opt_record_thread_hint, "record_thread", true);
        toggle(R.string.opt_detailed_log, R.string.opt_detailed_log_hint, "detailed_log", false);
        group(R.string.opt_group_delete);
        deleteRow(R.string.opt_shaders, R.string.opt_shaders_hint, R.string.delete_save_go, a::askClearShaders);
    }

    private void driverPage() {
        pageTitle(R.string.opt_gpu_driver);
        note(a.getString(R.string.gpu_driver_about));
        String running = Native.gpuDriver(), chosen = a.driverId();
        if (!running.isEmpty()) note(a.getString(R.string.gpu_driver_running, running));
        if (Native.gpuDriverFailed()) note(a.getString(R.string.gpu_driver_fell_back, a.driverLabel()));
        String system = a.getString(R.string.gpu_driver_system);
        driverRow(system, a.getString(R.string.gpu_driver_system_hint), chosen.isEmpty(), () -> a.useDriver("", system), null);
        GpuDrivers.Driver ours = GpuDrivers.bundled(getContext());
        if (ours != null) driverRow(ours.name + " (" + a.getString(R.string.gpu_driver_bundled) + ")", ours.version, ours.id.equals(chosen), () -> showDriver(ours, chosen, false), null);
        for (GpuDrivers.Driver d : GpuDrivers.list(getContext()))
            driverRow(d.name, d.version, d.id.equals(chosen), () -> showDriver(d, chosen, true), () -> askRemoveDriver(d, chosen));
        submenu(row(R.string.gpu_driver_install, R.string.gpu_driver_install_hint), () -> a.chooseDriver(this::showAgain));
    }

    private void showDriver(GpuDrivers.Driver d, String chosen, boolean own) {
        GameDialog dialog = new GameDialog(getContext()).title(d.name).message(d.version + (d.description.isEmpty() ? "" : "\n\n" + d.description));
        if (own) dialog.button(R.string.gpu_driver_remove, () -> askRemoveDriver(d, chosen)).destructive();
        if (!d.id.equals(chosen)) dialog.button(R.string.gpu_driver_use, () -> a.useDriver(d.id, d.name)).primary();
        dialog.button(R.string.opt_cancel, null).show();
    }

    private void askRemoveDriver(GpuDrivers.Driver d, String chosen) {
        if (d.id.equals(chosen)) {
            a.removeDriver(d.id, this::fill);
            return;
        }
        new GameDialog(getContext()).title(a.getString(R.string.gpu_driver_remove_named, d.name)).message(R.string.gpu_driver_remove_confirm)
                .button(R.string.opt_cancel, null).button(R.string.gpu_driver_remove, () -> a.removeDriver(d.id, this::fill)).destructive().show();
    }

    /** `remove`: for the trash can beside the arrow, or null */
    private void driverRow(String label, String hint, boolean chosen, Runnable press, Runnable remove) {
        LinearLayout r = rowText(label, hint.isEmpty() ? null : hint);
        r.setOnClickListener(x -> {
            sound(MenuSounds.DECIDE);
            press.run();
        });
        int wide = Math.round(valueH() * 1.6f);
        if (remove != null) {
            TextView trash = valueButton("", false, false);
            icon(trash, R.drawable.opt_trash, wide);
            trash.setContentDescription(a.getString(R.string.gpu_driver_remove_named, label));
            trash.setDuplicateParentStateEnabled(false);
            trash.setFocusable(true);
            trash.setOnClickListener(x -> {
                sound(MenuSounds.DECIDE);
                remove.run();
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(wide, valueH());
            lp.rightMargin = px(10);
            r.addView(trash, lp);
            ((OptionRow) r).reach(trash);
        }
        TextView mark = valueButton("", false, !chosen);
        if (chosen) {
            icon(mark, R.drawable.opt_check, wide);
            mark.setContentDescription("\u2713");
        }
        r.addView(mark, new LinearLayout.LayoutParams(wide, valueH()));
    }

    private void icon(TextView on, int picture, int wide) {
        Drawable d = getContext().getDrawable(picture);
        int high = Math.round(valueH() * 0.8f), across = high * d.getIntrinsicWidth() / d.getIntrinsicHeight();
        d.setBounds(0, 0, across, high);
        on.setCompoundDrawables(d, null, null, null);
        on.setPadding((wide - across) / 2, 0, 0, 0);
    }

    private void mods() {
        group(R.string.opt_group_modifiers);
        pageRow(R.string.opt_group_challenge, 0, onOff(a.prefs.getBoolean("hard", false) || a.prefs.getBoolean("other_enemies", false)), this::challengesPage);
        pageRow(R.string.opt_group_cheats, 0, onOff(a.prefs.getBoolean("cheats", false)), this::cheatsPage);
        group(R.string.opt_group_playing);
        if (a.levelMap() && !SafeStart.on) submenu(row(R.string.opt_open_map, 0), () -> {
            closeToGame();
            a.openMap();
        });
        toggle(R.string.page_level_map, R.string.opt_level_map_hint, "level_map", true);
        if (!a.levelPageShown()) pageRows();
        toggle(R.string.opt_free_walk, R.string.opt_free_walk_hint, "free_walk", false);
        toggle(R.string.opt_health_bars, R.string.opt_health_bars_hint, "health_bars", false);
        toggle(R.string.opt_hud_away, R.string.opt_hud_away_hint, "hud_away", false);
        toggle(R.string.opt_no_warning, R.string.opt_no_warning_hint, "no_warning", false);
        toggle(R.string.opt_sound_texts, R.string.opt_sound_texts_hint, "sound_texts", false);
        group(R.string.opt_group_speech);
        toggle(R.string.opt_instant_text, R.string.opt_instant_text_hint, "instant_text", false);
        toggle(R.string.opt_one_is_no, R.string.opt_one_is_no_hint, "one_is_no", false);
        toggle(R.string.opt_talk_on, R.string.opt_talk_on_hint, "talk_on", false);
        group(R.string.opt_group_start);
        toggle(R.string.opt_skip_fade, R.string.opt_skip_fade_hint, "skip_fade", true);
        toggle(R.string.opt_intro_skip, R.string.opt_intro_skip_hint, "intro_skip", false);
        group(R.string.opt_group_picture);
        toggle(R.string.opt_redrawn, R.string.opt_redrawn_hint, "redrawn", Profiles.redrawn());
    }

    private void challengesPage() {
        pageTitle(R.string.opt_group_challenge);
        toggle(R.string.opt_hard, R.string.opt_hard_hint, "hard", false);
        toggle(R.string.opt_other_enemies, R.string.opt_other_enemies_hint, "other_enemies", false);
    }

    private void cheatsPage() {
        pageTitle(R.string.opt_group_cheats);
        note(a.getString(R.string.cheats_backup));
        toggle(R.string.opt_cheats, 0, "cheats", false);
        if (!a.prefs.getBoolean("cheats", false)) return;
        String[] times = {a.getString(R.string.opt_off), "×2", "×5", "×10"};
        int[] each = {1, 2, 5, 10};
        cheat(R.string.opt_cheat_strike, R.string.opt_cheat_strike_hint, "cheat_strike");
        cheat(R.string.opt_cheat_hits, R.string.opt_cheat_hits_hint, "cheat_hits");
        cheat(R.string.opt_cheat_stylish, R.string.opt_cheat_stylish_hint, "cheat_stylish");
        cheat(R.string.opt_cheat_xp, R.string.opt_cheat_xp_hint, "cheat_xp", times, each);
        cheat(R.string.opt_cheat_hp, R.string.opt_cheat_hp_hint, "cheat_hp");
        cheat(R.string.opt_cheat_heal, R.string.opt_cheat_heal_hint, "cheat_heal");
        cheat(R.string.opt_cheat_status, R.string.opt_cheat_status_hint, "cheat_status");
        cheat(R.string.opt_cheat_keep, R.string.opt_cheat_keep_hint, "cheat_keep");
        cheat(R.string.opt_cheat_missed, R.string.opt_cheat_missed_hint, "cheat_missed");
        cheat(R.string.opt_cheat_shop, R.string.opt_cheat_shop_hint, "cheat_shop");
        cheat(R.string.opt_cheat_coins, R.string.opt_cheat_coins_hint, "cheat_coins");
        cheat(R.string.opt_cheat_pickup, R.string.opt_cheat_pickup_hint, "cheat_pickup", times, each);
        cheat(R.string.opt_cheat_tokens, R.string.opt_cheat_tokens_hint, "cheat_tokens");
        cheat(R.string.opt_cheat_flip, R.string.opt_cheat_flip_hint, "cheat_flip");
        cheat(R.string.opt_cheat_speed, R.string.opt_cheat_speed_hint, "cheat_speed", new String[] {a.getString(R.string.opt_off), "×1.5", "×2"}, new int[] {100, 150, 200});
        cheat(R.string.opt_cheat_moon, R.string.opt_cheat_moon_hint, "cheat_moon");
        cheat(R.string.opt_cheat_clock, R.string.opt_cheat_clock_hint, "cheat_clock");
        cheat(R.string.opt_cheat_pit_key, R.string.opt_cheat_pit_key_hint, "cheat_pit_key");
        cheat(R.string.opt_cheat_light, R.string.opt_cheat_light_hint, "cheat_light");
        gift(R.string.opt_give_cards, R.string.opt_give_cards_hint, 1);
        gift(R.string.opt_give_maps, R.string.opt_give_maps_hint, 2);
        gift(R.string.opt_give_strength, R.string.opt_give_strength_hint, 4);
        gift(R.string.opt_give_characters, R.string.opt_give_characters_hint, 8);
        gift(R.string.opt_give_pixls, R.string.opt_give_pixls_hint, 16);
        indentNext = true;
        pageRow(R.string.opt_give_item, R.string.opt_give_item_hint, this::itemsPage);
    }

    private void itemsPage() {
        pageTitle(R.string.opt_give_item);
        String[] all = Native.items();  // number, name, how many are in the bag
        for (int i = 0; i + 2 < all.length; i += 3) {
            final int number = Integer.parseInt(all[i]);
            submenu(rowText(all[i + 1], all[i + 2].equals("0") ? "" : a.getString(R.string.give_item_held, all[i + 2])), () -> {
                if (!Native.giveItem(number)) new GameDialog(getContext()).message(R.string.give_item_full).button(R.string.opt_ok, null).show();
                showAgain();
            });
        }
        if (all.length == 0) note(a.getString(R.string.give_item_no_game));
    }

    /** `what`: mods::Gift */
    private void gift(int label, int hint, int what) {
        indentNext = true;
        submenu(row(label, hint), () -> {
            GameDialog d = new GameDialog(getContext()).title(label);
            if (Native.inRoom()) d.message(R.string.give_text).button(R.string.opt_cancel, null).button(R.string.give_go, () -> Native.setOption("give", what)).show();
            else d.message(R.string.give_item_no_game).button(R.string.opt_ok, null).show();
        });
    }

    private void cheat(int label, int hint, String key) {
        indentNext = true;
        toggle(label, hint, key, false);
    }

    /** One of several values, the first one is the game's own. */
    private void cheat(int label, int hint, String key, String[] names, int[] values) {
        indentNext = true;
        int now = a.prefs.getInt(key, values[0]), at = 0;
        for (int i = 0; i < values.length; i++) if (values[i] == now) at = i;
        choice(label, hint, names, at, 0, i -> {
            a.prefs.edit().putInt(key, values[i]).apply();
            SafeStart.option(key, values[i]);
        });
    }

    // ---- the defaults

    private boolean resets;  // the page has an option with one

    private void usual(OptionRow r, int now, int usual, IntConsumer set) {
        resets |= usual >= 0;
        r.changed(usual < 0 || usual == now ? null : () -> set.accept(usual));
    }

    /** "Reset this page", before what is deleted */
    private void resetRow() {
        int n = rows.getChildCount(), at = n;
        for (int i = 0; i < n; i++)
            if (rows.getChildAt(i).getTag() == HEADING && a.getString(R.string.opt_group_delete).equals(firstText(rows.getChildAt(i)))) at = i;
        deleteRow(R.string.opt_reset_page, R.string.opt_reset_page_hint, R.string.reset_settings_go, this::askResetPage);
        View r = rows.getChildAt(n);
        rows.removeViewAt(n);
        rows.addView(r, at);
    }

    private void askResetPage() {
        StringBuilder names = new StringBuilder();
        List<Runnable> all = new ArrayList<>();
        for (int i = 0; i < rows.getChildCount(); i++) {
            Runnable reset = rows.getChildAt(i) instanceof OptionRow ? ((OptionRow) rows.getChildAt(i)).reset() : null;
            if (reset == null) continue;
            all.add(reset);
            names.append('\n').append(firstText(rows.getChildAt(i)));
        }
        if (all.isEmpty()) {
            new GameDialog(getContext()).title(R.string.opt_reset_page).message(R.string.reset_page_none).button(R.string.opt_ok, null).show();
            return;
        }
        new GameDialog(getContext()).title(R.string.reset_page_title).message(a.getString(R.string.reset_page_text) + "\n" + names)
                .button(R.string.opt_cancel, null)
                .button(R.string.reset_settings_go, () -> {
                    for (Runnable reset : all) reset.run();
                    fill();
                }).destructive().show();
    }

    /** the app reads these itself; the game does not know them */
    private static final java.util.Set<String> OF_THE_APP = java.util.Set.of("low_latency_audio", "leave_state", "rumble", "touch_buzz", "stick_follows", "face_down", "perf_hud", "both_below", "slow_hint", "fg_ui_detection", Updater.AUTO, Updater.PRE);

    private void setNumber(String key, int value) {
        a.prefs.edit().putInt(key, value).apply();
        SafeStart.option(key, value);
    }

    private void set(String key, boolean on) {
        a.prefs.edit().putBoolean(key, on).apply();
        if (!OF_THE_APP.contains(key)) SafeStart.option(key, on ? 1 : 0);
        else if (key.equals("touch_buzz") || key.equals("stick_follows")) a.applyControlsLook();
        else if (key.equals("face_down")) a.watchFaceDown();
        else if (key.equals("perf_hud")) a.applyPerf();
        else if (key.equals("both_below")) a.tvChanged();
        else if (key.equals("fg_ui_detection")) a.lossless.apply();
        else if (key.equals("rumble")) {
            a.rumble().enabled = on;
            if (on) a.rumble().confirm();
        }
    }

    private void controls() {
        group(R.string.opt_group_controller);
        pageRow(R.string.opt_page_controller, R.string.opt_page_controller_hint, this::controllerPage);
        choice(R.string.opt_button_pictures, R.string.opt_button_pictures_hint, a.getResources().getStringArray(R.array.button_pictures), InputMapper.pictures(a.prefs), InputMapper.AUTOMATIC, i -> {
            a.prefs.edit().putInt("button_pictures", i).apply();
            a.pads().show();
        });
        toggle(R.string.opt_hold_again, R.string.opt_hold_again_hint, "hold_again", false);
        rumbleRows();
        if (!a.tv) touch();
        group(R.string.opt_group_keys);
        pageRow(R.string.opt_keys, R.string.opt_keys_hint, usualOrNot(a.pads().keys().map.isUsual()), this::keysPage);
    }

    private void touch() {
        group(R.string.opt_group_touch);
        int mode = OnscreenControls.mode(a.prefs, false);
        choice(R.string.opt_onscreen, R.string.opt_onscreen_hint, a.getResources().getStringArray(R.array.onscreen_modes), mode, OnscreenControls.UNTIL_TOUCHED, i -> {
            a.prefs.edit().putInt("onscreen_mode", i).apply();
            a.applyControlsLook();
        });
        final boolean never = mode == OnscreenControls.NEVER;
        choice(R.string.opt_controls_style, R.string.opt_controls_style_hint, new String[] {a.getString(R.string.controls_classic), a.getString(R.string.controls_flexible)}, OnscreenControls.flexible(a.prefs) ? 1 : 0, 0, i -> {
            a.prefs.edit().putInt("onscreen_style", i).apply();
            a.applyControlsLook();
        });
        if (never) dimLast();
        pageRow(R.string.opt_page_touch, R.string.opt_page_touch_hint, this::touchPage);
        if (never) dimLast();
        choice(R.string.opt_menu_place, R.string.opt_menu_place_hint, a.getResources().getStringArray(R.array.menu_places), OnscreenControls.menuPlace(a.prefs), 0, i -> {
            a.prefs.edit().putInt("menu_place", i).apply();
            a.applyControlsLook();
        });
        if (never) dimLast();
    }

    private void touchPage() {
        pageTitle(R.string.opt_page_touch);
        submenu(row(R.string.opt_controls_edit, R.string.opt_controls_edit_hint), () -> {
            a.editControls();
            dismiss();
        });
        String[] sizes = new String[OnscreenControls.SIZES.length];
        for (int i = 0; i < sizes.length; i++) sizes[i] = a.getString(R.string.opt_volume_percent, OnscreenControls.SIZES[i]);
        choice(R.string.opt_onscreen_size, R.string.opt_onscreen_size_hint, sizes, OnscreenControls.size(a.prefs), OnscreenControls.SIZE_DEFAULT, i -> {
            a.prefs.edit().putInt("onscreen_size", i).apply();
            a.applyControlsLook();
        });
        if (a.rumble().deviceVibrates()) toggle(R.string.opt_touch_buzz, R.string.opt_touch_buzz_hint, "touch_buzz", false);
        toggle(R.string.opt_stick_follows, R.string.opt_stick_follows_hint, "stick_follows", true);
    }

    private void rumbleRows() {
        Rumble rumble = a.rumble();
        if (!rumble.canVibrate()) return;
        toggle(R.string.opt_rumble, a.tv ? 0 : R.string.opt_rumble_hint, "rumble", true);
        if (!a.prefs.getBoolean("rumble", true)) return;
        if (rumble.adjustable())
            choice(row(R.string.opt_rumble_strength, 0), new String[] {a.getString(R.string.rumble_weak), a.getString(R.string.rumble_normal), a.getString(R.string.rumble_strong)},
                    a.rumbleStrength(), Rumble.NORMAL, false, i -> {
                        a.prefs.edit().putInt("rumble_strength", i).apply();
                        rumble.strength(i);
                        rumble.confirm();
                    });
        submenu(row(R.string.opt_rumble_test, 0), rumble::test);
    }

    private boolean ofPad;  // the page is about the controller in use

    private String usualOrNot(boolean usual) { return a.getString(usual ? R.string.opt_buttons_default : R.string.opt_buttons_custom); }

    private void controllerPage() {
        pageTitle(R.string.opt_page_controller);
        ofPad = true;
        InputMapper m = a.pads().map();
        submenu(row(R.string.cs_title, R.string.cs_menu_hint), () -> {
            InputDevice d = a.pads().device();
            if (d != null) ControllerSetup.start(a, d, this::fill);
            else new GameDialog(getContext()).title(R.string.cs_title).message(R.string.cs_no_controller).button(R.string.opt_ok, null).show();
        });
        pageRow(R.string.opt_buttons, R.string.opt_buttons_hint, usualOrNot(m.map.isUsual()), this::buttonsPage);
        pageRow(R.string.opt_sticks, R.string.opt_sticks_hint, usualOrNot(m.usualSticks()), this::sticksPage);
    }

    private StickPicture sticks;  // while its page shows
    private boolean hatHeld;

    private void sticksPage() {
        pageTitle(R.string.opt_sticks);
        StickPicture picture = new StickPicture(getContext(), a.pads().map());
        if (sticks != null) picture.show(sticks.pushed());
        sticks = picture;
        rows.addView(sticks, new LinearLayout.LayoutParams(-1, px(StickPicture.TALL)));
        note(ofPad() + a.getString(R.string.sticks_note));
        for (int side : new int[] {InputMapper.STICK_LEFT, InputMapper.STICK_RIGHT}) {
            group(side == InputMapper.STICK_LEFT ? R.string.stick_left : R.string.stick_right);
            stickRow(R.string.stick_dead, R.string.stick_dead_hint, side, 0, InputMapper.DEAD_MOST);
            stickRow(R.string.stick_full, R.string.stick_full_hint, side + 1, InputMapper.FULL_LEAST, 100);
        }
    }

    private void stickRow(int label, int hint, int which, int least, int most) {
        String[] steps = new String[(most - least) / InputMapper.STICK_STEP + 1];
        for (int i = 0; i < steps.length; i++) steps[i] = a.getString(R.string.opt_volume_percent, least + i * InputMapper.STICK_STEP);
        choice(row(label, hint), steps, (a.pads().map().sticks[which] - least) / InputMapper.STICK_STEP, (InputMapper.USUAL_STICKS[which] - least) / InputMapper.STICK_STEP, false, i -> {
            a.pads().map().setStick(a.prefs, which, least + i * InputMapper.STICK_STEP);
            a.pads().changed();
            fill();
        });
    }

    private boolean sticksShown() { return sticks != null && sticks.isAttachedToWindow(); }

    // The sticks only show how far they are pushed: Android makes presses of the directional pad of what is left.
    private boolean stickMoved(MotionEvent e) {
        if (!Pads.isPad(e.getDevice()) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        boolean other = a.pads().stickUsedInMenu(e);
        if (other && ofPad) fill();
        if (!sticksShown()) return false;
        InputDevice d = a.pads().device();
        if (d != null && d.getId() == e.getDeviceId()) sticks.show(InputMapper.pushed(e));
        boolean hat = e.getAxisValue(MotionEvent.AXIS_HAT_X) != 0 || e.getAxisValue(MotionEvent.AXIS_HAT_Y) != 0, was = hatHeld;
        hatHeld = hat;
        return !hat && !was;
    }

    private String ofPad() {
        ofPad = true;
        InputDevice d = a.pads().device();
        return d != null ? a.getString(R.string.cs_buttons_for, d.getName()) + "\n\n" : "";
    }

    private void functionHead(int function) {
        if (function != InputMapper.FAST) return;
        group(R.string.opt_group_shortcuts);
        note(a.getString(R.string.shortcuts_note));
    }

    private void functionRow(String name, String hint, String button, Runnable pick) {
        LinearLayout r = rowText(name, hint);
        TextView b = valueButton(button, false, true);
        values.put(b, new String[] {button});
        r.addView(b, new LinearLayout.LayoutParams(-2, valueH()));
        r.setOnClickListener(x -> {
            sound(MenuSounds.DECIDE);
            pick.run();
        });
    }

    private void buttonsPage() {
        pageTitle(R.string.opt_buttons);
        note(ofPad() + a.getString(R.string.opt_buttons_note));
        InputMapper m = a.pads().map();
        String[] names = InputMapper.names(a);
        for (final int n : InputMapper.ORDER) {
            functionHead(n);
            functionRow(names[n], null, m.inUse(a, n), () -> pickButton(n, names));
        }
        if (!m.map.isUsual())
            submenu(row(R.string.opt_buttons_reset, 0), () -> {
                m.reset();
                m.save(a.prefs);
                a.pads().changed();
                fill();
            });
    }

    private void pickButton(int i, String[] names) {
        InputMapper now = a.pads().map();
        String button = now.stickPoints(i) ? now.inUse(a, i) : now.placeName(a, now.map.code[i]);
        new GameDialog(getContext()).title(names[i]).message(a.getString(R.string.opt_buttons_press, names[i], button))
                .button(R.string.opt_cancel, null)
                .captureButton((code, from) -> {
                    a.pads().usedInMenu(from);
                    InputMapper m = a.pads().map();
                    if (m.map.shutsSettings(i, code)) {
                        fill();
                        new GameDialog(getContext()).title(names[i]).message(a.getString(R.string.button_settings_stay, m.name(a, code), names[m.function(code)])).button(R.string.opt_ok, null).show();
                    } else take(m.map, i, code, names, c -> m.name(a, c), () -> m.save(a.prefs));
                }).show();
    }

    private void keysPage() {
        pageTitle(R.string.opt_keys);
        note(a.getString(R.string.keys_note) + "\n\n" + a.getString(R.string.mouse_note));
        KeyMap keys = a.pads().keys();
        String[] names = InputMapper.names(a);
        for (final int n : InputMapper.ORDER) {
            if (n == InputMapper.OPTIONS || n == InputMapper.OPTIONS_TOO) continue;
            functionHead(n);
            String now = KeyMap.name(a, keys.map.code[n]), more = keys.more(a, n);
            functionRow(names[n], more.isEmpty() ? null : a.getString(R.string.keys_also, more), now, () -> new GameDialog(getContext()).title(names[n]).message(a.getString(R.string.opt_keys_press, names[n], more.isEmpty() ? now : now + ", " + more))
                    .button(R.string.opt_cancel, null)
                    .captureKey((code, from) -> take(keys.map, n, code, names, c -> KeyMap.name(a, c), () -> keys.save(a.prefs)))
                    .show());
        }
        if (!keys.map.isUsual())
            submenu(row(R.string.opt_buttons_reset, 0), () -> {
                keys.reset();
                keys.save(a.prefs);
                a.pads().changed();
                fill();
            });
    }

    /** Function i gets the button or key; another one may have it, which then loses it or gets one in its place. */
    private void take(ButtonMap map, int i, int code, String[] names, IntFunction<String> name, Runnable save) {
        ButtonMap after = map.after(i, code);
        int loser = map.loses(i, code);
        Runnable go = () -> {
            map.assign(i, code);
            save.run();
            a.pads().changed();
            sound(MenuSounds.DECIDE);
            fill();
        };
        if (loser < 0) {
            go.run();
            return;
        }
        String words = a.getString(R.string.button_taken, name.apply(code), names[loser], names[i]);
        int back = after.waits(loser);
        if (back != 0) words += "\n" + a.getString(R.string.button_back, names[loser], name.apply(back), names[after.owner(back)]);
        new GameDialog(getContext()).title(names[i]).message(words).button(R.string.opt_cancel, null).button(R.string.button_take, go).show();
    }

    private final Runnable reloadSounds = this::reloadSoundsNow;

    private void reloadSoundsNow() {
        if (a.isDestroyed()) return;
        MenuSounds.release();
        MenuSounds.prepare(a);
    }

    private void sound() {
        group(R.string.opt_group_volume);
        volume(R.string.opt_volume, R.string.opt_volume_hint, "volume");
        volume(R.string.opt_music_volume, R.string.opt_music_volume_hint, "music_volume");
        volume(R.string.opt_effects_volume, R.string.opt_effects_volume_hint, "effects_volume");
        String[] boosts = new String[MenuRules.BOOST_MAX + 1];
        for (int i = 0; i < boosts.length; i++) boosts[i] = i == 0 ? a.getString(R.string.opt_off) : a.getString(R.string.opt_audio_boost_db, i);
        choice(row(R.string.opt_audio_boost, R.string.opt_audio_boost_hint), boosts, MenuRules.boost(a.prefs.getInt("audio_boost_db", 0)), 0, false, i -> {
            a.prefs.edit().putInt("audio_boost_db", i).apply();
            a.applySound();
            rows.removeCallbacks(reloadSounds);
            rows.postDelayed(reloadSounds, 400);
        });
        group(R.string.opt_group_speakers);
        toggle(R.string.opt_mono, R.string.opt_mono_hint, "mono", false);
        toggle(R.string.opt_low_latency_audio, R.string.opt_low_latency_audio_hint, "low_latency_audio", false);
    }

    private void game() {
        group(R.string.opt_group_text);
        choice(R.string.opt_language, R.string.opt_language_hint, AppLanguage.NAMES, AppLanguage.now(a, a.prefs), -1,
                i -> a.prefs.edit().putString("language", AppLanguage.LANGUAGES[i]).commit());
        String[] sizes = new String[AppDensity.TEXT_SIZES.length];
        for (int i = 0; i < sizes.length; i++) sizes[i] = a.getString(R.string.opt_volume_percent, AppDensity.TEXT_SIZES[i]);
        choice(R.string.opt_text_size, R.string.opt_text_size_hint, sizes, AppDensity.textSize(a.prefs), AppDensity.TEXT_DEFAULT, i -> {
            a.prefs.edit().putInt("text_size", i).apply();
            scaleText();
        });
        if (a.faceDownOffered()) {
            group(R.string.opt_group_playing);
            toggle(R.string.opt_face_down, R.string.opt_face_down_hint, "face_down", false);
        }
        group(R.string.opt_group_files);
        note(a.getString(R.string.game_in_use, a.gameVersion()));
        submenu(row(R.string.opt_check_game, R.string.opt_check_game_hint), () -> GameCheck.ask(a, () -> {}));
        submenu(row(R.string.opt_other_game, R.string.opt_other_game_hint), a::askOtherGame);
        submenu(row(R.string.folders_title, R.string.folders_hint), () -> readFolders(() -> openPage(foldersPage)));
        if (BuildConfig.UPDATES) {
            group(R.string.opt_group_updates);
            toggle(R.string.opt_auto_update, R.string.opt_auto_update_hint, Updater.AUTO, false);
            submenu(rowText(a.getString(R.string.opt_check_updates), a.getString(R.string.opt_check_updates_hint, Updater.OWN)), a.updater::ask);
            toggle(R.string.opt_update_pre, R.string.opt_update_pre_hint, Updater.PRE, Updater.USUAL_PRE);
        }
        group(R.string.opt_group_trouble);
        if (SafeStart.on) submenu(row(R.string.opt_normal_restart, R.string.opt_normal_restart_hint), a::askSwitchSafe);
        else {
            submenu(row(R.string.opt_restart, R.string.opt_restart_hint), a::askRestart);
            submenu(row(R.string.opt_safe_restart, R.string.opt_safe_restart_hint), a::askSwitchSafe);
        }
        deleteRow(R.string.opt_reset_settings, R.string.opt_reset_settings_hint, R.string.reset_settings_go, a::askResetSettings);
        group(R.string.opt_group_delete);
        deleteRow(R.string.opt_remove_game, R.string.opt_remove_game_hint, R.string.remove_game_go, a::askRemoveGame);
    }

    // ---- saves

    private static final int[] AUTO_STATE_MINUTES = {0, 2, 5, 10};
    private static final int OWN_SLOTS = 5, ALL_SLOTS = 10;  // runtime/src/states.h
    private static final int PICTURE_TIME = 5;
    private static final long STATES_WAIT_MS = 5000;

    private void saves() {
        group(R.string.opt_group_saving);
        submenu(row(R.string.opt_page_states, 0), () -> readStates(() -> openPage(this::statesPage)));
        int minutes = a.prefs.getInt("auto_state", 0), cur = 0;
        for (int i = 0; i < AUTO_STATE_MINUTES.length; i++) if (AUTO_STATE_MINUTES[i] == minutes) cur = i;
        choice(R.string.opt_auto_state, R.string.opt_auto_state_hint, a.getResources().getStringArray(R.array.auto_state_modes), cur, 0, i -> {
            a.prefs.edit().putInt("auto_state", AUTO_STATE_MINUTES[i]).apply();
            SafeStart.option("auto_state", AUTO_STATE_MINUTES[i]);
        });
        toggle(R.string.opt_leave_state, R.string.opt_leave_state_hint, "leave_state", false);
        submenu(row(R.string.opt_kept_saves, R.string.opt_kept_saves_hint), () -> read(Native::backupKept, all -> {
            kept = all;
            openPage(this::keptPage);
        }));
        submenu(row(R.string.opt_title, R.string.opt_title_hint), () -> new GameDialog(getContext()).title(R.string.opt_title).message(R.string.restart_text)
                .button(R.string.opt_cancel, null).button(R.string.opt_title_go, () -> {
                    Native.toTitle();
                    closeToGame();
                }).destructive().show());
        if (!Native.inRoom()) dimLast();
        submenu(row(R.string.opt_new_game, R.string.opt_new_game_hint), this::askNewGame);
        if (!Native.inRoom()) dimLast();
        submenu(row(R.string.opt_export, R.string.opt_export_hint), a.backup::make);
        pageRow(R.string.opt_import, R.string.opt_import_hint, this::restorePage);
        group(R.string.opt_group_delete);
        deleteRow(R.string.opt_delete_save, R.string.opt_delete_save_hint, R.string.delete_save_go, a::askDeleteSave);
    }

    /** The game itself begins it, in a file that holds no save. */
    private void askNewGame() {
        read(Native::freeFile, this::askNewGame);
    }

    private void askNewGame(int free) {
        GameDialog d = new GameDialog(getContext()).title(R.string.opt_new_game);
        if (free == 0) d.message(R.string.new_game_none).button(R.string.opt_ok, null).show();
        else d.message(a.getString(R.string.new_game_free, free) + "\n\n" + a.getString(R.string.restart_text)).button(R.string.opt_cancel, null).button(R.string.opt_title_go, () -> {
            Native.toTitle();
            closeToGame();
        }).destructive().show();
    }

    private final Runnable foldersPage = this::fillFolders;

    private void fillFolders() {
        pageTitle(R.string.folders_title);
        a.folderMenu = () -> { if (isShowing() && filledPage == foldersPage) readFolders(this::fill); };
        for (int i = 0; i < FolderPage.LABELS.length; i++) {
            final int kind = i;
            submenu(rowText(a.getString(FolderPage.LABELS[kind]), a.folderPage.place(kind)), () -> a.folderPage.show(kind));
        }
        if (!oldFolders.isEmpty()) group(R.string.folder_old);
        for (Object[] o : oldFolders) {
            final int kind = (int) o[0];
            final java.io.File at = (java.io.File) o[1];
            if ((boolean) o[2]) submenu(rowText(a.getString(FolderPage.LABELS[kind]), a.getString(R.string.folder_newer_files, a.folderPage.shown(at))), () -> a.folderPage.changeTo(kind, at));
            else deleteRow(rowText(a.getString(FolderPage.LABELS[kind]), a.folderPage.shown(at)), a.getString(FolderPage.LABELS[kind]), R.string.delete_save_go, () -> a.folderPage.deleteOld(kind, at));
        }
    }

    private void restorePage() {
        pageTitle(R.string.opt_import);
        submenu(row(R.string.backup_choose_files, 0), a.backup::chooseFiles);
        submenu(row(R.string.backup_dolphin, R.string.backup_dolphin_hint), a.backup::chooseFolder);
    }

    private String[] kept = {};  // Native.backupKept(), and below Native.stateInfo() of each slot from 1 on, as they were read last
    private String[][] states = {};  // with the time of its picture
    private java.util.List<Object[]> oldFolders = java.util.List.of();  // Folders.old()

    /** `then` only if the same page is still shown */
    private <T> void read(Callable<T> files, Consumer<T> then) { a.read(files, ifShown(then)); }

    private <T> BiConsumer<MainActivity, T> ifShown(Consumer<T> then) {
        final Runnable on = page;
        final int of = tab;
        return (now, got) -> { if (got != null && isShowing() && !closing && page == on && tab == of) then.accept(got); };
    }

    private void readFolders(Runnable then) {
        read(() -> Folders.old(a), old -> {
            oldFolders = old;
            then.run();
        });
    }

    /** The app was left, which may have saved the last session, and came back. */
    void cameBack() {
        if (isShowing() && !closing && readsStates) readStates(this::fill);
    }

    private void readStates(Runnable then) {
        final long until = SystemClock.uptimeMillis() + STATES_WAIT_MS;
        read(() -> {
            while (Native.statesWorking() && SystemClock.uptimeMillis() < until) Thread.sleep(20);  // one that is written now belongs to them
            final String[][] all = new String[ALL_SLOTS][];
            for (int i = 0; i < ALL_SLOTS; i++) {
                final String[] info = Native.stateInfo(i + 1);
                all[i] = java.util.Arrays.copyOf(info, info.length + 1);
                all[i][PICTURE_TIME] = info[0].isEmpty() ? "" : String.valueOf(new File(info[4]).lastModified());
                if (!all[i][0].isEmpty() && all[i][1].isEmpty()) all[i][2] = String.valueOf(new File(all[i][4].replace(".png", ".state")).lastModified() / 1000);
            }
            return all;
        }, all -> {
            states = all;
            then.run();
        });
    }

    private void keptPage() {
        pageTitle(R.string.opt_kept_saves);
        if (kept.length == 0) note(a.getString(R.string.kept_saves_none));
        for (int i = 0; i + 3 < kept.length; i += 4) {
            final String id = kept[i], when = date(Long.parseLong(kept[i + 1]));
            StringBuilder what = new StringBuilder(kept[i + 2].isEmpty() ? "" : a.getString(R.string.kept_save_whole));
            for (String file : kept[i + 3].split(" ")) {
                String[] f = file.split(":");
                int minutes = Integer.parseInt(f[2]);
                what.append(what.length() == 0 ? "" : "\n").append(a.getString(R.string.kept_save_file, Integer.parseInt(f[0]), Integer.parseInt(f[1])))
                        .append(", ").append(a.getString(R.string.save_played, String.format(java.util.Locale.ROOT, "%d:%02d", minutes / 60, minutes % 60)));
            }
            submenu(rowText(when, what.toString()), () -> new GameDialog(getContext()).title(R.string.kept_save_title).message(what + "\n" + a.getString(R.string.kept_save_text, when))
                    .button(R.string.opt_cancel, null).button(R.string.kept_save_go, () -> a.backup.bringBack(id)).show());
        }
    }

    private void statesPage() {
        readsStates = true;
        pageTitle(R.string.opt_page_states);
        boolean any = false;
        for (int slot = 1; slot <= states.length; slot++) {
            String[] info = states[slot - 1];
            any |= !info[0].isEmpty();
            if (slot <= OWN_SLOTS || !info[0].isEmpty()) stateRow(slot, info);
        }
        if (any) pageRow(R.string.opt_delete_state, 0, this::deleteStatesPage);
    }

    private void deleteStatesPage() {
        readsStates = true;
        pageTitle(R.string.opt_delete_state);
        boolean any = false;
        for (int n = 1; n <= states.length; n++) {
            final int slot = n;
            String[] info = states[slot - 1];
            if (info[0].isEmpty()) continue;
            any = true;
            String name = a.stateLabel(slot), about = about(info);
            deleteRow(rowText(name, about), name, R.string.delete_save_go, () -> new GameDialog(getContext()).title(R.string.delete_state_title)
                    .message(name + "\n" + about + "\n\n" + a.getString(R.string.delete_state_text)).button(R.string.opt_cancel, null)
                    .button(R.string.delete_save_go, () -> a.change(() -> Native.removeState(slot), (now, gone) -> {
                        if (!Boolean.TRUE.equals(gone)) now.showHeld(new GameDialog(now).message(R.string.delete_state_failed).button(R.string.opt_ok, null));
                        if (isShowing()) readStates(this::fill);
                    })).destructive().show());
        }
        if (!any) note(a.getString(R.string.opt_slot_empty));
    }

    private String about(String[] info) {
        if (!info[1].isEmpty()) return date(Long.parseLong(info[2])) + (info[3].isEmpty() ? "" : " · " + info[3]);
        return info[0].isEmpty() ? a.getString(R.string.opt_slot_empty)
                : a.getString(R.string.opt_slot_incompatible, date(Long.parseLong(info[2])));
    }

    private void stateRow(int slot, String[] info) {
        final boolean used = !info[0].isEmpty(), loads = !info[1].isEmpty();
        LinearLayout r = rowText(a.stateLabel(slot), about(info));
        r.setFocusable(false);
        r.setBackground(null);
        ImageView picture = new ImageView(getContext());
        picture.setScaleType(ImageView.ScaleType.CENTER_CROP);
        picture.setBackground(GameUi.slot(getContext(), 0x33000000, 0));
        picture.setClipToOutline(true);
        if (used) showPicture(new File(info[4]), info[PICTURE_TIME], picture);
        LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(px(112), px(63));
        plp.rightMargin = px(16);
        r.addView(picture, 0, plp);
        String save = a.getString(R.string.opt_slot_save), load = a.getString(R.string.opt_slot_load);
        TextView[] buttons = {rowButton(save, slot <= OWN_SLOTS, () -> {
            if (!used) saveTo(slot);
            else new GameDialog(getContext()).title(a.stateLabel(slot)).message(a.getString(R.string.state_overwrite, slot)).button(R.string.opt_cancel, null).button(save, () -> saveTo(slot)).show();
        }), rowButton(load, loads, () -> {
            a.loadState(slot);
            closeToGame();
        })};
        if (slot > OWN_SLOTS) buttons[0].setVisibility(View.INVISIBLE);
        for (TextView b : buttons) {
            values.put(b, new String[] {save, load});
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, valueH());
            lp.leftMargin = px(10);
            r.addView(b, lp);
        }
    }

    /** One of several buttons in a row: it is selected and pressed itself, not the row. */
    private TextView rowButton(String text, boolean enabled, Runnable run) {
        TextView b = GameUi.artButton(getContext(), text, v -> {
            sound(MenuSounds.DECIDE);
            run.run();
        }, false);
        GameUi.grows(b);
        look(b);
        b.setDuplicateParentStateEnabled(false);
        b.setClickable(enabled);
        b.setFocusable(enabled);
        b.setEnabled(enabled);
        if (!enabled) b.setAlpha(0.4f);
        return b;
    }

    private void saveTo(int slot) {
        a.saveState(slot, () -> readStates(this::fill));
    }

    private void showAgain() {
        if (isShowing()) fill();
    }

    private String date(long seconds) {
        Locale here = a.getResources().getConfiguration().getLocales().get(0);
        return new SimpleDateFormat(DateFormat.getBestDateTimePattern(here, "yMMMdHHmmss"), here).format(new Date(seconds * 1000));
    }

    private static final Map<String, Bitmap> pictures = new HashMap<>();  // by file and time; the user interface's thread only
    private static final ExecutorService pictureReader = Executors.newCachedThreadPool();  // one that hangs holds up no other

    private void showPicture(File f, String time, ImageView in) {
        final String key = f.getPath() + "@" + time;
        if (pictures.containsKey(key)) {
            in.setImageBitmap(pictures.get(key));
            return;
        }
        final int wide = px(112);
        pictureReader.execute(() -> {
            Bitmap b = null;
            try {
                b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(f), (d, info, source) -> d.setTargetSampleSize(Math.max(1, info.getSize().getWidth() / wide)));
            } catch (IOException e) {
                Log.w("superpaperflip", "no picture of a state: " + CrashReport.kind(e));
            }
            final Bitmap shown = b;
            rows.post(() -> {
                if (shown == null) return;
                pictures.keySet().removeIf(k -> k.startsWith(f.getPath() + "@"));
                pictures.put(key, shown);
                in.setImageBitmap(shown);
            });
        });
    }

    // ---- rows

    private void group(int label) { band(label, HEAD_SIZE).setTag(HEADING); }

    private TextView band(int text, float size) {
        TextView t = new GameUi.OutlinedText(getContext());
        t.setText(text);
        t.setTextColor(Color.WHITE);
        sp(t, size);
        t.setTypeface(Typeface.create("sans-serif-black", Typeface.NORMAL));
        t.setPadding(px(28), px(4), px(30), px(8));
        t.setBackground(new GameUi.TabPlate(getContext()));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
        lp.topMargin = rows.getChildCount() == 0 ? 0 : px(SECTION_GAP);
        lp.bottomMargin = px(ROW_GAP);
        rows.addView(t, lp);
        return t;
    }

    private void pageTitle(int title) {
        TextView t = band(title, HEAD_SIZE_BIG);
        Drawable back = new GameUi.Arrow(true);
        int size = Math.round(t.getTextSize());
        back.setBounds(0, 0, size, size);
        t.setCompoundDrawables(back, null, null, null);
        t.setCompoundDrawablePadding(px(6));
        t.setFocusable(true);
        t.setDefaultFocusHighlightEnabled(false);
        t.setOnClickListener(v -> onBackPressed());
        t.setTag(TITLE);
    }

    private void note(String text) {
        TextView t = new TextView(getContext());
        t.setText(text);
        t.setTextColor(GameUi.INK);
        sp(t, ROW_HINT);
        t.setPadding(px(12), px(4), px(12), px(14));
        rows.addView(t, new LinearLayout.LayoutParams(-1, -2));
    }

    private OptionRow row(int label, int hint) { return rowText(a.getString(label), hint != 0 ? a.getString(hint) : null); }

    private OptionRow rowText(String label, String hint) {
        OptionRow r = new OptionRow(getContext(), px(ROW_GAP));
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(px(16), px(8), px(16), px(8));
        r.setMinimumHeight(px(58));
        r.setFocusable(true);
        r.setDefaultFocusHighlightEnabled(false);
        r.setBackground(GameUi.states(new ColorDrawable(0), GameUi.slot(getContext(), GameUi.GLOW, 0)));
        LinearLayout text = new LinearLayout(getContext());
        text.setOrientation(LinearLayout.VERTICAL);
        TextView t = new TextView(getContext());
        t.setText(label);
        t.setTextColor(GameUi.INK);
        sp(t, ROW_TITLE);
        t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        text.addView(t, new LinearLayout.LayoutParams(-2, -2));
        if (hint != null) {
            TextView h = new TextView(getContext());
            h.setText(hint);
            h.setTextColor(HINT);
            sp(h, ROW_HINT);
            text.addView(h, new LinearLayout.LayoutParams(-2, -2));
        }
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, -2, 1);
        tlp.rightMargin = px(12);
        r.addView(text, tlp);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.bottomMargin = px(ROW_GAP);
        if (indentNext) lp.leftMargin = px(INDENT);
        indentNext = false;
        rows.addView(r, lp);
        return r;
    }

    private static final int HINT = 0xFF51626E;

    /** The last row has no effect now. */
    private void dimLast() {
        View r = rows.getChildAt(rows.getChildCount() - 1);
        r.setEnabled(false);
        r.setFocusable(false);
        r.setClickable(false);
        r.setAlpha(0.4f);
        r.setTag(DISABLED);
    }

    private void toggle(int label, int hint, String key, boolean usual) {
        boolean on = a.prefs.getBoolean(key, usual);
        OptionRow r = row(label, hint);
        usual(r, on ? 1 : 0, usual ? 1 : 0, to -> set(key, to != 0));
        TextView pill = valueButton(a.getString(on ? R.string.opt_on : R.string.opt_off), false, false);
        if (!on) pill.setAlpha(0.7f);
        values.put(pill, new String[] {a.getString(R.string.opt_on), a.getString(R.string.opt_off)});
        r.addView(pill, new LinearLayout.LayoutParams(-2, valueH()));
        r.setOnClickListener(v -> change(r, () -> set(key, !on)));
    }

    private void change(View row, Runnable set) {
        sound(MenuSounds.DECIDE);
        anchor = row;
        set.run();
        fill();
    }

    private void choice(int label, int hint, String[] all, int cur, int usual, IntConsumer set) { choice(row(label, hint), all, cur, usual, true, set); }

    /** `usual`: the default, -1 without one */
    private void choice(OptionRow r, String[] all, int cur, int usual, boolean wrap, IntConsumer set) {
        int idx = Math.max(0, Math.min(all.length - 1, cur));
        usual(r, idx, usual, set);
        IntConsumer go = to -> { if (to != idx) change(r, () -> set.accept(to)); };
        TextView value = valueButton(all[idx], true, true);
        values.put(value, all);
        float[] at = {-1};  // a finger on the left half of the value goes back
        r.setOnTouchListener((v, e) -> {
            at[0] = e.getActionMasked() == MotionEvent.ACTION_CANCEL ? -1 : e.getX() - value.getLeft();
            // its click, if it is one, is posted after this; a click without a finger is a button's
            if (e.getActionMasked() == MotionEvent.ACTION_UP) v.post(() -> v.post(() -> at[0] = -1));
            return false;
        });
        r.addView(value, new LinearLayout.LayoutParams(-2, valueH()));
        r.setOnClickListener(v -> {
            boolean back = at[0] >= 0 && at[0] < value.getWidth() / 2f;
            at[0] = -1;
            go.accept(MenuRules.step(idx, all.length, back ? -1 : 1, wrap));
        });
        r.setOnKeyListener((v, code, e) -> {
            if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
            int act = MenuRules.padKey(MenuRules.ROW_VALUE, padDx(code));
            if (act != MenuRules.PAD_NONE) go.accept(MenuRules.step(idx, all.length, act == MenuRules.PAD_DEC ? -1 : 1, false));
            return act != MenuRules.PAD_NONE;
        });
    }

    private static final int USUAL_VOLUME = 100;

    private void volume(int label, int hint, String name) {
        IntConsumer set = to -> {
            a.prefs.edit().putInt(name, to).apply();
            a.applySound();
        };
        OptionRow r = row(label, hint);
        TextView value = valueButton(a.getString(R.string.opt_volume_percent, 100), false, false);
        GameUi.SliderPill pill = new GameUi.SliderPill(getContext());
        value.setBackground(pill);
        value.setShadowLayer(px(3), 0, px(1), 0xFF0B1A0B);
        value.setTextColor(Color.WHITE);
        values.put(value, new String[] {value.getText().toString()});
        int[] now = {MenuRules.volume(a.prefs.getInt(name, USUAL_VOLUME))};
        Runnable show = () -> {
            value.setText(a.getString(R.string.opt_volume_percent, now[0]));
            pill.level(now[0]);
        };
        show.run();
        IntConsumer go = to -> {
            if (to == now[0]) return;
            now[0] = to;
            set.accept(to);
            show.run();
            if ((to == USUAL_VOLUME) != (r.reset() == null)) {
                usual(r, to, USUAL_VOLUME, set);
                r.invalidate();
            }
            sound(MenuSounds.CURSOR);
        };
        usual(r, now[0], USUAL_VOLUME, set);
        r.addView(value, new LinearLayout.LayoutParams(-2, valueH()));
        value.setOnTouchListener(new View.OnTouchListener() {
            private final int slop = ViewConfiguration.get(getContext()).getScaledTouchSlop();
            private float from;
            private boolean held;

            @Override
            public boolean onTouch(View v, MotionEvent e) {
                int what = e.getActionMasked();
                if (what == MotionEvent.ACTION_DOWN) {
                    from = e.getX();
                    held = false;
                } else if (what == MotionEvent.ACTION_MOVE && !held && Math.abs(e.getX() - from) > slop) {
                    held = true;
                    v.getParent().requestDisallowInterceptTouchEvent(true);
                }
                if (held && what == MotionEvent.ACTION_MOVE || what == MotionEvent.ACTION_UP) go.accept(MenuRules.volumeAt(e.getX() / v.getWidth()));
                return true;
            }
        });
        r.setClickable(true);  // the marks of the selection are for what can be clicked
        r.setOnKeyListener((v, code, e) -> {
            int dx = padDx(code);
            if (dx == 0) return false;
            if (e.getAction() == KeyEvent.ACTION_DOWN) go.accept(MenuRules.volume(now[0] + dx * MenuRules.VOLUME_STEP));
            return true;
        });
    }

    private void deleteRow(int label, int hint, int go, Runnable ask) { deleteRow(row(label, hint), a.getString(label), go, ask); }

    private void deleteRow(OptionRow r, String label, int go, Runnable ask) {
        TextView b = GameUi.redButton(valueButton(a.getString(go), false, false));
        look(b);
        b.setContentDescription(label);
        values.put(b, new String[] {b.getText().toString()});
        r.addView(b, new LinearLayout.LayoutParams(-2, valueH()));
        r.setTag(DELETE);
        r.setOnClickListener(x -> {
            sound(MenuSounds.DECIDE);
            ask.run();
        });
    }

    private final Set<View> subRows = Collections.newSetFromMap(new WeakHashMap<>());

    private void pageRow(int label, int hint, Runnable p) { submenu(row(label, hint), () -> openPage(p)); }

    private void pageRow(int label, int hint, String value, Runnable p) { submenu(row(label, hint), value, () -> openPage(p)); }

    private void submenu(LinearLayout r, Runnable open) { submenu(r, "", open); }

    private void submenu(LinearLayout r, String value, Runnable open) {
        subRows.add(r);
        TextView b = valueButton(value, false, true);
        if (!value.isEmpty()) values.put(b, new String[] {value});
        r.addView(b, new LinearLayout.LayoutParams(value.isEmpty() ? Math.round(valueH() * 1.6f) : -2, valueH()));
        r.setOnClickListener(x -> {
            sound(MenuSounds.DECIDE);
            open.run();
        });
    }

    // ---- values

    private final Map<TextView, String[]> values = new LinkedHashMap<>();  // of the shown rows, with all texts they can have

    private int valueH() { return px(48); }

    private TextView valueButton(String text, boolean left, boolean right) {
        int h = valueH(), arrow = Math.round(h * 0.55f);
        TextView v = GameUi.artButton(getContext(), text, null, false);
        GameUi.grows(v);
        look(v);
        Drawable[] d = {left ? new GameUi.Arrow(true) : null, right ? new GameUi.Arrow(false) : null};
        for (Drawable x : d) if (x != null) x.setBounds(0, 0, arrow, arrow);
        v.setCompoundDrawables(d[0], null, d[1], null);
        if (text.isEmpty()) v.setPadding(0, 0, Math.round((h * 1.6f - arrow) / 2), 0);
        return v;
    }

    /** a value belongs to its row: that is what is selected and pressed */
    private void look(TextView v) {
        int h = valueH();
        v.setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);
        v.setTextSize(TypedValue.COMPLEX_UNIT_PX, h * 0.42f);
        v.setPadding(Math.round(h * 0.4f), 0, Math.round(h * 0.4f), 0);
        v.setFocusable(false);
        v.setClickable(false);
        v.setDuplicateParentStateEnabled(true);
    }

    /** All values of a page are as wide as the widest needs. */
    private void sizeValues() {
        float need = px(150);
        for (Map.Entry<TextView, String[]> e : values.entrySet())
            for (String text : e.getValue())
                need = Math.max(need, e.getKey().getCompoundPaddingLeft() + e.getKey().getCompoundPaddingRight() + e.getKey().getPaint().measureText(text) + 2);
        int w = Math.min(Math.round(need), px(300));
        for (TextView b : values.keySet()) {
            b.getLayoutParams().width = w;
            float avail = w - b.getCompoundPaddingLeft() - b.getCompoundPaddingRight() - 2, text = b.getPaint().measureText(b.getText().toString());
            if (text > avail) b.setTextSize(TypedValue.COMPLEX_UNIT_PX, b.getTextSize() * Math.max(0.6f, 0.96f * avail / text));
        }
    }
}
